// SPDX-License-Identifier: GPL-2.0
/* Default stage only reads LK directories. Stages 1-5 exercise core 0. */
#define pr_fmt(fmt) "vpu_catalog: " fmt
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/sizes.h>

#define DIRECTORY 0x29e0000
#define STRIDE 0xd38
#define ALGO_BASE 0xc00000
#define ALGO_END 0x2950000

static bool apunn;
module_param(apunn, bool, 0400);
#define VPU_ALGO (apunn ? "apu_lib_apunn" : "vpu_lib_dlfd_vpu0")
#include "core.h"
static int inspect(void __iomem *base)
{
	int face = 0, index = 0;
	unsigned int i, j;

	for (i = 0; i < 3; i++) {
		void __iomem *h = base + i * STRIDE;
		u32 count = readl(h + 0x41c);

		if (readl(h) != 0x17110109 || readl(h + 40) != STRIDE ||
		    readl(h + 48) > 50 || count > 50) {
			pr_err("unrecognized directory %u\n", i);
			return -EINVAL;
		}
		pr_info("image %u entries %u\n", i + 1, count);
		for (j = 0; j < count; j++) {
			void __iomem *a = h + 0x420 + 44 * j;
			u32 mask = readl(a) & 7;
			u32 off = readl(a + 4), len = readl(a + 8);
			char name[32];

			index++;
			memcpy_fromio(name, a + 12, sizeof(name));
			if (!memchr(name, 0, sizeof(name)) || !mask || !len ||
			    off < ALGO_BASE || off >= ALGO_END ||
			    len > ALGO_END - off) {
				pr_err("invalid descriptor %d\n", index);
				return -EINVAL;
			}
			if (!strcmp(name, VPU_ALGO)) {
				face |= mask;
				if (mask & 1) {
					face_offset = off;
					face_length = len;
				}
				pr_info(
				    "%s id=%d mask=%x offset=%x bytes=%u\n", VPU_ALGO,
				    index, mask, off, len);
			}
		}
	}
	return (face & 1) ? 0 : -ENOENT;
}

static int __init catalog_init(void)
{
	struct device_node *core = of_find_node_by_path("/vpu_core0");
	struct device_node *root, *child;
	struct resource r;
	u32 base, size;
	void __iomem *map;
	bool valid = false;
	int ret;

	if (!core)
		return -ENODEV;
	ret = of_property_read_u32(core, "bin-phy-addr", &base) ||
	      of_property_read_u32(core, "bin-size", &size);
	of_node_put(core);
	if (ret || size != 0x3010000 || !IS_ALIGNED(base, PAGE_SIZE))
		return -EINVAL;
	root = of_find_node_by_path("/reserved-memory");
	if (!root)
		return -ENODEV;
	for_each_child_of_node(root, child)
	{
		if (strstr(child->name, "-vpu_binary") &&
		    of_property_present(child, "no-map") &&
		    !of_address_to_resource(child, 0, &r) && r.start == base &&
		    resource_size(&r) == size)
			valid = true;
	}
	of_node_put(root);
	if (!valid)
		return -ENODEV;
	map = ioremap_wc((phys_addr_t)base + DIRECTORY, 3 * STRIDE);
	if (!map)
		return -ENOMEM;
	ret = inspect(map);
	iounmap(map);
	if (!ret && stage == 5) {
		binary = base;
		if (apunn) {
			detector.name = "vpu-apunn";
			detector.fops = &apu_ops;
		}
		return misc_register(&detector);
	}
	if (!ret && stage)
		ret = exercise(base);
	return ret;
}

static void __exit catalog_exit(void)
{
	if (stage == 5)
		misc_deregister(&detector);
}
module_init(catalog_init);
module_exit(catalog_exit);
MODULE_DESCRIPTION("Athena VPU firmware directory and core zero diagnostics");
MODULE_LICENSE("GPL");
