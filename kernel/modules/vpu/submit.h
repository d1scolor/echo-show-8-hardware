/* SPDX-License-Identifier: GPL-2.0 */
static int detector_open(struct inode *inode, struct file *file)
{
	unsigned int selected = READ_ONCE(policy);
	if (selected > 3)
		return -EINVAL;
	if (atomic_cmpxchg(&occupied, 0, 1))
		return -EBUSY;
	active_policy = selected;
	ready = false;
	return nonseekable_open(inode, file);
}

static int detector_close(struct inode *inode, struct file *file)
{
	stop_session();
	atomic_set(&occupied, 0);
	return 0;
}

#include "apunn.h"
static ssize_t submit(struct file *file, const char __user *data, size_t len,
		      loff_t *pos)
{
	int ret = 0;

	if (len != INPUT_BYTES)
		return -EINVAL;
	/* The expiry callback also holds job_lock. Drain it before taking that
	 * lock and serialize submitters across both operations. */
	mutex_lock(&submit_lock);
	cancel_delayed_work_sync(&idle);
	mutex_lock(&job_lock);
	ready = false;
	if (!active_policy)
		unmap_all();
	if (!cpu)
		ret = setup(binary);
	if (!ret && copy_from_user(cpu + FRAME_OFFSET, data, len))
		ret = -EFAULT;
	if (!ret && !powered)
		ret = power_on();
	if (!ret)
		ret = infer(regs);
	if (ret) pr_err("submission failed %d after %lu jobs\n", ret, jobs);
	ready = !ret;
	if (ready)
		jobs++;
	if (ret || !active_policy)
		detach_core();
	else if (active_policy == 1)
		power_off();
	else
		schedule_delayed_work(
		    &idle, msecs_to_jiffies(active_policy == 2 ? 2500 : 500));
	if (ret)
		unmap_all();
	mutex_unlock(&job_lock);
	mutex_unlock(&submit_lock);
	return ret ? ret : (ssize_t)len;
}

static ssize_t receive(struct file *file, char __user *out, size_t len,
		       loff_t *pos)
{
	ssize_t ret = -ENODATA;

	mutex_lock(&job_lock);
	if (ready && len == OUTPUT_BYTES) {
		ret = copy_to_user(out, features, len) ? -EFAULT : OUTPUT_BYTES;
		ready = false;
		if (!active_policy)
			unmap_all();
	}
	mutex_unlock(&job_lock);
	return ret;
}

static const struct file_operations ops = {
    .owner = THIS_MODULE,
    .open = detector_open,
    .release = detector_close,
    .write = submit,
    .read = receive,
};
static const struct file_operations apu_ops = {
    .owner = THIS_MODULE,
    .open = detector_open,
    .release = detector_close,
    .write = apu_submit,
    .read = apu_receive,
};
static struct miscdevice detector = {
    .minor = MISC_DYNAMIC_MINOR,
    .name = "vpu-face",
    .fops = &ops,
    .mode = 0600,
};
