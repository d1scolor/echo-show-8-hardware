# SPDX-License-Identifier: GPL-2.0
# ChromeOS 5.10 mtk-img-ipi.h, unused words retained for wire offsets.
s/u16 /u32 /g
s/s16 /s32 /g
s/:1;/;/
/struct mdp_rdma_subfrm_8183 {/,/^}/ {
 /u32 clip_ofst;/a\
	u32 tile_origin[2];
}
/u32 src_ctrl;/a\
	u32 comp_ctrl;
/u32 transform;/a\
	u32 dma_thresholds[10];
/struct mdp_rsz_subfrm_8183 {/,/^}/ {
 /u32 clip;/a\
	u32 extended_tile[9];
}
/struct mdp_rsz_data_8183 {/,/^}/ {
 /u32 control2;/a\
	u32 extended_control[11];
}
/u32 filter;/a\
	u32 extended_wrot[8];
