// SPDX-License-Identifier: GPL-2.0
/* Read-only diagnostic for a stalled, retained session. Never log DMA addresses. */
#include <linux/io.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>

static int __init inspect(void)
{
	struct device_node *node = of_find_node_by_path("/soc/dip@15022000");
	struct platform_device *pdev;
	void __iomem *dip;
	int ret = -ENODEV;

	if (!node)
		return ret;
	pdev = of_find_device_by_node(node);
	of_node_put(node);
	if (!pdev)
		return ret;
	if (!pm_runtime_active(&pdev->dev) || !pdev->dev.driver ||
	    strcmp(pdev->dev.driver->name, "panel-dip-lab"))
		goto out;
	dip = ioremap(0x15022000, 8192);
	if (!dip)
		goto out;
	pr_info("dip_status start=%x enable=%x dma=%x cq_ctrl=%x cq_set=%d tile_set=%d\n",
		readl(dip), readl(dip+4), readl(dip+8), readl(dip+0x204),
		!!readl(dip+0x208), !!readl(dip+0x304));
	pr_info("dip_status rgb=%x dma_en=%x lsc=%x %x %x %x %x %x src=%x/%x stride=%x\n",
		readl(dip+12),readl(dip+16),readl(dip+0x1340),readl(dip+0x1344),
		readl(dip+0x1348),readl(dip+0x134c),readl(dip+0x1350),readl(dip+0x1360),
		readl(dip+0x570),readl(dip+0x574),readl(dip+0x578));
	pr_info("dip_status depi_err=%x lcei_err=%x imgi_err=%x cfg=%x %x %x\n",readl(dip+0x77c),readl(dip+0x780),readl(dip+0x760),readl(dip+0x66c),readl(dip+0x670),readl(dip+0x674));
	pr_info("dip_status bank_matches=%d offset_zero=%d\n",
		readl(dip+0x560) == readl(dip+0x500) +
			PAGE_ALIGN(PAGE_ALIGN(2400*1080) + 1280*1080),
		!readl(dip+0x568));
	iounmap(dip);
	ret = 0;
out:
	put_device(&pdev->dev);
	return ret;
}
static void __exit finish(void) {}
module_init(inspect);
module_exit(finish);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Read-only DIP timeout check");
