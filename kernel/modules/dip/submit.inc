// SPDX-License-Identifier: GPL-2.0
#include <linux/pm_runtime.h>

struct dip_wait {
	struct completion done;
	int status;
};

static void dip_done(struct mbox_client *cl, void *message)
{
	struct cmdq_cb_data *cb = message;
	struct mdp_cmdq_cmd *cmd = container_of(cb->pkt, struct mdp_cmdq_cmd, pkt);
	struct dip_wait *w = cmd->user_cb_data;

	w->status = cb->sta;
	complete(&w->done);
}

static int submit_dip(struct mdp_dev *mdp, struct mdp_cmdq_cmd *cmd, bool execute)
{
	struct cmdq_client *client = mdp->cmdq_clt[0];
	struct mbox_chan *ch = client->chan;
	struct cmdq_thread *thr = ch->con_priv;
	struct cmdq_pkt *pkt = &cmd->pkt;
	struct dip_wait w;
	unsigned long flags;
	void __iomem *l5, *l0;
	u32 read_ok, write_ok;
	ktime_t start;
	int ret;

	l5 = ioremap(0x15021000, 4096);
	l0 = ioremap(0x14017000, 4096);
	if (!l5 || !l0) {
		if (l5)
			iounmap(l5);
		if (l0)
			iounmap(l0);
		return -ENOMEM;
	}
	read_ok = readl(l5 + 0x380) & readl(l5 + 0x390) & 1;
	write_ok = readl(l0 + 0x3a0) & 1;
	iounmap(l5);
	iounmap(l0);
	pr_info_once("dip_packet translation imgi=%u wdma=%u\n", read_ok, write_ok);
	if (!read_ok || !write_ok || pkt->cmd_buf_size > pkt->buf_size)
		return -EIO;
	if (!execute)
		return 0;
	ret = pm_runtime_resume_and_get(ch->mbox->dev);
	if (ret < 0)
		return ret;
	init_completion(&w.done);
	w.status = -EIO;
	cmd->user_cb_data = &w;
	client->client.rx_callback = dip_done;
	dma_sync_single_for_device(ch->mbox->dev, pkt->pa_base,
				   pkt->cmd_buf_size, DMA_TO_DEVICE);
	start = ktime_get();
	ret = mbox_send_message(ch, pkt);
	if (ret < 0)
		goto restore;
	mbox_client_txdone(ch, 0);
	if (!wait_for_completion_timeout(&w.done, msecs_to_jiffies(250))) {
		u32 off = readl(thr->base + CMDQ_THR_CURR_ADDR) - (u32)pkt->pa_base;
		u32 wait = readl(thr->base + CMDQ_THR_WAIT_TOKEN);

		u32 stat = readl(thr->base + CMDQ_THR_CURR_STATUS);
		u32 irq = readl(thr->base + CMDQ_THR_IRQ_STATUS);

		pr_err("dip_packet timeout offset=%u wait=%x status=%x irq=%x\n",
		       off < pkt->cmd_buf_size ? off : U32_MAX, wait, stat, irq);
		ch->mbox->ops->shutdown(ch);
		ret = -EINPROGRESS;
	} else {
		ret = w.status ? -EINPROGRESS : 0;
		pr_info_once("dip_packet status=%d elapsed_us=%lld\n", w.status,
			ktime_us_delta(ktime_get(), start));
	}
	if (!ret) {
		void __iomem *regs = ioremap(0x15022000, 0x2000);
		if (regs) {
			pr_info_once("dip_curve ctrl=%x obc=%x gain=%x\n", readl(regs+12),
				     readl(regs+0x11c0),readl(regs+0x11d0));
			pr_info_once("dip_curve PGN=%x %x %x %x %x %x\n",
				readl(regs+0x1440),readl(regs+0x1444),readl(regs+0x1448),
				readl(regs+0x144c),readl(regs+0x1450),readl(regs+0x1454));
			iounmap(regs);
		}
	}
restore:
	spin_lock_irqsave(&ch->lock, flags);
	client->client.rx_callback = mdp_handle_cmdq_callback;
	cmd->user_cb_data = NULL;
	spin_unlock_irqrestore(&ch->lock, flags);
	pm_runtime_mark_last_busy(ch->mbox->dev);
	pm_runtime_put_autosuspend(ch->mbox->dev);
	return ret;
}
