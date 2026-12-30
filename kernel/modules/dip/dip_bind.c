// SPDX-License-Identifier: GPL-2.0
/* Temporary MT8183 DIP resource test. Optional synchronous frame callback. */
#include <linux/clk.h>
#include <linux/dma-mapping.h>
#include <linux/iommu.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <dt-bindings/clock/mt8183-clk.h>
#include <dt-bindings/memory/mt8183-larb-port.h>
#include <dt-bindings/power/mt8183-power.h>

#include "dip_lab.h"

static int (*run)(struct device *);
static int result = -ENODEV;
static int probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct iommu_domain *domain = iommu_get_domain_for_dev(dev);
	struct clk_bulk_data *clks;
	dma_addr_t dma;
	void *mem;
	int n, ret;

	if (!domain || !dev->pm_domain)
		return -ENODEV;
	n = devm_clk_bulk_get_all(dev, &clks);
	if (n != 4)
		return n < 0 ? n : -EINVAL;
	pm_runtime_enable(dev);
	ret = pm_runtime_resume_and_get(dev);
	if (ret < 0)
		goto disable;
	ret = clk_bulk_prepare_enable(n, clks);
	if (ret)
		goto suspend;
	mem = dma_alloc_coherent(dev, PAGE_SIZE, &dma, GFP_KERNEL);
	ret = -ENOMEM;
	if (mem) {
		ret = !upper_32_bits(dma) && iommu_iova_to_phys(domain, dma) ? 0 : -EIO;
		dma_free_coherent(dev, PAGE_SIZE, mem, dma);
	}
	if (!ret && run)
		ret = run(dev);
	if (ret == -EINPROGRESS) {
		result = ret;
		return 0;
	}
	clk_bulk_disable_unprepare(n, clks);
suspend:
	pm_runtime_put_sync(dev);
disable:
	pm_runtime_disable(dev);
	result = ret;
	return ret;
}

static const struct of_device_id ids[] = {
	{ .compatible = "panel,mt8183-dip-lab" }, {}
};
static struct platform_driver driver = {
	.driver = { .name = "panel-dip-lab", .of_match_table = ids },
	.probe = probe,
};

int bind_test(int (*fn)(struct device *))
{
	struct device_node *soc, *mm, *larb, *img, *iommu, *node, *existing;
	struct of_changeset cs;
	u32 reg[] = {0, 0x15022000, 0, 0x6000};
	u32 clocks[] = {0, CLK_IMG_LARB5, 0, CLK_IMG_DIP,
			0, CLK_MM_MDP_DL_TXCK, 0, CLK_MM_MDP_DL_RX};
	/* Every port the image path may use: one left out would reach memory untranslated. */
	u32 ports[] = {0, M4U_PORT_CAM_IMGI, 0, M4U_PORT_CAM_LCEI,
		       0, M4U_PORT_CAM_VIPI, 0, M4U_PORT_CAM_IMG3O};
	u32 power[2];
	int ret = -ENODEV;

	run = fn;
	existing = of_find_node_by_path("/soc/dip@15022000");
	if (existing) {
		of_node_put(existing);
		return -EBUSY;
	}
	mm = of_find_node_by_path("/soc/syscon@14000000");
	soc = of_find_node_by_path("/soc");
	larb = of_find_node_by_path("/soc/larb@15021000");
	img = of_find_node_by_path("/soc/syscon@15020000");
	iommu = of_find_node_by_path("/soc/iommu@10205000");
	if (!mm || !mm->phandle || !soc || !larb || !img || !iommu || !img->phandle || !iommu->phandle ||
	    of_property_read_u32_array(larb, "power-domains", power, 2) ||
	    power[1] != MT8183_POWER_DOMAIN_ISP)
		goto put;
	clocks[0] = clocks[2] = img->phandle;
	clocks[4] = clocks[6] = mm->phandle;
	for (unsigned int i = 0; i < ARRAY_SIZE(ports); i += 2)
		ports[i] = iommu->phandle;
	of_changeset_init(&cs);
	node = of_changeset_create_node(&cs, soc, "dip@15022000");
	ret = -ENOMEM;
	if (!node)
		goto destroy;
	if (of_changeset_add_prop_string(&cs, node, "compatible", ids[0].compatible) ||
	    of_changeset_add_prop_u32_array(&cs, node, "reg", reg, 4) ||
	    of_changeset_add_prop_u32_array(&cs, node, "clocks", clocks, ARRAY_SIZE(clocks)) ||
	    of_changeset_add_prop_u32_array(&cs, node, "power-domains", power, 2) ||
	    of_changeset_add_prop_u32_array(&cs, node, "iommus", ports, ARRAY_SIZE(ports)))
		goto destroy;
	ret = of_changeset_apply(&cs);
	if (ret)
		goto destroy;
	ret = platform_driver_register(&driver);
	if (!ret) {
		if (result == -EINPROGRESS) {
			pr_err("dip_packet reboot required; keeping DMA resources pinned\n");
			__module_get(THIS_MODULE);
			goto put;
		}
		platform_driver_unregister(&driver);
		ret = result;
	}
	if (of_changeset_revert(&cs))
		ret = -EIO;
	pr_info("dip_bind resource test result=%d\n", ret);
destroy:
	of_changeset_destroy(&cs);
	of_node_put(node);
put:
	of_node_put(iommu);
	of_node_put(img);
	of_node_put(larb);
	of_node_put(soc);
	of_node_put(mm);
	return ret;
}
