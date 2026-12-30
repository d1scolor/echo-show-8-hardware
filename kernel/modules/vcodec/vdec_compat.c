// SPDX-License-Identifier: GPL-2.0
/*
 * VENC_COMPAT builds a separate encoder module for the MT8183 VENC engine.
 * It shares the DMA/locking ABI, with a distinct IRQ handler and register window.
 * The encoder chroot bind-mounts its own root-only /dev/VencLab as /dev/Vcodec.
 *
 * vdec_compat: Fire OS's /dev/Vcodec for the MT8183 video decoder under a mainline kernel.
 *
 * Fire OS drives the decoder from user space: Amazon's 32-bit libvcodecdrv programs the
 * registers itself through libvcodec_utility, which asks the kernel only for the hardware
 * lock, power, the decode-done interrupt, register mappings and DMA buffers. This module
 * gives that interface, binding the decoder node the device tree already has (mediatek,
 * mt8183-vcodec-dec: its clock, power domain, IOMMU ports and interrupt), so the libraries
 * run unchanged. Its ioctl numbers and behaviour follow MediaTek's GPL driver
 * (drivers/misc/mediatek/videocodec in Android's kernel/mediatek tree); the code is new.
 *
 * Only 32-bit callers use the 'M' ioctls (Fire OS was 32-bit throughout), so their structs
 * are the 32-bit layouts. Device addresses are IOMMU addresses: the decoder's larb1 ports
 * go through the IOMMU, and what the libraries call a "physical address" is what the
 * hardware is given, so the IOVA is the right value for it.
 *
 * Buffers: the 'M' non-cached allocation (dma_alloc_coherent) as Fire OS's kernel did it,
 * and a private 'V' interface for cached buffers (dma_alloc_noncontiguous) and their cache
 * maintenance, for the ION replacement (libion/libion_mtk shims). Both are mapped by
 * mmap(fd, offset = device address), as Fire OS maps its non-cached buffers.
 *
 * Power: the decoder is powered while a register window is mapped (the libraries may read
 * registers outside the lock, and an access with the power off hangs the bus) and while the
 * lock is held. The interrupt is enabled only while powered.
 */
#include <linux/clk.h>
#include <linux/compat.h>
#include <linux/dma-mapping.h>
#include <linux/fs.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/kref.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/wait.h>

/* Fire OS's ioctls ('M'), each declared with an unsigned int argument as MediaTek did. */
#define VCODEC_WAITISR			_IOW('M', 0x0b, unsigned int)
#define VCODEC_LOCKHW			_IOW('M', 0x0d, unsigned int)
#define VCODEC_INC_ENC_EMI_USER		_IOW('M', 0x15, unsigned int)
#define VCODEC_DEC_ENC_EMI_USER		_IOW('M', 0x16, unsigned int)
#define VCODEC_INC_DEC_EMI_USER		_IOW('M', 0x17, unsigned int)
#define VCODEC_DEC_DEC_EMI_USER		_IOW('M', 0x18, unsigned int)
#define VCODEC_INITHWLOCK		_IOW('M', 0x20, unsigned int)
#define VCODEC_DEINITHWLOCK		_IOW('M', 0x21, unsigned int)
#define VCODEC_ALLOC_NON_CACHE_BUFFER	_IOW('M', 0x22, unsigned int)
#define VCODEC_FREE_NON_CACHE_BUFFER	_IOW('M', 0x23, unsigned int)
#define VCODEC_SET_THREAD_ID		_IOW('M', 0x24, unsigned int)
#define VCODEC_INC_PWR_USER		_IOW('M', 0x27, unsigned int)
#define VCODEC_DEC_PWR_USER		_IOW('M', 0x28, unsigned int)
#define VCODEC_GET_CPU_LOADING_INFO	_IOW('M', 0x29, unsigned int)
#define VCODEC_GET_CORE_LOADING		_IOW('M', 0x30, unsigned int)
#define VCODEC_GET_CORE_NUMBER		_IOW('M', 0x31, unsigned int)
#define VCODEC_SET_CPU_OPP_LIMIT	_IOW('M', 0x32, unsigned int)
#define VCODEC_UNLOCKHW			_IOW('M', 0x33, unsigned int)
#define VCODEC_MB			_IOW('M', 0x34, unsigned int)
#define VCODEC_SET_LOG_COUNT		_IOW('M', 0x35, unsigned int)

/* VAL_HW_LOCK_T, 32-bit. */
struct hw_lock32 {
	u32 handle;		/* pvHandle: identifies the decoder instance */
	u32 handle_size;
	u32 lock;
	u32 timeout_ms;
	u32 reserved;
	u32 reserved_size;
	u32 driver_type;	/* VAL_DRIVER_TYPE_T */
	u8 secure;
	u8 pad[3];
};

/* VAL_ISR_T, 32-bit. */
struct isr32 {
	u32 handle;
	u32 handle_size;
	u32 driver_type;
	u32 isr_function;
	u32 reserved;
	u32 reserved_size;
	u32 timeout_ms;
	u32 irq_status_num;
	u32 irq_status[16];
};

/*
 * VAL_MEMORY_T, 32-bit, as Fire OS's libvcodec_utility passes it (0x60 bytes, 64-bit unions): the
 * size at +0x08 and the device address at +0x18 are all the kernel uses; +0x50 is
 * u4ReservedSize, where MediaTek's kernel kept its own cookie.
 */
#define MEM32_SIZE	0x60
#define MEM32_LEN	0x08
#define MEM32_PA	0x18
#define MEM32_COOKIE	0x50

/* The private interface for the ION replacement ('V'). Fixed-width: any caller. */
struct vcx_buf {
	__u64 size;	/* in: bytes */
	__u64 iova;	/* out (ALLOC) / in (FREE): the device address, also the mmap offset */
	__u32 cached;	/* in: 1 cacheable (sync needed), 0 write-combined */
	__u32 pad;
};
struct vcx_sync {
	__u64 iova;	/* a buffer of this file, or 0 for all of them */
	__u32 dir;	/* VCX_TO_DEVICE, VCX_TO_CPU or both */
	__u32 pad;
};
#define VCX_TO_DEVICE	1
#define VCX_TO_CPU	2
#define VCX_ALLOC	_IOWR('V', 1, struct vcx_buf)
#define VCX_FREE	_IOW('V', 2, struct vcx_buf)
#define VCX_SYNC	_IOW('V', 3, struct vcx_sync)

/* VAL_DRIVER_TYPE_T values of the encoders: everything else is a decoder. */
static bool is_encoder(u32 t)
{
	return t == 1 || t == 3 || t == 5 || t == 24 || t == 27 || t == 28 || t == 30;
}

/* Each module exposes only its own engine to its codec process. */
#ifdef VENC_COMPAT
#define CODEC_BASE 0x17020000UL
#define CODEC_SIZE 0x1000UL
#define VENC_IRQ_STATUS 0x05c
#define VENC_IRQ_ACK 0x060
#else
#define CODEC_BASE	0x16000000UL
#define CODEC_SIZE	0x29000UL
#endif

/* VDEC_SYS +0x0 bit 4: hardware still active. MISC +0xa4: IRQ config/status. */
#define VDEC_HW_ACTIVE		0x10
#define VDEC_IRQ_CFG_REG	0xa4
#define VDEC_IRQ_DONE		BIT(16)
#define VDEC_IRQ_CFG		0x11
#define VDEC_IRQ_CLR		0x10

struct vc_buf {
	struct kref ref;
	struct list_head node;
	struct vc_dev *vc;
	struct file *file;	/* owner, for cleanup when it closes */
	size_t size;
	dma_addr_t iova;
	bool cached;
	void *cpu;		/* non-cached */
	struct sg_table *sgt;	/* cached */
};

struct vc_dev {
	struct device *dev;
	void __iomem *sys;
	void __iomem *misc;
	struct clk_bulk_data *clks;
	int nclks;
	int irq;
	struct miscdevice mdev;

	struct mutex lock;		/* power, the hardware lock, buffers */
	int power_refs;
	struct file *owner;		/* hardware lock holder, NULL if free */
	u32 owner_handle;
	wait_queue_head_t lock_wq;

	spinlock_t isr_lock;
	bool isr_done;
	u32 isr_count, irq_status;
#ifdef VENC_COMPAT
	u64 waiting, locked, lock_time, irq_time;
#endif
	wait_queue_head_t isr_wq;

	struct list_head bufs;
	bool warned_unknown;
};

struct vc_file {
	struct vc_dev *vc;
	int power_refs;			/* INC/DEC_PWR_USER */
};

static int vc_power_get(struct vc_dev *vc)
{
	int ret;

	lockdep_assert_held(&vc->lock);
	if (vc->power_refs++)
		return 0;
	ret = pm_runtime_resume_and_get(vc->dev);
	if (ret)
		goto fail;
	ret = clk_bulk_prepare_enable(vc->nclks, vc->clks);
	if (ret) {
		pm_runtime_put_sync(vc->dev);
		goto fail;
	}
	enable_irq(vc->irq);
	return 0;
fail:
	vc->power_refs--;
	dev_err(vc->dev, "power on failed: %d\n", ret);
	return ret;
}

static void vc_power_put(struct vc_dev *vc)
{
	lockdep_assert_held(&vc->lock);
	if (WARN_ON(vc->power_refs <= 0) || --vc->power_refs)
		return;
	disable_irq(vc->irq);
	clk_bulk_disable_unprepare(vc->nclks, vc->clks);
	pm_runtime_put_sync(vc->dev);
}

static irqreturn_t vc_irq(int irq, void *data)
{
	struct vc_dev *vc = data;
	unsigned long flags;
	u32 st;

#ifdef VENC_COMPAT
	st = readl(vc->misc + VENC_IRQ_STATUS);
	if (!st)
		return IRQ_NONE;
	writel(st, vc->misc + VENC_IRQ_ACK);
#else
	if (readl(vc->sys) & VDEC_HW_ACTIVE) {
		dev_dbg_ratelimited(vc->dev, "irq while the decoder is active\n");
		return IRQ_HANDLED;
	}
	st = readl(vc->misc + VDEC_IRQ_CFG_REG);
	if (!(st & VDEC_IRQ_DONE))
		return IRQ_HANDLED;
	writel(readl(vc->misc + VDEC_IRQ_CFG_REG) | VDEC_IRQ_CFG, vc->misc + VDEC_IRQ_CFG_REG);
	writel(readl(vc->misc + VDEC_IRQ_CFG_REG) & ~VDEC_IRQ_CLR, vc->misc + VDEC_IRQ_CFG_REG);
#endif
	spin_lock_irqsave(&vc->isr_lock, flags);
#ifdef VENC_COMPAT
	vc->irq_time = ktime_get_ns();
	vc->locked += vc->irq_time - vc->lock_time;
#endif
	vc->irq_status = st;
	vc->isr_done = true;
	vc->isr_count++;
	spin_unlock_irqrestore(&vc->isr_lock, flags);
	wake_up(&vc->isr_wq);
	return IRQ_HANDLED;
}

/* ---- buffers ---- */

static void vc_buf_release(struct kref *ref)
{
	struct vc_buf *b = container_of(ref, struct vc_buf, ref);

	if (b->cached)
		dma_free_noncontiguous(b->vc->dev, b->size, b->sgt, DMA_BIDIRECTIONAL);
	else
		dma_free_coherent(b->vc->dev, b->size, b->cpu, b->iova);
	kfree(b);
}

static struct vc_buf *vc_buf_alloc(struct vc_dev *vc, struct file *file, u64 size, bool cached)
{
	struct vc_buf *b;

	if (!size || size > SZ_256M)
		return ERR_PTR(-EINVAL);
	b = kzalloc(sizeof(*b), GFP_KERNEL);
	if (!b)
		return ERR_PTR(-ENOMEM);
	kref_init(&b->ref);
	b->vc = vc;
	b->file = file;
	b->size = PAGE_ALIGN(size);
	b->cached = cached;
	if (cached) {
		b->sgt = dma_alloc_noncontiguous(vc->dev, b->size, DMA_BIDIRECTIONAL, GFP_KERNEL, 0);
		if (b->sgt)
			b->iova = sg_dma_address(b->sgt->sgl);
	} else {
		b->cpu = dma_alloc_coherent(vc->dev, b->size, &b->iova, GFP_KERNEL);
	}
	if (!b->sgt && !b->cpu) {
		kfree(b);
		return ERR_PTR(-ENOMEM);
	}
	mutex_lock(&vc->lock);
	list_add(&b->node, &vc->bufs);
	mutex_unlock(&vc->lock);
	return b;
}

/* With vc->lock held. */
static struct vc_buf *vc_buf_find(struct vc_dev *vc, u64 iova)
{
	struct vc_buf *b;

	list_for_each_entry(b, &vc->bufs, node)
		if (b->iova == iova)
			return b;
	return NULL;
}

static int vc_buf_free(struct vc_dev *vc, struct file *file, u64 iova)
{
	struct vc_buf *b;

	mutex_lock(&vc->lock);
	b = vc_buf_find(vc, iova);
	if (!b || b->file != file) {
		mutex_unlock(&vc->lock);
		return -EINVAL;
	}
	list_del(&b->node);
	mutex_unlock(&vc->lock);
	kref_put(&b->ref, vc_buf_release);
	return 0;
}

static void vc_buf_sync(struct vc_buf *b, u32 dir)
{
	if (!b->cached)
		return;
	if (dir & VCX_TO_DEVICE)
		dma_sync_sgtable_for_device(b->vc->dev, b->sgt, DMA_BIDIRECTIONAL);
	if (dir & VCX_TO_CPU)
		dma_sync_sgtable_for_cpu(b->vc->dev, b->sgt, DMA_BIDIRECTIONAL);
}

/* ---- the hardware lock and the interrupt ---- */

static long vc_lock_hw(struct vc_dev *vc, struct file *file, void __user *arg)
{
	struct hw_lock32 hl;
	long ret;

	if (copy_from_user(&hl, arg, sizeof(hl)))
		return -EFAULT;
	if (IS_ENABLED(VENC_COMPAT) != is_encoder(hl.driver_type))
		return -EINVAL;
	mutex_lock(&vc->lock);
	while (vc->owner) {
		if (vc->owner == file && vc->owner_handle == hl.handle)
			dev_warn_ratelimited(vc->dev, "an instance locks twice\n");
		mutex_unlock(&vc->lock);
		ret = wait_event_interruptible(vc->lock_wq, !READ_ONCE(vc->owner));
		if (ret)
			return ret;
		mutex_lock(&vc->lock);
	}
	ret = vc_power_get(vc);
	if (!ret) {
		vc->owner = file;
		vc->owner_handle = hl.handle;
		spin_lock_irq(&vc->isr_lock);
#ifdef VENC_COMPAT
		vc->lock_time = ktime_get_ns();
#endif
		vc->isr_done = false;
		spin_unlock_irq(&vc->isr_lock);
	}
	mutex_unlock(&vc->lock);
	return ret;
}

/* With vc->lock held. */
static void vc_unlock_locked(struct vc_dev *vc)
{
	vc->owner = NULL;
	vc->owner_handle = 0;
	vc_power_put(vc);
	wake_up(&vc->lock_wq);
}

static long vc_unlock_hw(struct vc_dev *vc, struct file *file, void __user *arg)
{
	struct hw_lock32 hl;
	long ret = 0;

	if (copy_from_user(&hl, arg, sizeof(hl)))
		return -EFAULT;
	if (IS_ENABLED(VENC_COMPAT) != is_encoder(hl.driver_type))
		return -EINVAL;
	mutex_lock(&vc->lock);
	if (vc->owner == file && vc->owner_handle == hl.handle)
		vc_unlock_locked(vc);
	else
		ret = -EFAULT;
	mutex_unlock(&vc->lock);
	return ret;
}

static long vc_wait_isr(struct vc_dev *vc, struct file *file, void __user *arg)
{
	struct isr32 is;
	bool owner;
	long left;
#ifdef VENC_COMPAT
	u64 enter = ktime_get_ns();
#endif

	if (copy_from_user(&is, arg, sizeof(is)))
		return -EFAULT;
	if (IS_ENABLED(VENC_COMPAT) != is_encoder(is.driver_type))
		return -EINVAL;
	mutex_lock(&vc->lock);
	owner = vc->owner == file && vc->owner_handle == is.handle;
	mutex_unlock(&vc->lock);
	if (!owner)
		return -EFAULT;
	left = wait_event_interruptible_timeout(vc->isr_wq, READ_ONCE(vc->isr_done),
						msecs_to_jiffies(is.timeout_ms ?: 1000));
	if (left < 0)
		return left;
	if (!left)
		return -2;	/* MediaTek's timeout result, which the libraries check */
	spin_lock_irq(&vc->isr_lock);
	vc->isr_done = false;
	is.irq_status[0] = vc->irq_status;
#ifdef VENC_COMPAT
	if (vc->irq_time > enter)
		vc->waiting += vc->irq_time - enter;
#endif
	spin_unlock_irq(&vc->isr_lock);
	if (IS_ENABLED(VENC_COMPAT) && is.irq_status_num && copy_to_user(arg, &is, sizeof(is)))
		return -EFAULT;
	return 0;
}

/* ---- ioctl ---- */

static long vc_alloc_noncache(struct vc_dev *vc, struct file *file, void __user *arg)
{
	u8 m[MEM32_SIZE];
	struct vc_buf *b;
	u64 v;

	if (copy_from_user(m, arg, sizeof(m)))
		return -EFAULT;
	memcpy(&v, m + MEM32_LEN, 8);
	b = vc_buf_alloc(vc, file, v, false);
	if (IS_ERR(b))
		return PTR_ERR(b);
	v = b->iova;
	memcpy(m + MEM32_PA, &v, 8);
	v = 0;
	memcpy(m + MEM32_COOKIE, &v, 8);
	if (copy_to_user(arg, m, sizeof(m))) {
		vc_buf_free(vc, file, b->iova);
		return -EFAULT;
	}
	return 0;
}

static long vc_free_noncache(struct vc_dev *vc, struct file *file, void __user *arg)
{
	u8 m[MEM32_SIZE];
	u64 v;
	long ret;

	if (copy_from_user(m, arg, sizeof(m)))
		return -EFAULT;
	memcpy(&v, m + MEM32_PA, 8);
	ret = vc_buf_free(vc, file, v);
	if (ret)
		return ret;
	v = 0;
	memcpy(m + MEM32_PA, &v, 8);
	return copy_to_user(arg, m, sizeof(m)) ? -EFAULT : 0;
}

static long vc_ioctl(struct file *file, unsigned int cmd, unsigned long a)
{
	struct vc_file *vf = file->private_data;
	struct vc_dev *vc = vf->vc;
	void __user *arg = in_compat_syscall() ? compat_ptr(a) : (void __user *)a;
	long ret = 0;

	switch (cmd) {
	case VCODEC_LOCKHW:
		return vc_lock_hw(vc, file, arg);
	case VCODEC_UNLOCKHW:
		return vc_unlock_hw(vc, file, arg);
	case VCODEC_WAITISR:
		return vc_wait_isr(vc, file, arg);
	case VCODEC_ALLOC_NON_CACHE_BUFFER:
		return vc_alloc_noncache(vc, file, arg);
	case VCODEC_FREE_NON_CACHE_BUFFER:
		return vc_free_noncache(vc, file, arg);
	case VCODEC_INC_PWR_USER:
		mutex_lock(&vc->lock);
		ret = vc_power_get(vc);
		if (!ret)
			vf->power_refs++;
		mutex_unlock(&vc->lock);
		return ret;
	case VCODEC_DEC_PWR_USER:
		mutex_lock(&vc->lock);
		if (vf->power_refs > 0) {
			vf->power_refs--;
			vc_power_put(vc);
		}
		mutex_unlock(&vc->lock);
		return 0;
	case VCODEC_GET_CORE_NUMBER:
		return put_user((int)nr_cpu_ids, (int __user *)arg);
	case VCODEC_INITHWLOCK:
	case VCODEC_DEINITHWLOCK:
	case VCODEC_SET_THREAD_ID:
	case VCODEC_INC_ENC_EMI_USER:
	case VCODEC_DEC_ENC_EMI_USER:
	case VCODEC_INC_DEC_EMI_USER:
	case VCODEC_DEC_DEC_EMI_USER:
	case VCODEC_GET_CPU_LOADING_INFO:
	case VCODEC_GET_CORE_LOADING:
	case VCODEC_SET_CPU_OPP_LIMIT:
	case VCODEC_MB:
	case VCODEC_SET_LOG_COUNT:
	case _IOW('M', 0x37, unsigned int):	/* eVideoSetParam: DVFS/bandwidth hints */
		return 0;	/* bookkeeping Fire OS's kernel did for DVFS, bandwidth and logs */

	case VCX_ALLOC: {
		struct vcx_buf vb;
		struct vc_buf *b;

		if (copy_from_user(&vb, arg, sizeof(vb)))
			return -EFAULT;
		/* Avoid whole-buffer cache flushes before each encode. The encoder
		 * consumes linear NV12 and has little CPU access to working buffers. */
		b = vc_buf_alloc(vc, file, vb.size, vb.cached && !IS_ENABLED(VENC_COMPAT));
		if (IS_ERR(b))
			return PTR_ERR(b);
		vb.iova = b->iova;
		vb.size = b->size;
		if (copy_to_user(arg, &vb, sizeof(vb))) {
			vc_buf_free(vc, file, b->iova);
			return -EFAULT;
		}
		return 0;
	}
	case VCX_FREE: {
		struct vcx_buf vb;

		if (copy_from_user(&vb, arg, sizeof(vb)))
			return -EFAULT;
		return vc_buf_free(vc, file, vb.iova);
	}
	case VCX_SYNC: {
		struct vcx_sync vs;
		struct vc_buf *b;

		if (copy_from_user(&vs, arg, sizeof(vs)))
			return -EFAULT;
		mutex_lock(&vc->lock);
		list_for_each_entry(b, &vc->bufs, node) {
			if (b->file != file || (vs.iova && b->iova != vs.iova))
				continue;
			vc_buf_sync(b, vs.dir);
			if (vs.iova)
				break;
		}
		mutex_unlock(&vc->lock);
		return 0;
	}
	default:
		if (!vc->warned_unknown) {
			vc->warned_unknown = true;
			dev_info(vc->dev, "ioctl %#x not handled (reported once)\n", cmd);
		}
		return 0;
	}
}

/* ---- mmap ---- */

static void vc_reg_vma_open(struct vm_area_struct *vma)
{
	struct vc_dev *vc = vma->vm_private_data;

	mutex_lock(&vc->lock);
	vc_power_get(vc);
	mutex_unlock(&vc->lock);
}

static void vc_reg_vma_close(struct vm_area_struct *vma)
{
	struct vc_dev *vc = vma->vm_private_data;

	mutex_lock(&vc->lock);
	vc_power_put(vc);
	mutex_unlock(&vc->lock);
}

static const struct vm_operations_struct vc_reg_vm_ops = {
	.open = vc_reg_vma_open,
	.close = vc_reg_vma_close,
};

static void vc_buf_vma_open(struct vm_area_struct *vma)
{
	struct vc_buf *b = vma->vm_private_data;

	kref_get(&b->ref);
}

static void vc_buf_vma_close(struct vm_area_struct *vma)
{
	struct vc_buf *b = vma->vm_private_data;

	kref_put(&b->ref, vc_buf_release);
}

static const struct vm_operations_struct vc_buf_vm_ops = {
	.open = vc_buf_vma_open,
	.close = vc_buf_vma_close,
};

static int vc_mmap(struct file *file, struct vm_area_struct *vma)
{
	struct vc_file *vf = file->private_data;
	struct vc_dev *vc = vf->vc;
	unsigned long off = vma->vm_pgoff << PAGE_SHIFT;
	unsigned long len = vma->vm_end - vma->vm_start;
	struct vc_buf *b;
	int ret;

	/* A buffer first: its device address is its offset. */
	mutex_lock(&vc->lock);
	b = vc_buf_find(vc, off);
	if (b)
		kref_get(&b->ref);
	mutex_unlock(&vc->lock);
	if (b) {
		if (len > b->size) {
			ret = -EINVAL;
			goto put;
		}
		vma->vm_pgoff = 0;
		if (b->cached)
			ret = dma_mmap_noncontiguous(vc->dev, vma, len, b->sgt);
		else
			ret = dma_mmap_coherent(vc->dev, vma, b->cpu, b->iova, len);
		if (ret)
			goto put;
		vma->vm_private_data = b;
		vma->vm_ops = &vc_buf_vm_ops;
		return 0;
put:
		kref_put(&b->ref, vc_buf_release);
		return ret;
	}

	/* Then the decoder's registers. */
	if (off >= CODEC_BASE && len <= CODEC_SIZE && off + len <= CODEC_BASE + CODEC_SIZE) {
		mutex_lock(&vc->lock);
		ret = vc_power_get(vc);
		mutex_unlock(&vc->lock);
		if (ret)
			return ret;
		vma->vm_page_prot = pgprot_noncached(vma->vm_page_prot);
		vm_flags_set(vma, VM_IO | VM_DONTEXPAND | VM_DONTDUMP);
		ret = remap_pfn_range(vma, vma->vm_start, vma->vm_pgoff, len, vma->vm_page_prot);
		if (ret) {
			mutex_lock(&vc->lock);
			vc_power_put(vc);
			mutex_unlock(&vc->lock);
			return ret;
		}
		vma->vm_private_data = vc;
		vma->vm_ops = &vc_reg_vm_ops;
		return 0;
	}
	dev_info_ratelimited(vc->dev, "mmap refused: offset %#lx length %#lx\n", off, len);
	return -EINVAL;
}

/* ---- open/release ---- */

static int vc_open(struct inode *inode, struct file *file)
{
	struct vc_dev *vc = container_of(file->private_data, struct vc_dev, mdev);
	struct vc_file *vf = kzalloc(sizeof(*vf), GFP_KERNEL);

	if (!vf)
		return -ENOMEM;
	vf->vc = vc;
	file->private_data = vf;
	return 0;
}

static int vc_release(struct inode *inode, struct file *file)
{
	struct vc_file *vf = file->private_data;
	struct vc_dev *vc = vf->vc;
	struct vc_buf *b, *t;
	LIST_HEAD(dead);

	mutex_lock(&vc->lock);
#ifndef VENC_COMPAT
	dev_info(vc->dev, "closed: %u decode interrupts so far\n", READ_ONCE(vc->isr_count));
#endif
	if (vc->owner == file) {
		dev_warn(vc->dev, "hardware lock released by close\n");
		vc_unlock_locked(vc);
	}
	while (vf->power_refs > 0) {
		vf->power_refs--;
		vc_power_put(vc);
	}
	list_for_each_entry_safe(b, t, &vc->bufs, node)
		if (b->file == file)
			list_move(&b->node, &dead);
	mutex_unlock(&vc->lock);
	list_for_each_entry_safe(b, t, &dead, node) {
		list_del(&b->node);
		kref_put(&b->ref, vc_buf_release);
	}
	kfree(vf);
	return 0;
}

static const struct file_operations vc_fops = {
	.owner = THIS_MODULE,
	.open = vc_open,
	.release = vc_release,
	.unlocked_ioctl = vc_ioctl,
	.compat_ioctl = vc_ioctl,
	.mmap = vc_mmap,
};

/* ---- platform driver ---- */

static int vc_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct vc_dev *vc;
	int ret;

	vc = devm_kzalloc(dev, sizeof(*vc), GFP_KERNEL);
	if (!vc)
		return -ENOMEM;
	vc->dev = dev;
	mutex_init(&vc->lock);
	init_waitqueue_head(&vc->lock_wq);
	init_waitqueue_head(&vc->isr_wq);
	spin_lock_init(&vc->isr_lock);
	INIT_LIST_HEAD(&vc->bufs);

	/* MISC is the node's first region; VDEC_SYS belongs to the vdecsys clock controller. */
	vc->misc = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(vc->misc))
		return PTR_ERR(vc->misc);
#ifndef VENC_COMPAT
	vc->sys = devm_ioremap(dev, CODEC_BASE, 0x100);
	if (!vc->sys)
		return -ENOMEM;
#endif

	ret = devm_clk_bulk_get_all(dev, &vc->clks);
	if (ret < 0)
		return dev_err_probe(dev, ret, "clocks\n");
	vc->nclks = ret;

	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return dev_err_probe(dev, ret, "dma mask\n");

	vc->irq = platform_get_irq(pdev, 0);
	if (vc->irq < 0)
		return vc->irq;
	ret = devm_request_irq(dev, vc->irq, vc_irq, IRQF_NO_AUTOEN, KBUILD_MODNAME, vc);
	if (ret)
		return dev_err_probe(dev, ret, "irq\n");

	pm_runtime_enable(dev);

	vc->mdev.minor = MISC_DYNAMIC_MINOR;
	vc->mdev.name = IS_ENABLED(VENC_COMPAT) ? "VencLab" : "Vcodec";
	vc->mdev.fops = &vc_fops;
	vc->mdev.mode = 0600;
	ret = misc_register(&vc->mdev);
	if (ret) {
		pm_runtime_disable(dev);
		return ret;
	}
	platform_set_drvdata(pdev, vc);
	dev_info(dev, "/dev/%s ready (%d clocks, irq %d)\n", vc->mdev.name, vc->nclks, vc->irq);
	return 0;
}

static void vc_remove(struct platform_device *pdev)
{
	struct vc_dev *vc = platform_get_drvdata(pdev);

	misc_deregister(&vc->mdev);
#ifdef VENC_COMPAT
	if (vc->isr_count)
		dev_info(vc->dev, "interrupts=%u lock_to_irq_us=%llu wait_us=%llu\n",
			 vc->isr_count, div_u64(vc->locked, vc->isr_count) / 1000,
			 div_u64(vc->waiting, vc->isr_count) / 1000);
#endif
	pm_runtime_disable(&pdev->dev);
}

static const struct of_device_id vc_of_match[] = {
#ifdef VENC_COMPAT
	{ .compatible = "mediatek,mt8183-vcodec-enc" },
#else
	{ .compatible = "mediatek,mt8183-vcodec-dec" },
#endif
	{ }
};
MODULE_DEVICE_TABLE(of, vc_of_match);

static struct platform_driver vc_driver = {
	.probe = vc_probe,
	.remove = vc_remove,
	.driver = {
		.name = IS_ENABLED(VENC_COMPAT) ? "venc-lab" : "vdec-compat",
		.of_match_table = vc_of_match,
	},
};
module_platform_driver(vc_driver);

MODULE_DESCRIPTION("Fire OS /dev/Vcodec interface for MT8183");
MODULE_LICENSE("GPL");
