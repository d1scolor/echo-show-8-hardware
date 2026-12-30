# SPDX-License-Identifier: GPL-2.0
/^struct img_output {/,/^} __packed;/ {
 /u32 flags/a\
	u64 pqid;
}
/^struct img_ipi_frameparam {/,/^} __packed;/ {
 /struct img_sw_addr self_data;/a\
	u32 frame_change;
}
