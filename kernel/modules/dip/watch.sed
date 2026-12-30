# SPDX-License-Identifier: GPL-2.0
/^#define MDP_PATH_MAX_COMPS/i #include "thread-layout.h"
/dma_sync_single_for_device(mdp->cmdq_clt/i\
		u32 start = cmd[i]->pkt.pa_base;\
		u32 bytes = cmd[i]->pkt.cmd_buf_size;\
		u64 *copy = kmemdup(cmd[i]->pkt.va_base, bytes, GFP_KERNEL);
/mbox send message fail/i\
			kfree(copy);
/mbox_client_txdone/r @DIP@/watch.inc
/data = (struct cmdq_cb_data \*)mssg;/a\
	if (data->sta) pr_err("mdp3 completion status %d\\n", data->sta);
/id = ctx->comp->public_id;$/a\
		if (id == MDP_COMP_ISP_IMGI || id == MDP_COMP_CAMIN)\
			continue;
/config = __get_config_offset(mdp, param, pp_idx);/c\
	config = param->param->type == 5 && !pp_idx && !param->mdp_ctx ?\
		param->config : __get_config_offset(mdp, param, pp_idx);
