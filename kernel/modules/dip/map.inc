// SPDX-License-Identifier: GPL-2.0
/* Local contrast: the ISP reads a small picture of the scene's brightness (its LCEI and DEPI
 * ports, 12 bits in 16) beside the RAW one, and lifts or lowers each part of the frame along
 * the app's curve. The app computes the map and hands it over before each frame. */
#include <linux/highmem.h>
#define MAP_W 384
#define MAP_H 216
#define MAP_BYTES (MAP_W * MAP_H * 2)
#define MAP_PORTS (contrast() ? 0x180 : 0)	/* their bits in the port enables */
static struct sg_table *map_mem;
static void *map_cpu;
static u16 map_at[2];	/* where the plan holds its address, for the two ports */

static bool contrast(void)
{
	return blocks_on & BIT(CONTRAST);
}

static int alloc_map(struct device *dev)
{
	if (!contrast())
		return 0;
	if (xga)
		return -EINVAL;
	map_mem = dma_alloc_noncontiguous(dev, MAP_BYTES, DMA_TO_DEVICE, GFP_KERNEL | __GFP_ZERO, 0);
	if (!map_mem)
		return -ENOMEM;
	if (map_mem->nents != 1 || sg_dma_len(map_mem->sgl) < MAP_BYTES ||
	    upper_32_bits(sg_dma_address(map_mem->sgl) + MAP_BYTES - 1))
		return -ERANGE;
	map_cpu = dma_vmap_noncontiguous(dev, MAP_BYTES, map_mem);
	return map_cpu ? 0 : -ENOMEM;
}

static void free_map(struct device *dev)
{
	if (map_cpu)
		dma_vunmap_noncontiguous(dev, map_cpu);
	if (map_mem)
		dma_free_noncontiguous(dev, MAP_BYTES, map_mem, DMA_TO_DEVICE);
	map_cpu = NULL;
	map_mem = NULL;
}

/* The firmware takes the map from a note beside the tuning, and plans for one that lies 128K
 * after it. Its real place goes in afterwards (find_map). */
#define MAP_NOTE 0x7028
#define MAP_PLANNED (TUNING + 0x20000)

static int plan_map(void *mem)
{
	u32 *note = mem + TUNING + MAP_NOTE;

	if (!contrast())
		return 0;
	if (!map_mem)
		return -EINVAL;
	static_assert(TUNING + MAP_NOTE + 40 <= CONFIG_OFFSET);
	note[0] = 1;
	note[3] = MAP_W;
	note[4] = MAP_H;
	note[7] = MAP_W * 2;
	return 0;
}

static int find_map(u32 *mem, dma_addr_t io)
{
	unsigned int found = 0;

	if (!contrast())
		return 0;
	for (unsigned int w = 0; w < CONFIG_OFFSET / 4; w++)
		if (mem[w] == io + MAP_PLANNED && w != (TUNING + MAP_NOTE + 24) / 4) {
			if (found < ARRAY_SIZE(map_at))
				map_at[found] = w;
			found++;
		}
	if (found != ARRAY_SIZE(map_at)) {
		pr_err("dip_map places=%u\n", found);
		return -EPROTO;
	}
	for (unsigned int i = 0; i < ARRAY_SIZE(map_at); i++)
		mem[map_at[i]] = sg_dma_address(map_mem->sgl);
	return 0;
}

/* The driver's words: how the map lies over the whole picture. */
static void tune_map(u32 *t)
{
	if (!contrast())
		return;
	t[0x2100/4] = 0;
	t[0x2104/4] = (MAP_H - 1) * 0x8000 / (raw_h - 1) << 16 | (MAP_W - 1) * 0x8000 / (raw_w - 1);
	t[0x2108/4] = MAP_H << 16 | MAP_W;
	/* Read by the firmware: the map's size, the picture's place and height. */
	t[0x5550/4] = MAP_H << 16 | MAP_W;
	t[0x5554/4] = 0;
	t[0x5558/4] = raw_h;
}

static int take_map(struct device *dev, u64 from)
{
	if (!map_cpu)
		return -ENODEV;
	dma_sync_sgtable_for_cpu(dev, map_mem, DMA_TO_DEVICE);
	if (copy_from_user(map_cpu, u64_to_user_ptr(from), MAP_BYTES))
		return -EFAULT;
	flush_kernel_vmap_range(map_cpu, MAP_BYTES);
	dma_sync_sgtable_for_device(dev, map_mem, DMA_TO_DEVICE);
	return 0;
}
