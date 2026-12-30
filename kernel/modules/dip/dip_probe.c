// SPDX-License-Identifier: GPL-2.0
/* One-shot Kukui DIP control probe. Synthetic data only. */
#include <linux/completion.h>
#include <linux/dma-mapping.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/remoteproc/mtk_scp.h>
#include <linux/iommu.h>
#include "dip_lab.h"
#include "mtk-img-ipi.h"

static bool execute;
module_param(execute, bool, 0400);
static bool packet;
module_param(packet, bool, 0400);
static bool plan;
module_param(plan, bool, 0400);

struct reply {
	u64 handle;
	struct completion done;
	u32 usage, bytes;
};

static void receive(void *data, unsigned int len, void *priv)
{
	struct reply *r = priv;
	struct img_ipi_param *msg = data;

	r->handle = len == sizeof(*msg) ? msg->frm_param.handle : 0;
	r->bytes = len;
	r->usage = len >= sizeof(msg->usage) ? msg->usage : 0;
	complete(&r->done);
}

static int exchange(struct mtk_scp *scp, struct reply *r, u32 usage, u32 frame)
{
	struct img_ipi_param msg = { .usage = usage };
	ktime_t start = ktime_get();
	int ret;

	static_assert(sizeof(msg) == 16);
	if (usage == IMG_IPI_FRAME) {
		msg.frm_param.handle = 1;
		msg.frm_param.scp_addr = frame;
	}
	reinit_completion(&r->done);
	ret = scp_ipi_send(scp, SCP_IPI_DIP, &msg, sizeof(msg), 0);
	if (ret)
		return ret;
	if (!wait_for_completion_timeout(&r->done, msecs_to_jiffies(250)))
		return -ETIMEDOUT;
	pr_info("dip_probe request=%u reply=%u bytes=%u us=%lld\n",
		usage, r->usage, r->bytes, ktime_us_delta(ktime_get(), start));
	if (frame && r->handle != 1)
		return -EPROTO;
	return r->bytes == sizeof(msg) && r->usage == usage ? 0 : -EPROTO;
}

#include "blocks.inc"
#include "dip_plan.inc"
#include "curve.inc"
#include <linux/sort.h>
#include "pattern.inc"
#include "calibration.inc"

/* Q9 gains in BGGR order, signed Q9 matrix in RGB row order.
 * Queue zero fetches these again at frame start. */
static void set_color(void *mem, const u16 gains[4], const s16 matrix[9])
{
	u32 *t = mem + TUNING;

	for (unsigned i = 0; i < 2; i++)
		t[0x1448/4+i] = gains[i*2] | (u32)gains[i*2+1] << 16;
	for (unsigned i = 0; i < 3; i++) {
		const s16 *row = matrix + i*3;

		t[0x2080/4+i*2] = (row[0] & 0x1fff) | (row[1] & 0x1fff) << 16;
		t[0x2084/4+i*2] = row[2] & 0x1fff;
	}
	dma_wmb();
}

#include "stream.inc"

static unsigned frames = 1;
module_param(frames, uint, 0400);
static int elapsed[600];

static void tune(void *mem)
{
	u32 *t = mem + TUNING;
	for (int i = 0; i < 192; ++i)
		t[0x2180/4+i] = knots[i] * 0x100401;
	/* Clear gamma bypass, preserve the endpoint. The SCP firmware's
	 * own demosaic word at 0x1588, 0x35, gets the brightness of greys wrong. 0x02 is our pick
	 * from trying all 256 low bytes (docs/camera-isp.md). */
	t[0x2480/4]&=~1;
	t[0x1588/4]=0x02;
	for (unsigned i=0;i<4;i++) {
		t[0x11c0/4+i]=0x1f00;
		t[0x11d0/4+i]=546;
	}
	t[0x1440/4]=t[0x1444/4]=0x0fff0fff;
	t[0x1448/4]=t[0x144c/4]=0x02000200;
	t[0x1450/4]=t[0x1454/4]=0x0fff0fff;
	t[0xc/4] |= BIT(11) | BIT(2) | block_bits(0xc); /* OBC2 and PGN */
	t[0x4/4] |= block_bits(0x4);
	t[0x8/4] |= block_bits(0x8);
	write_blocks(t);
	tune_history(t);
	tune_map(t);
	dma_wmb();
}

static int firmware_test(struct device *dev)
{
	struct device_node *node;
	struct platform_device *pdev;
	struct mtk_scp *scp;
	struct reply r = {};
	void *mem = NULL;
	dma_addr_t pa = 0;
	struct sg_table sg = {};
	bool mapped = false;
	int ret = -ENODEV, end;

	/* scp_ipi_register replaces any previous handler. Trial kernel only. */
	node = of_find_compatible_node(NULL, NULL, "mediatek,mt8183-dip");
	if (node) {
		of_node_put(node);
		return -EBUSY;
	}
	node = of_find_compatible_node(NULL, NULL, "mediatek,mt8183-scp");
	if (!node)
		return ret;
	pdev = of_find_device_by_node(node);
	of_node_put(node);
	if (!pdev)
		return ret;
	device_lock(&pdev->dev);
	scp = platform_get_drvdata(pdev);
	if (!scp || !pdev->dev.driver)
		goto out;
	init_completion(&r.done);
	ret = scp_ipi_register(scp, SCP_IPI_DIP, receive, &r);
	if (ret)
		goto out;
	ret = exchange(scp, &r, IMG_IPI_INIT, 0);
	if (!ret && plan) {
		mem = dma_alloc_coherent(scp_get_device(scp), TOTAL, &pa, GFP_KERNEL);
		ret = -ENOMEM;
		if (!mem)
			goto stop;
		ret = dma_get_sgtable(scp_get_device(scp), &sg, mem, pa, TOTAL);
		if (ret)
			goto stop;
		dma_set_max_seg_size(dev, TOTAL);
		ret = dma_map_sgtable(dev, &sg, DMA_BIDIRECTIONAL, DMA_ATTR_SKIP_CPU_SYNC);
		if (ret)
			goto stop;
		mapped = true;
		ret = -EIO;
		if (sg.nents != 1 || sg_dma_len(sg.sgl) != TOTAL)
			goto stop;
		for (size_t off = 0; off < TOTAL; off += PAGE_SIZE)
			if (iommu_iova_to_phys(iommu_get_domain_for_dev(dev),
					       sg_dma_address(sg.sgl) + off) != pa + off)
				goto stop;
		if (stream) {
			video_out = dma_alloc_noncontiguous(dev, VIDEO_BYTES, DMA_FROM_DEVICE,
							    GFP_KERNEL | __GFP_ZERO, 0);
			if (!video_out) {
				ret = -ENOMEM;
				goto stop;
			}
			if (video_out->nents != 1 || sg_dma_len(video_out->sgl) < VIDEO_BYTES)
				goto stop;
			ret = alloc_history(dev) ?: alloc_map(dev);
			if (ret)
				goto stop;
		}
		pattern(mem, 0);
		memset(mem + Y, 0xa5, LENS - Y);
		ret = plan_raw(scp, &r, mem, pa, sg_dma_address(sg.sgl));
		if (!ret && packet) {
			typeof(panel_dip_packet) *prepare = symbol_get(panel_dip_packet);
			unsigned total_us = 0;

			if (stream) {
				ret = serve_frames(dev, mem, prepare);
				if (ret == -EINPROGRESS) {
					scp_ipi_unregister(scp, SCP_IPI_DIP);
					goto out;
				}
			}
			for (unsigned f = 0; !stream && f < frames; ++f) {
				ktime_t start;

				if (f && lens && (!calibrated || f == 1))
					lens_pattern(mem, f);
				else if (f && !lens)
					pattern(mem, f);
				if (calibrated && f) {
					memcpy(mem+LENS,assets+((f-1)%7)*BANK_BYTES,BANK_BYTES);
					dma_wmb();
				}
				start = ktime_get();
				ret = prepare ? prepare(dev, mem + CONFIG_OFFSET, mem + FRAME, execute) : -ENODEV;
				elapsed[f] = ktime_us_delta(ktime_get(), start);
				total_us += elapsed[f];
				if (ret == -EINPROGRESS) {
					/* Keep the active mapping and MDP pinned until reboot. */
					scp_ipi_unregister(scp, SCP_IPI_DIP);
					goto out;
				}
				if (!ret && execute && lens && f)
					ret = calibrated ? check_asset(mem, (f-1)%7) : check_lens(mem, f);
				else if (!ret && execute)
					ret = check_pattern(mem, f);
				if (ret)
					break;
				cond_resched();
			}
			if (!stream && !ret && execute) {
				sort(elapsed, frames, sizeof(int), compare_us, NULL);
				pr_info("dip_pixels verified=%u mean_us=%u p95=%d p99=%d max=%d\n",
					frames, total_us/frames, elapsed[(frames-1)*95/100],
					elapsed[(frames-1)*99/100], elapsed[frames-1]);
			}
			if (prepare)
				symbol_put(panel_dip_packet);
		}
	}
stop:
	end = exchange(scp, &r, IMG_IPI_DEINIT, 0);
	if (video_out) {
		dma_free_noncontiguous(dev, VIDEO_BYTES, video_out, DMA_FROM_DEVICE);
		video_out = NULL;
	}
	free_history(dev);
	free_map(dev);
	if (mapped)
		dma_unmap_sgtable(dev, &sg, DMA_BIDIRECTIONAL, DMA_ATTR_SKIP_CPU_SYNC);
	if (sg.sgl)
		sg_free_table(&sg);
	if (mem && !end)
		dma_free_coherent(scp_get_device(scp), TOTAL, mem, pa);
	else if (mem)
		pr_err("dip_probe retaining SCP allocation until reboot after teardown failure\n");
	scp_ipi_unregister(scp, SCP_IPI_DIP);
	if (!ret)
		ret = end;
out:
	device_unlock(&pdev->dev);
	put_device(&pdev->dev);
	return ret;
}

static bool bind_only;
module_param(bind_only, bool, 0400);

static int __init dip_probe_init(void)
{
	/* Every mode that plans a frame needs the curve. */
	if (stream || plan) {
		int ret = load_curve();

		if (ret)
			return ret;
	}
	if (stream) {
		int ret;

		lens = plan = packet = true;
		ret = load_assets();
		if (!ret)
			ret = misc_register(&camera_device);
		if (ret)
			kvfree(assets);
		return ret;
	}
	if (native && calibrated)
		return -EINVAL;
	if (!frames || frames > ARRAY_SIZE(elapsed))
		return -EINVAL;
	if (calibrated) {
		int ret;

		if (!lens || !plan || !packet || !execute || (frames != 8 && frames != 600))
			return -EINVAL;
		ret = load_assets();
		if (!ret)
			ret = bind_test(firmware_test);
		kvfree(assets);
		assets = NULL;
		return ret;
	}
	if (bind_only || plan)
		return bind_test(plan ? firmware_test : NULL);
	return firmware_test(NULL);
}

static void __exit dip_probe_exit(void)
{
	if (stream) {
		misc_deregister(&camera_device);
		kvfree(assets);
	}
}
module_init(dip_probe_init);
module_exit(dip_probe_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Kukui DIP planning probe");
