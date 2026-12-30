/* SPDX-License-Identifier: GPL-2.0 */
#include <linux/dma-mapping.h>
#include <linux/highmem.h>
#include <linux/scatterlist.h>
static struct sg_table *output;
static struct device *client;
#define INFO(n) (r + 0x150 + 4 * (n))
#define STALL BIT(23)

static u32 face_offset, face_length;

static int command(void __iomem *r, u32 cmd)
{
	u32 status;
	int ret;

	writel(0, INFO(17));
	if (cmd)
		writel(cmd, INFO(1));
	writel(readl(r + 0x110) & ~STALL, r + 0x110);
	if (cmd)
		writel(1, r + 0x118);
	/* Most of the inference runs without CPU intervention. Wake near
	 * completion, then poll at a low rate for the firmware acknowledgement.
	 */
	if (cmd == 0x22 && readl(INFO(12)) == 5)
		usleep_range(10000, 11000);
	else if (!cmd)
		usleep_range(4500, 5500);
	ret = readl_poll_timeout(INFO(17), status,
				 status == 0x100 && readl(INFO(0)) != 4, 400,
				 500000);

	/* Allow the firmware to finish its reply before stalling the core. */
	if (!ret)
		usleep_range(500, 750);
	writel(readl(r + 0x110) | STALL, r + 0x110);
	status = readl(INFO(0));
	if (ret || (status != 1 && status != 2))
		pr_err("cmd=%x wait=%d state=%x reply=%x\n", cmd, ret, status, readl(INFO(17)));
	pr_debug("cmd=%x wait=%d state=%x reply=%x version=%x\n", cmd, ret,
		 status, readl(INFO(17)), readl(INFO(20)));
	writel(1, r + 0x114);
	return ret ?: ((status == 1 || status == 2) ? 0 : -EIO);
}

static int boot(void __iomem *r, unsigned long rate)
{
	struct arm_smccc_res res;
	u32 ctrl, reset;
	int ret;

	arm_smccc_smc(0xc200051e, 0, 0, 0, 0, 0, 0, 0, &res);
	if (res.a0) {
		pr_err("APUSYS init status %ld\n", res.a0);
		return -EIO;
	}
	writel(0x7da00000, r + 0x1f8);
	ctrl = (readl(r + 0x110) & ~(GENMASK(29, 27) | GENMASK(16, 1))) |
	       BIT(31) | BIT(26) | BIT(19) | STALL | BIT(17);
	writel(ctrl, r + 0x110);
	reset = readl(r + 0xc) & ~(BIT(12) | BIT(8) | BIT(4));
	writel(reset | BIT(12), r + 0xc);
	udelay(1);
	writel(reset, r + 0xc);
	writel(reset | BIT(4) | BIT(8), r + 0xc);
	udelay(1);
	writel(reset, r + 0xc);
	udelay(1);
	arm_smccc_smc(0xc200051e, 1, 0, 0, 0, 0, 0, 0, &res);
	if (res.a0)
		return -EIO;
	writel(ctrl & ~BIT(17), r + 0x110);
	writel(readl(r + 0x13c) | BIT(22) | BIT(27) | BIT(28), r + 0x13c);
	writel(readl(r + 0x140) | BIT(4) | BIT(9), r + 0x140);
	writel(1, r + 0x114);
	ret = command(r, 0);
	if (!ret) {
		writel(0x78000000 + 0x1d50000, INFO(19));
		writel(scratch + 0x2000, INFO(21));
		writel(0x10000, INFO(22));
		writel(ktime_to_us(ktime_get()), INFO(23));
		writel(0x18070300, INFO(29));
		ret = command(r, 0x40);
	}
	if (!ret && stage >= 3) {
		writel(0x78000000 + face_offset - ALGO_BASE, INFO(12));
		writel(face_length, INFO(13));
		writel(rate / 1000, INFO(15));
		writel(rate / 1000, INFO(16));
		ret = command(r, 1);
	}
	if (!ret && !apunn && stage >= 4) {
		u32 *buf = cpu, *query = cpu + 0x1100;

		memset(cpu, 0, 0x2000);
		buf[0] = BIT(16) | 4;
		buf[1] = buf[2] = 1;
		buf[5] = 24;
		buf[6] = scratch + 0x1100;
		writel(1, INFO(12));
		writel(scratch, INFO(13));
		writel(scratch + 0x1000, INFO(14));
		writel(16, INFO(15));
		ret = command(r, 0x22);
		if (!ret && (query[0] != 40 || query[1] != 19 ||
			     query[2] != 520 || query[3] != INPUT_BYTES ||
			     query[4] != 756000 || query[5] != 144096))
			ret = -EPROTO;
	}
	return ret;
}

static int infer(void __iomem *r)
{
	int ret;

	static const u32 lengths[] = {INPUT_BYTES, INPUT_BYTES, 756000, 144096,
				      OUTPUT_BYTES};
	u32 *buf = cpu, *settings = cpu + 0x1000;
	u32 off = FRAME_OFFSET;
	unsigned int i;

	memset(cpu, 0, 0x2000);

	for (i = 0; i < ARRAY_SIZE(lengths); i++, buf += 16) {
		buf[0] = BIT(16) | i;
		buf[1] = buf[2] = 1;
		buf[5] = lengths[i];
		buf[6] = i == 4 ? sg_dma_address(output->sgl) : scratch + off;
		if (i != 4)
			off += PAGE_ALIGN(lengths[i]);
	}
	settings[0] = 630;
	settings[1] = 300;
	settings[3] = 1;
	writel(5, INFO(12));
	writel(scratch, INFO(13));
	writel(scratch + 0x1000, INFO(14));
	writel(16, INFO(15));
	/* Invalidate the output prefix to catch stale completions on reused
	 * DMA. */
	memset(features, 0, 256);
	flush_kernel_vmap_range(features, 256);
	dma_sync_sgtable_for_device(client, output, DMA_BIDIRECTIONAL);
	ret = command(r, 0x22);
	if (ret)
		return ret;
	dma_sync_sgtable_for_cpu(client, output, DMA_BIDIRECTIONAL);
	invalidate_kernel_vmap_range(features, OUTPUT_BYTES);
	if (!memchr_inv(features, 0, 256))
		return -ENODATA;
	return ret;
}

static void stop_core(void __iomem *r)
{
	u32 reset = readl(r + 0xc);
	writel(reset | BIT(4) | BIT(8), r + 0xc);
	readl(r + 0xc);
}

#define FW_BYTES 0x1d80000
#define FACE_DMA_BYTES                                                        \
	(FRAME_OFFSET + 2 * PAGE_ALIGN(INPUT_BYTES) + PAGE_ALIGN(756000) +     \
	 PAGE_ALIGN(144096))
#define DMA_BYTES (apunn ? FRAME_OFFSET + SZ_8M : FACE_DMA_BYTES)

/* One exclusive fd. Unwind in reverse allocation order even on partial setup.
 */
static struct iommu_domain *domain;
static struct iova_domain *iovad;
static struct iova *range, *algorithms;
static bool fw_mapped, program_mapped;
static unsigned long alias_bytes;

static void unmap_all(void)
{
	if (alias_bytes > 0x500000)
		iommu_unmap(domain, 0x7f500000, alias_bytes - 0x500000);
	if (alias_bytes)
		iommu_unmap(domain, 0x7de00000, min(alias_bytes, 0x500000UL));
	if (program_mapped)
		iommu_unmap(domain, 0x7da00000, SZ_4M);
	if (fw_mapped)
		iommu_unmap(domain, 0x78000000, FW_BYTES);
	if (features)
		dma_vunmap_noncontiguous(client, features);
	if (output)
		dma_free_noncontiguous(client, OUTPUT_BYTES, output,
				       DMA_BIDIRECTIONAL);
	output = NULL;
	if (cpu)
		dma_free_coherent(client, DMA_BYTES, cpu, scratch);
	if (algorithms)
		__free_iova(iovad, algorithms);
	if (range)
		__free_iova(iovad, range);
	if (client)
		put_device(client);
	client = NULL;
	cpu = features = NULL;
	range = algorithms = NULL;
	alias_bytes = 0;
	program_mapped = fw_mapped = false;
}

/* The allocator owns both address ranges before we install any mappings.
 * Map coherent workspace pages at the fixed execution and shared addresses.
 * The original DMA allocation remains live until both aliases are gone.
 */
static int map_workspace(phys_addr_t base)
{
	unsigned long i;
	int ret;
	const size_t fw = FW_BYTES;
	algorithms = alloc_iova(iovad, fw >> PAGE_SHIFT,
				(0x78000000 + fw - 1) >> PAGE_SHIFT, false);
	if (!algorithms || algorithms->pfn_lo != 0x78000)
		return -EBUSY;
	cpu = dma_alloc_coherent(client, DMA_BYTES, &scratch, GFP_KERNEL);
	if (!cpu) {
		return -ENOMEM;
	}
	if (!apunn) {
		/* The DSP needs a contiguous IOVA. Keep the tensor CPU-cacheable
		 * for the large copy to the ARM decoder. */
		output =
		    dma_alloc_noncontiguous(client, OUTPUT_BYTES, DMA_BIDIRECTIONAL,
					    GFP_KERNEL | __GFP_ZERO, 0);
		if (!output)
			return -ENOMEM;
		features = dma_vmap_noncontiguous(client, OUTPUT_BYTES, output);
		if (!features)
			return -ENOMEM;
		dma_sync_sgtable_for_cpu(client, output, DMA_BIDIRECTIONAL);
	}
	ret = iommu_map(domain, 0x78000000, base + ALGO_BASE, fw, IOMMU_READ,
			GFP_KERNEL);
	if (ret)
		return ret;
	fw_mapped = true;
	ret = iommu_map(domain, 0x7da00000, base, SZ_4M,
			IOMMU_READ | IOMMU_WRITE, GFP_KERNEL);
	if (ret)
		return ret;
	program_mapped = true;
	for (i = 0; i < 0xb00000; i += PAGE_SIZE) {
		phys_addr_t pa =
		    iommu_iova_to_phys(domain, scratch + 0x12000 + i);
		unsigned long dest =
		    i < 0x500000 ? 0x7de00000 + i : 0x7f000000 + i;

		if (!pa) {
			ret = -EINVAL;
			break;
		}
		ret = iommu_map(domain, dest, pa, PAGE_SIZE,
				IOMMU_READ | IOMMU_WRITE, GFP_KERNEL);
		if (ret)
			break;
		alias_bytes += PAGE_SIZE;
	}
	return ret;
}
