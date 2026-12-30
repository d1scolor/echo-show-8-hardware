// SPDX-License-Identifier: GPL-2.0
/* The frame before, for the filter that compares with it. The ISP writes each finished frame at
 * the RAW picture's size (its IMG3O port, planar 4:2:0) and reads it back beside the next one
 * (VIPI). Two buffers take turns. The camera stands still: a pixel is compared with its own
 * place in the frame before. */
#define PAST_Y (raw_w * raw_h)
#define PAST_BYTES PAGE_ALIGN(PAST_Y * 3 / 2)
#define PLANES 3
#define PAST_PORTS (history() ? 0xe070 : 0)	/* their bits in the port enables */
static struct sg_table *past_mem;
static unsigned int past;	/* frames behind this one */
/* Where the plan holds the addresses the hardware reads from and writes to. */
static u16 past_at[2][PLANES];

static bool history(void)
{
	return blocks_on & BIT(PAST);
}

static u32 past_plane(unsigned int buffer, unsigned int plane)
{
	return sg_dma_address(past_mem->sgl) + buffer * PAST_BYTES +
	       (plane ? PAST_Y + (plane - 1) * PAST_Y / 4 : 0);
}

static int alloc_history(struct device *dev)
{
	past = 0;
	if (!history())
		return 0;
	if (xga)
		return -EINVAL;
	past_mem = dma_alloc_noncontiguous(dev, 2 * PAST_BYTES, DMA_BIDIRECTIONAL,
					   GFP_KERNEL | __GFP_ZERO, 0);
	if (!past_mem)
		return -ENOMEM;
	if (past_mem->nents != 1 || sg_dma_len(past_mem->sgl) < 2 * PAST_BYTES ||
	    upper_32_bits(sg_dma_address(past_mem->sgl) + 2 * PAST_BYTES - 1))
		return -ERANGE;
	return 0;
}

static void free_history(struct device *dev)
{
	if (past_mem)
		dma_free_noncontiguous(dev, 2 * PAST_BYTES, past_mem, DMA_BIDIRECTIONAL);
	past_mem = NULL;
}

/* Two more ports for the plan: read buffer 0, write buffer 1. */
static int plan_history(struct img_ipi_frameparam *p)
{
	const struct img_pix_format format = {
		.width = raw_w, .height = raw_h, .colorformat = 0x6c0868, /* YV12 */
		.plane_fmt = {{PAST_Y, raw_w}, {PAST_Y / 4, raw_w / 2}, {PAST_Y / 4, raw_w / 2}},
	};

	if (!history())
		return 0;
	if (!past_mem)
		return -EINVAL;
	p->inputs[1].buffer = (struct img_image_buffer){ .format = format, .usage = 1 };
	p->outputs[1].buffer = (struct img_image_buffer){ .format = format, .usage = 2 };
	p->outputs[1].crop.width = raw_w;
	p->outputs[1].crop.height = raw_h;
	for (unsigned int i = 0; i < PLANES; i++) {
		p->inputs[1].buffer.iova[i] = past_plane(0, i);
		p->outputs[1].buffer.iova[i] = past_plane(1, i);
	}
	p->num_inputs = p->num_outputs = 2;
	return 0;
}

static int find_history(const u32 *mem)
{
	if (!history())
		return 0;
	for (unsigned int b = 0; b < 2; b++)
		for (unsigned int i = 0; i < PLANES; i++) {
			unsigned int found = 0;

			for (unsigned int w = 0; w < CONFIG_OFFSET / 4; w++)
				if (mem[w] == past_plane(b, i)) {
					past_at[b][i] = w;
					found++;
				}
			if (found != 1) {
				pr_err("dip_history buffer=%u plane=%u places=%u\n", b, i, found);
				return -EPROTO;
			}
		}
	return 0;
}

/* What the driver sets in the blocks an app tunes: the whole picture, no motion. */
static void tune_history(u32 *t)
{
	if (blocks_on & BIT(GRAIN)) {
		t[0x52a8/4] = raw_w;
		t[0x52ac/4] = ALIGN(raw_h, 16) << 16 | ALIGN(raw_w, 16);
		t[0x52b0/4] = (raw_w - 1) << 16;
		t[0x52b4/4] = (raw_h - 1) << 16;
	}
	if (!history())
		return;
	t[0x5380/4] |= BIT(0);
	t[0x538c/4] = 0xf10;	/* on, with its lens block */
	t[0x5390/4] = 0;
	t[0x5394/4] = raw_h << 16 | raw_w;
	t[0x5398/4] |= BIT(31);
	/* Read by the firmware: the frame before, its place and size. */
	t[0x555c/4] = raw_h << 16 | raw_w;
	t[0x5560/4] = 0;
}

/* Before each frame: the buffers' turn, the filter's four counters and the grain's seed. */
static void next_history(u32 *mem)
{
	u32 *t = mem + TUNING / 4;

	if (blocks_on & BIT(GRAIN))
		t[0x529c/4] = (block_value[GRAIN][(0x529c - 0x5280)/4] & 0xffff0000) |
			      (ktime_get_ns() & 0xffff);
	if (history()) {
		static const u8 turns[] = {4, 8, 12, 14};
		u32 count = 0;

		for (unsigned int i = 0; i < ARRAY_SIZE(turns); i++)
			count |= (past + 1) % turns[i] << (26 - 6 * i);
		t[0x53ec/4] = count;
		/* Nothing behind the first frame: no weight for what is there. */
		t[0x539c/4] = block_value[PAST][(0x539c - 0x5380)/4] & ~(past ? 0 : 0xfc0);
		for (unsigned int i = 0; i < PLANES; i++) {
			mem[past_at[0][i]] = past_plane(past & 1, i);
			mem[past_at[1][i]] = past_plane(~past & 1, i);
		}
	}
	dma_wmb();
}
