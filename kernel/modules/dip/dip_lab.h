// SPDX-License-Identifier: GPL-2.0
int bind_test(int (*fn)(struct device *));
struct img_config_8183;
struct img_ipi_frameparam;
int panel_dip_packet(struct device *dip, struct img_config_8183 *cfg,
		     struct img_ipi_frameparam *param, bool execute);
