// SPDX-License-Identifier: GPL-2.0
/* Exclusive, synchronous, fixed-size RAW10 -> NV12 interface. The owner
 * of the file never has access to firmware, physical addresses or CQ. */
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/uaccess.h>
#include <linux/workqueue.h>
static bool stream;
module_param(stream, bool, 0400);
static DEFINE_MUTEX(render_lock);
static DECLARE_COMPLETION(started);
static DECLARE_COMPLETION(closing);
static atomic_t opened = ATOMIC_INIT(0);
static int start_result;
static void *working;
static struct device *engine;
static typeof(panel_dip_packet) *dispatch_frame;
static bool wedged, configured;
static u64 in_us, hw_us, out_us;
static unsigned samples;
static int firmware_test(struct device *);

static void session_work(struct work_struct *unused)
{
	int ret = bind_test(firmware_test);

	if (!working) {
		start_result = ret ?: -ENODEV;
		complete(&started);
	}
	working = NULL;
}
static DECLARE_WORK(session, session_work);

static int serve_frames(struct device *dev, void *mem, typeof(panel_dip_packet) *fn)
{
	if (!fn)
		return -ENODEV;
	working = mem;
	engine = dev;
	dispatch_frame = fn;
	start_result = 0;
	complete(&started);
	wait_for_completion(&closing);
	return wedged ? -EINPROGRESS : 0;
}

static int camera_open(struct inode *inode, struct file *file)
{
	if (atomic_cmpxchg(&opened, 0, 1))
		return -EBUSY;
	if (wedged) {
		atomic_set(&opened, 0);
		return -EIO;
	}
	return 0;
}

static int start_profile(unsigned long height)
{
	int ret;

	if (height != 720 && height != 768 && height != 1080)
		return -EINVAL;
	mutex_lock(&render_lock);
	if (configured) {
		mutex_unlock(&render_lock);
		return -EBUSY;
	}
	native = height == 1080;
	xga = height == 768;
	in_us = hw_us = out_us = samples = 0;
	reinit_completion(&started);
	reinit_completion(&closing);
	schedule_work(&session);
	wait_for_completion(&started);
	ret = start_result;
	if (ret)
		flush_work(&session);
	else
		smp_store_release(&configured, true);
	mutex_unlock(&render_lock);
	return ret;
}

static int camera_release(struct inode *inode, struct file *file)
{
	if (configured) {
		complete(&closing);
		flush_work(&session);
		configured = false;
	}
	blocks_on = 0;
	atomic_set_release(&opened, 0);
	return 0;
}

struct develop_request {
	__u64 raw;
	__u32 bytes;
	__u16 ratio, gains[4];
	__s16 matrix[9];
};
static long camera_ioctl(struct file *file, unsigned int op, unsigned long arg)
{
	ktime_t a,b,c;
	struct develop_request req;
	int ret = -EFAULT;

	static_assert(sizeof(req) == 40);
	if (op == _IO('D', 0))
		return start_profile(arg);
	if (op == _IOW('D', 2, struct tuning_request)) {
		struct tuning_request tuning;

		static_assert(sizeof(tuning) == 16);
		if (copy_from_user(&tuning, (void __user *)arg, sizeof(tuning)))
			return -EFAULT;
		mutex_lock(&render_lock);
		ret = take_blocks(&tuning, configured);
		if (!ret && configured && !wedged) {
			write_blocks(working + TUNING);
			tune_history(working + TUNING);
			tune_map(working + TUNING);
		}
		mutex_unlock(&render_lock);
		return ret;
	}
	if (!smp_load_acquire(&configured))
		return -ENODEV;
	if (op == _IOW('D', 3, __u64)) {
		__u64 from;

		if (copy_from_user(&from, (void __user *)arg, sizeof(from)))
			return -EFAULT;
		mutex_lock(&render_lock);
		ret = wedged ? -EIO : take_map(engine, from);
		mutex_unlock(&render_lock);
		return ret;
	}
	if (op != _IOW('D', 1, struct develop_request))
		return -ENOTTY;
	if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
		return -EFAULT;
	if (req.bytes != out_w*out_h*3/2 || req.ratio < 26 || req.ratio > 32)
		return -EINVAL;
	for (int i = 0; i < 4; i++)
		if (req.gains[i] > 4095)
			return -ERANGE;
	for (int i = 0; i < 9; i++)
		if (req.matrix[i] < -4096 || req.matrix[i] > 4095)
			return -ERANGE;
	mutex_lock(&render_lock);
	if (wedged) {
		ret = -EIO;
		goto done;
	}
	a = ktime_get();
	if (copy_from_user(working+RAW, u64_to_user_ptr(req.raw), raw_stride * raw_h))
		goto done;
	memcpy(working+LENS, assets+(req.ratio-26)*BANK_BYTES, BANK_BYTES);
	set_color(working, req.gains, req.matrix);
	next_history(working);
	dma_sync_sgtable_for_device(engine, video_out, DMA_FROM_DEVICE);
	b = ktime_get();
	ret = dispatch_frame(engine, working+CONFIG_OFFSET, working+FRAME, true);
	if (!ret)
		past++;
	if (ret == -EINPROGRESS) {
		wedged = true;
		ret = -EIO;
	}
	c = ktime_get();
	if (!ret)
		dma_sync_sgtable_for_cpu(engine, video_out, DMA_FROM_DEVICE);
	in_us += ktime_us_delta(b,a);
	hw_us += ktime_us_delta(c,b);
	out_us += ktime_us_delta(ktime_get(),c);
	if (++samples == 100)
		pr_info("dip_cost input=%llu hw=%llu output=%llu height=%d\n",in_us/100,hw_us/100,out_us/100,out_h);
done:
	mutex_unlock(&render_lock);
	return ret;
}
static int camera_map(struct file *file, struct vm_area_struct *vma)
{
	if (!smp_load_acquire(&configured))
		return -ENODEV;
	if (vma->vm_pgoff || vma->vm_end-vma->vm_start != PAGE_ALIGN(VIDEO_BYTES) ||
	    !(vma->vm_flags & VM_SHARED) || vma->vm_flags & (VM_WRITE | VM_EXEC))
		return -EINVAL;
	vm_flags_clear(vma, VM_MAYWRITE | VM_MAYEXEC);
	vm_flags_set(vma, VM_DONTDUMP | VM_DONTCOPY | VM_DONTEXPAND);
	return dma_mmap_noncontiguous(engine, vma, VIDEO_BYTES, video_out);
}
static const struct file_operations camera_ops = {
	.owner = THIS_MODULE, .open = camera_open,
	.release = camera_release, .mmap = camera_map, .unlocked_ioctl = camera_ioctl,
};
static struct miscdevice camera_device = {
	.minor = MISC_DYNAMIC_MINOR, .name = "athena-isp", .mode = 0600,
	.fops = &camera_ops,
};
