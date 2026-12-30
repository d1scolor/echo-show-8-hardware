// SPDX-License-Identifier: GPL-2.0-only
/*
 * mtk-mdp3-comp.c: Copyright (c) 2021 MediaTek Inc. (Ping-Hsun Wu)
 * mtk-mmsys.c: Copyright (c) 2014 MediaTek Inc. (James Liao)
 *
 * Modified by d1scolor between 2026-12-15 and 2026-12-31 for MT8183 only.
 * Adapted from ChromiumOS 5.10 mtk-mdp3-comp.c and
 * mtk-mmsys.c for the one verified IMGI -> CAMIN -> RSZ1 -> WDMA path. */
#include <dt-bindings/gce/mt8183-gce.h>
#include <linux/iommu.h>
#include <linux/of_platform.h>
#include "dip_lab.h"

/* The ISP's one-time setup, as the SCP's firmware (linux-firmware's mt8183/scp.img) does it for
 * every queue; only queue zero is used here. For each DMA channel: how much of its FIFO to use, and
 * at what fill level it asks the memory bus for priority. Nothing here affects the picture. Do not
 * start a queue here, the validated per-tile packet does that. */
static void dip_init_queue(struct cmdq_pkt *p)
{
	static const u16 channels[] = {
		0x34c,0x37c,0x3ac,0x3dc,0x40c,0x43c,0x46c,0x51c,0x54c,
		0x57c,0x5ac,0x5dc,0x60c,0x63c,0x66c,0x69c,0x6cc,0x7ec,
		0x81c,0x84c,0x87c,0x8ac,0x8dc,0x90c,0x93c
	};

	cmdq_pkt_write(p, SUBSYS_1502XXXX, 0x2024, U32_MAX);
	cmdq_pkt_write(p, SUBSYS_1502XXXX, 0x2204, 0x11);
	cmdq_pkt_write(p, SUBSYS_1502XXXX, 0x220c, 0x308);
	for (unsigned i = 0; i < ARRAY_SIZE(channels); ++i) {
		u32 reg = channels[i] + 0x2000;
		u32 n = (i == 7 || i == 10) ? 128 :
			(i == 3 || i == 4 || (i >= 13 && i <= 16)) ? 32 : 64;
		u32 low = i >= 17 ? n : n / 3;

		cmdq_pkt_write(p, SUBSYS_1502XXXX, reg, BIT(31) | n);
		cmdq_pkt_write(p, SUBSYS_1502XXXX, reg + 4, n * 0x10001);
		cmdq_pkt_write(p, SUBSYS_1502XXXX, reg + 8, low * 0x10001);
	}
}

static int link_reset(struct mdp_comp_ctx *ctx, struct mdp_cmdq_cmd *cmd)
{
	struct cmdq_pkt *p = &cmd->pkt;

	void __iomem *dip = ioremap(0x15022000, 4096);
	u32 ctrl, size, fifo;

	if (!dip)
		return -ENOMEM;
	ctrl = readl(dip + 0x204);
	size = readl(dip + 0x20c);
	fifo = readl(dip + 0x34c);
	iounmap(dip);
	pr_info_once("dip_packet init ctrl=%x size=%x fifo=%x\n", ctrl, size, fifo);
	if (ctrl != 0x11 || size != 0x308 || fifo != 0x80000040)
		dip_init_queue(p);
	cmdq_pkt_write_mask(p, SUBSYS_1400XXXX, 0x140, 0, BIT(3));
	cmdq_pkt_write_mask(p, SUBSYS_1400XXXX, 0x140, BIT(3), BIT(3));
	cmdq_pkt_write_mask(p, SUBSYS_1400XXXX, 0x144, 0, BIT(10));
	cmdq_pkt_write_mask(p, SUBSYS_1400XXXX, 0x144, BIT(10), BIT(10));
	return cmdq_pkt_write_mask(p, SUBSYS_1400XXXX, 0x994, 0, BIT(31));
}

static int isp_frame(struct mdp_comp_ctx *ctx, struct mdp_cmdq_cmd *cmd,
		     const struct v4l2_rect *compose)
{
	const struct isp_data_8183 *isp = &ctx->param->comp_8183.isp;
	if (isp->cq_idx || isp->dl_flags != BIT_ULL(9))
		return -EINVAL;
	for (unsigned i = 0; i < 4; ++i) {
		if (isp->smxi_iova[i])
			return -EINVAL;
		cmdq_pkt_write(&cmd->pkt, SUBSYS_1502XXXX, 0x2890 + 0x30*i, 0);
		cmdq_pkt_write(&cmd->pkt, SUBSYS_1502XXXX, 0x27d0 + 0x30*i, 0);
	}
	return cmdq_pkt_write(&cmd->pkt, SUBSYS_1502XXXX, 0x2208, isp->cq_iova);
}

static int isp_tile(struct mdp_comp_ctx *ctx, struct mdp_cmdq_cmd *cmd, u32 tile)
{
	MM_REG_CLEAR(cmd, CMDQ_EVENT_ISP_FRAME_DONE_P2_0);
	return cmdq_pkt_write(&cmd->pkt, SUBSYS_1502XXXX, 0x2304,
			      ctx->param->comp_8183.isp.tpipe_iova[tile]);
}

static int link_tile(struct mdp_comp_ctx *ctx, struct mdp_cmdq_cmd *cmd, u32 tile)
{
	const struct img_region *r = &ctx->param->comp_8183.subfrms[tile].in;
	u32 w = r->right - r->left + 1, h = r->bottom - r->top + 1;
	u32 dim = h << 16 | w;

	if (!w || !h || w > 1920 || h > 1080)
		return -EINVAL;
	cmdq_pkt_write_mask(&cmd->pkt, SUBSYS_1400XXXX, 0x934, dim, 0x3fff3fff);
	return cmdq_pkt_write_mask(&cmd->pkt, SUBSYS_1400XXXX, 0x994, dim, 0x3fff3fff);
}

static int isp_run(struct mdp_comp_ctx *ctx, struct mdp_cmdq_cmd *cmd)
{
	cmdq_pkt_write_mask(&cmd->pkt, SUBSYS_1502XXXX, 0x30, 0, BIT(9));
	cmdq_pkt_write_mask(&cmd->pkt, SUBSYS_1502XXXX, 0x2000, 1, 1);
	return cmdq_pkt_wfe(&cmd->pkt, CMDQ_EVENT_ISP_FRAME_DONE_P2_0, true);
}

static const struct mdp_comp_ops imgi_ops = {
	.init_comp = link_reset, .config_frame = isp_frame,
	.config_subfrm = isp_tile, .wait_comp_event = isp_run,
};
static const struct mdp_comp_ops relay_ops = { .config_subfrm = link_tile };

#include "submit.inc"

int panel_dip_packet(struct device *dip, struct img_config_8183 *cfg,
		     struct img_ipi_frameparam *param, bool execute)
{
	struct device_node *np;
	struct platform_device *pdev;
	struct mdp_dev *mdp;
	struct mdp_cmdq_cmd *cmd;
	struct mdp_cmdq_param task = { .config = (void *)cfg, .param = param };
	struct mdp_comp input = { .type = MDP_COMP_TYPE_IMGI,
		.public_id = MDP_COMP_ISP_IMGI, .inner_id = 4, .ops = &imgi_ops,
		.gce_event = { -1, -1 } };
	struct mdp_comp relay = { .type = MDP_COMP_TYPE_DL_PATH,
		.public_id = MDP_COMP_CAMIN, .inner_id = 9, .ops = &relay_ops,
		.gce_event = { -1, -1 } };
	int ret = -ENODEV;

	np = of_find_node_by_path("/soc/dma-controller0@14001000");
	if (!np)
		return ret;
	pdev = of_find_device_by_node(np);
	of_node_put(np);
	if (!pdev)
		return ret;
	mdp = platform_get_drvdata(pdev);
	if (!mdp || !mdp->comp[MDP_COMP_WDMA] || !mdp->comp[MDP_COMP_RSZ1] ||
	    !mdp->comp[MDP_COMP_PATH1_SOUT] || !mdp->cmdq_clt[0])
		goto out;
	if (iommu_get_domain_for_dev(dip) !=
	    iommu_get_domain_for_dev(mdp->comp[MDP_COMP_WDMA]->comp_dev))
		goto out;
	mutex_lock(&mdp->m2m_lock);
	ret = -EBUSY;
	if (mdp->comp[input.public_id] || mdp->comp[relay.public_id] ||
	    refcount_read(&mdp->job_count))
		goto unlock;
	input.mdp_dev = relay.mdp_dev = mdp;
	mdp->comp[input.public_id] = &input;
	mdp->comp[relay.public_id] = &relay;
	cmd = mdp_cmdq_prepare(mdp, &task, 0);
	mdp->comp[input.public_id] = NULL;
	mdp->comp[relay.public_id] = NULL;
	if (IS_ERR(cmd)) {
		ret = PTR_ERR(cmd);
		goto unlock;
	}
	ret = mdp_comp_clocks_on(&pdev->dev, cmd->comps, cmd->num_comps);
	if (!ret) {
		pr_info_once("dip_packet ready bytes=%zu\n", (size_t)cmd->pkt.cmd_buf_size);
		ret = submit_dip(mdp, cmd, execute);
		if (ret == -EINPROGRESS)
			goto unlock;
		mdp_comp_clocks_off(&pdev->dev, cmd->comps, cmd->num_comps);
	}
	mtk_mutex_unprepare(__get_mutex(mdp, &mdp->mdp_data->pipe_info[MDP_PIPE_IMGI]));
	cmdq_pkt_destroy(mdp->cmdq_clt[0], &cmd->pkt);
	kfree(cmd->comps);
	kfree(cmd);
unlock:
	mutex_unlock(&mdp->m2m_lock);
out:
	put_device(&pdev->dev);
	return ret;
}
EXPORT_SYMBOL_GPL(panel_dip_packet);
