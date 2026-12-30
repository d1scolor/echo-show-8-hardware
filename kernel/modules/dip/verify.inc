// SPDX-License-Identifier: GPL-2.0
	{
		/* Only allow the exact synthetic NV12 resize graph on this firmware. */
		struct img_config_8183 *cfg = &task.config->config_8183;
		static const u32 ids[] = {11, 13, 14, 18, 20};

		static_assert(offsetof(struct img_ipi_frameparam, config_data.pa) == 0x2a4);
		static_assert(sizeof(struct img_compparam_8183) == 1896);
		ret = -EINVAL;
		if (param.num_inputs != 1 || param.num_outputs != 1 ||
		    param.inputs[0].buffer.format.width != 1920 ||
		    param.inputs[0].buffer.format.height != 1080 ||
		    param.outputs[0].buffer.format.width != 1280 ||
		    param.outputs[0].buffer.format.height != 720)
			goto worker_end;
		if (cfg->num_components != ARRAY_SIZE(ids) || cfg->num_subfrms != 6)
			goto worker_end;
		for (unsigned i = 0; i < ARRAY_SIZE(ids); ++i) {
			const struct img_compparam_8183 *c = &cfg->components[i];

			if (c->type != ids[i] || c->num_subfrms != 6 ||
			    c->input || c->num_outputs != 1 || c->outputs[0])
				goto worker_end;
		}
		for (unsigned i = 0; i < 2; ++i)
			if (cfg->components[0].rdma.iova[i] != param.inputs[0].buffer.iova[i] ||
			    cfg->components[4].wrot.iova[i] != param.outputs[0].buffer.iova[i])
				goto worker_end;
		/* Kukui returns VPP index zero. MT8183 GCE addresses MMSYS
		 * through subsystem 1 (SUBSYS_1400XXXX). Restrict to the
		 * eight routing registers of this resize path. */
		for (unsigned t = 0; t < 6; ++t) {
			static const u32 routes[] = {0xf84, 0xf8c, 0xff0, 0xfc0,
						     0xfe0, 0xfd0, 0xff4, 0xfa8};
			struct img_mmsys_ctrl *ctrl = &cfg->ctrls[t];

			if (ctrl->num_sets != ARRAY_SIZE(routes))
				goto worker_end;
			for (unsigned i = 0; i < ARRAY_SIZE(routes); ++i) {
				struct img_mux *m = &ctrl->sets[i];

				if (m->reg != routes[i] || m->subsys_id || m->value > 1)
					goto worker_end;
				m->subsys_id = 1;
			}
		}
		pr_info_once("mdp3 probe verified resize graph\n");
		for (unsigned i = 0; !dispatch && i < 6; ++i) {
			const struct img_compparam_8183 *c = cfg->components;
			pr_info("mdp3 tile %u rd=%x/%x rsz=%x/%x wr=%x/%x\n", i,
				c[0].rdma.subfrms[i].src, c[0].rdma.subfrms[i].clip,
				c[2].rsz.subfrms[i].src, c[2].rsz.subfrms[i].clip,
				c[4].wrot.subfrms[i].src, c[4].wrot.subfrms[i].clip);
		}
		if (!dispatch)
			goto worker_end;
		{
			void __iomem *larb = ioremap(0x14017000, 4096);
			u32 rd, wr;

			if (!larb)
				goto worker_end;
			rd = readl(larb + 0x398) & 1;
			wr = readl(larb + 0x39c) & 1;
			iounmap(larb);
			pr_info_once("mdp3 larb0 translation rd=%u wr=%u\n", rd, wr);
			if (!rd || !wr)
				goto worker_end;
		}
		ret = 0;
	}
