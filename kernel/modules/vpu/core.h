/* SPDX-License-Identifier: GPL-2.0 */
/* Experimental synchronous diagnostics for the matching 6.18.68 build only. */
#include <linux/arm-smccc.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/iommu.h>
#include <linux/iopoll.h>
#include <linux/iova.h>
#include <linux/platform_device.h>
#include <linux/pm_domain.h>
#include <linux/pm_runtime.h>

static unsigned int stage;
module_param(stage, uint, 0400);

/* 0 = recreate mappings, 1 = cycle power, 2 = retain up to 2.5 s,
 * 3 = retain for bursts up to 500 ms apart. Sampled at open. */
static unsigned int policy = 3, active_policy;
module_param(policy, uint, 0600);
static unsigned long boots, stops, jobs;
module_param(boots, ulong, 0400);
module_param(stops, ulong, 0400);
module_param(jobs, ulong, 0400);
#include "detector.h"
#include "boot.h"
static struct device *dev;
static struct clk *clks[5];
static void __iomem *regs;
static unsigned int nclks;
static bool attached, powered;
static unsigned int enabled;

/* Cycle power without unregistering the device or resolving five clocks on
 * every frame. The register mapping is only touched while the domain is on. */
static void power_off(void)
{
	if (!powered)
		return;
	if (enabled == ARRAY_SIZE(clks) && stage >= 2)
		stop_core(regs);
	while (enabled)
		clk_disable_unprepare(clks[--enabled]);
	pm_runtime_put_sync(dev);
	powered = false;
	stops++;
}

static void detach_core(void)
{
	power_off();
	if (regs)
		iounmap(regs);
	regs = NULL;
	while (nclks)
		clk_put(clks[--nclks]);
	if (attached) {
		pm_runtime_disable(dev);
		pm_genpd_remove_device(dev);
	}
	if (!IS_ERR_OR_NULL(dev))
		root_device_unregister(dev);
	dev = NULL;
	attached = powered = false;
}

static int attach_core(void)
{
	struct of_phandle_args pd = {.args_count = 1, .args = {13}};
	int ret;
	dev = root_device_register("athena-vpu-test");
	if (IS_ERR(dev))
		return PTR_ERR(dev);
	pd.np = of_find_compatible_node(NULL, NULL,
					"mediatek,mt8183-power-controller");
	if (!pd.np)
		return -ENODEV;
	ret = of_genpd_add_device(&pd, dev);
	of_node_put(pd.np);
	if (ret)
		return ret;
	attached = true;
	pm_runtime_enable(dev);
	while (nclks < ARRAY_SIZE(clks)) {
		struct of_phandle_args arg = {.args_count = 1};
		struct clk *c;

		arg.np = of_find_compatible_node(
		    NULL, NULL,
		    nclks < 2 ? "mediatek,mt8183-mmsys"
			      : "mediatek,mt8183-ipu_core0");
		arg.args[0] = nclks == 0 ? 6 : nclks == 1 ? 9 : nclks - 2;
		if (!arg.np)
			return -ENODEV;
		c = of_clk_get_from_provider(&arg);
		of_node_put(arg.np);
		if (IS_ERR(c)) {
			ret = PTR_ERR(c);
			return ret;
		}
		clks[nclks++] = c;
	}
	regs = ioremap(0x19180000, PAGE_SIZE);
	if (!regs)
		return -ENOMEM;
	return 0;
}

static int power_on(void)
{
	int ret;
	if (!regs) {
		ret = attach_core();
		if (ret)
			return ret;
	}
	ret = pm_runtime_resume_and_get(dev);
	if (ret < 0)
		return ret;
	powered = true;
	boots++;
	while (enabled < ARRAY_SIZE(clks)) {
		ret = clk_prepare_enable(clks[enabled]);
		if (ret)
			return ret;
		enabled++;
	}
	if (stage >= 2)
		return boot(regs, clk_get_rate(clks[4]));
	return 0;
}

static int setup(phys_addr_t base)
{
	client =
	    bus_find_device_by_name(&platform_bus_type, NULL, "1a050510.camsv");
	if (!client)
		return -ENODEV;
	domain = iommu_get_domain_for_dev(client);
	if (!domain || !iommu_is_dma_domain(domain) || !domain->iova_cookie)
		return -ENODEV;
	/* dma-iommu.c in this build embeds iovad first in iommu_dma_cookie. */
	iovad = (struct iova_domain *)domain->iova_cookie;
	if (iovad->granule != PAGE_SIZE)
		return -ENODEV;
	range = alloc_iova(iovad, 0x2100, 0x7faff, false);
	if (!range || range->pfn_lo != 0x7da00)
		return -EBUSY;
	return stage == 1 ? 0 : map_workspace(base);
}

static void idle_work(struct work_struct *work)
{
	mutex_lock(&job_lock);
	power_off();
	mutex_unlock(&job_lock);
}
static DECLARE_DELAYED_WORK(idle, idle_work);

static void stop_session(void)
{
	cancel_delayed_work_sync(&idle);
	detach_core();
	unmap_all();
}

static int exercise(phys_addr_t base)
{
	int ret = setup(base);
	if (!ret)
		ret = power_on();
	stop_session();
	return ret;
}
#include "submit.h"
