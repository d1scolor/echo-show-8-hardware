// SPDX-License-Identifier: GPL-2.0
		/* One pipe only. Never dereference cmd after submission. */
		if (!wait_event_timeout(mdp->callback_wq, !refcount_read(&mdp->job_count),
					msecs_to_jiffies(250))) {
			struct mbox_chan *ch = mdp->cmdq_clt[i]->chan;
			struct cmdq_thread *thr = ch->con_priv;
			void __iomem *base = thr->base;
			unsigned long flags;
			u32 offset, token, status, irq, op = 0;

			spin_lock_irqsave(&ch->lock, flags);
			offset = readl(base + CMDQ_THR_CURR_ADDR) - start;
			token = readl(base + CMDQ_THR_WAIT_TOKEN);
			status = readl(base + CMDQ_THR_CURR_STATUS);
			irq = readl(base + CMDQ_THR_IRQ_STATUS);
			spin_unlock_irqrestore(&ch->lock, flags);
			if (copy && offset < bytes && !(offset & 7))
				op = copy[offset / 8] >> 32;
			pr_err("mdp3 stalled offset=%u/%u op=%08x wait=%08x status=%x irq=%x\n",
			       offset, bytes, op, token, status, irq);
			{
				void __iomem *rd = mdp->comp[MDP_COMP_RDMA0]->regs;
				void __iomem *wr = mdp->comp[MDP_COMP_WROT0]->regs;
				void __iomem *mm = ioremap(0x14000000, 4096);

				pr_info("mdp3 rd en=%x pitch=%x src=%x mon=%x wr en=%x in=%x out=%x\n",
					readl(rd), readl(rd+0x60), readl(rd+0x70), readl(rd+0x408),
					readl(wr+0x7c), readl(wr+0x78), readl(wr+0x24));
				if (mm) {
					pr_info("mdp3 route %x %x %x %x %x %x %x %x\n",
						readl(mm+0xf84), readl(mm+0xf8c), readl(mm+0xff0),
						readl(mm+0xfc0), readl(mm+0xfe0), readl(mm+0xfd0),
						readl(mm+0xff4), readl(mm+0xfa8));
					iounmap(mm);
				}
			}
			/* MT8183 shutdown suspends and aborts all outstanding tasks,
			 * including register polls that mbox_flush cannot cancel. */
			ch->mbox->ops->shutdown(ch);
		}
		kfree(copy);
