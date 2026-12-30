/* SPDX-License-Identifier: GPL-2.0 */
/* Single-fd APUNN transport. Trusted jobs only. The command
 * stream is opaque DSP input, so restrict it to privileged callers even when
 * the node permissions change. All device pointers are supplied here. */
#include <linux/capability.h>
#define MAX_MAPS 512
struct apu_request {
	u32 flags, commands, reply, count;
	u32 options[4];
};
struct apu_span {
	u32 offset, bytes;
};
static struct apu_span result[MAX_MAPS + 1];
static u32 spans, result_length;
static u32 input_index, compact_length;
static bool streaming;
static u32 saved_header[26];

static int prepare_job(const char __user *data, size_t len)
{
	struct apu_request req;
	u32 *header = cpu + 0x1100, *table = cpu + FRAME_OFFSET;
	u32 cursor, i, io = 0;

	streaming = false;
	compact_length = 0;
	if (len < sizeof(req) || len > DMA_BYTES ||
	    copy_from_user(&req, data, sizeof(req)))
		return -EINVAL;
	data += sizeof(req);
	len -= sizeof(req);
	if ((req.flags & ~4U) || req.count > MAX_MAPS ||
	    !req.commands || req.commands > len || req.commands > SZ_1M ||
	    req.reply > SZ_1M || scratch + DMA_BYTES > (1ULL << 32))
		return -EINVAL;
	memset(cpu, 0, 0x2000);
	header[0] = req.flags | 1;
	header[1] = req.commands;
	header[2] = req.reply;
	header[3] = req.count * 12;
	memcpy(header + 16, req.options, sizeof(req.options));
	if (req.count > 1)
		header[12] = scratch + FRAME_OFFSET;
	else
		table = header + 12;
	cursor = FRAME_OFFSET + ALIGN(req.count * 12, 128);
	if (req.commands <= 16) {
		if (copy_from_user(header + 4, data, req.commands))
			return -EFAULT;
	} else {
		header[4] = scratch + cursor;
		if (copy_from_user(cpu + cursor, data, req.commands))
			return -EFAULT;
		cursor += ALIGN(req.commands, 128);
	}
	data += req.commands;
	len -= req.commands;
	spans = req.count + 1;
	result_length = req.reply;
	result[0].bytes = req.reply;
	result[0].offset = 0x1120;
	if (req.reply > 16) {
		header[8] = scratch + cursor;
		result[0].offset = cursor;
		memset(cpu + cursor, 0, req.reply);
		cursor += ALIGN(req.reply, 128);
	}
	for (i = 1; i <= req.count; i++, table += 3) {
		u32 fields[2], n;
		if (len < sizeof(fields) || copy_from_user(fields, data, sizeof(fields)))
			return -EINVAL;
		data += sizeof(fields);
		len -= sizeof(fields);
		n = fields[1];
		if (!n || n > len || n > DMA_BYTES - cursor)
			return -EINVAL;
		if (fields[0] == 1) {
			if (!io++)
				input_index = i;
			else
				compact_length += n;
		} else if (fields[0] != 3) {
			return -EINVAL;
		}
		table[0] = fields[0];
		table[1] = n;
		table[2] = scratch + cursor;
		if (copy_from_user(cpu + cursor, data, n))
			return -EFAULT;
		result[i].offset = cursor;
		result[i].bytes = n;
		result_length += n;
		cursor += ALIGN(n, 128);
		data += n;
		len -= n;
	}
	if (len)
		return -EINVAL;
	/* A stream has one input followed by the output buffers at the
	 * tail of the mapping list. Other layouts use full jobs only. */
	streaming = req.reply == 4 && io > 1 && input_index + io == spans;
	compact_length += req.reply;
	memcpy(saved_header, header, sizeof(saved_header));
	return 0;
}

static int run_job(void __iomem *r)
{
	u32 *buf = cpu;
	unsigned int i;
	/* Firmware mutates the envelope in place. Reusing it can acknowledge
	 * a job without running the graph, returning the previous tensors. */
	memcpy(cpu + 0x1100, saved_header, sizeof(saved_header));
	if (streaming)
		*(u32 *)(cpu + 0x1120) = ~0U;
	for (i = 0; i < 5; i++, buf += 16) {
		buf[0] = BIT(16) | 1;
		buf[1] = 104;
		buf[2] = 1;
		buf[4] = buf[5] = 104;
		buf[6] = scratch + 0x1100;
	}
	writel(5, INFO(12));
	writel(scratch, INFO(13));
	writel(0, INFO(14));
	writel(0, INFO(15));
	return command(r, 0x22);
}

static ssize_t apu_submit(struct file *file, const char __user *data, size_t len,
		      loff_t *pos)
{
	int ret = 0;
	if (!capable(CAP_SYS_RAWIO))
		return -EPERM;
	mutex_lock(&submit_lock);
	cancel_delayed_work_sync(&idle);
	mutex_lock(&job_lock);
	if (ready) {
		ret = -EBUSY;
		schedule_delayed_work(&idle, msecs_to_jiffies(500));
		goto unlock;
	}
	if (!cpu) {
		streaming = false;
		ret = setup(binary);
	}
	if (!ret && streaming) {
		struct apu_span input = result[input_index];

		if (len != input.bytes)
			ret = -EINVAL;
		else if (copy_from_user(cpu + input.offset, data, len))
			ret = -EFAULT;
	} else if (!ret) {
		ret = prepare_job(data, len);
	}
	if (!ret && !powered)
		ret = power_on();
	if (!ret)
		ret = run_job(regs);
	if (ret) {
		detach_core();
		unmap_all();
	} else {
		jobs++;
		ready = true;
		schedule_delayed_work(&idle, msecs_to_jiffies(500));
	}
unlock:
	mutex_unlock(&job_lock);
	mutex_unlock(&submit_lock);
	return ret ? ret : (ssize_t)len;
}

static ssize_t apu_receive(struct file *file, char __user *out, size_t len, loff_t *pos)
{
	ssize_t ret = -ENODATA;
	u32 i;
	mutex_lock(&job_lock);
	if (ready && (len == result_length || (streaming && len == compact_length))) {
		ret = len;
		ready = false;
		for (i = 0; i < spans; i++) {
			if (len != result_length && i && i <= input_index)
				continue;
			if (copy_to_user(out, cpu + result[i].offset, result[i].bytes)) {
				ret = -EFAULT;
				break;
			}
			out += result[i].bytes;
		}
	}
	mutex_unlock(&job_lock);
	return ret;
}
