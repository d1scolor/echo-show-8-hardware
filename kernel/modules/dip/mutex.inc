// SPDX-License-Identifier: GPL-2.0
	/* The stock mutex helper was built with CONFIG_MTK_CMDQ=n.
	 * Mirror its enable packet using the allocated mutex and DT mapping. */
	{
		struct cmdq_client_reg reg;
		struct device *mdev = path->mdp_dev->mm_subsys[p->sub_id].mutex;
		u8 id = mutex->id;
		int ret;

		if (!CFG_CHECK(MT8183, p_id) || id >= 10 || !mutex->claimed)
			return -EINVAL;
		ret = cmdq_dev_get_client_reg(mdev, &reg, 0);
		if (ret)
			return ret;
		if (reg.offset != 0x6000 || reg.size != 0x1000)
			return -EINVAL;
		ret = cmdq_pkt_write(&cmd->pkt, reg.subsys,
				     reg.offset + 0x20 + id * 0x20, 1);
		if (ret)
			return ret;
	}
