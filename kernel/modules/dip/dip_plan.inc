// SPDX-License-Identifier: GPL-2.0
/* ChromeOS isp_50/dip/mtk_dip-hw.h. SCP accesses the physical
 * scratch allocation. Image and hardware command addresses are IOVAs. */
#define TUNING (20 * 1024)
#define CONFIG_OFFSET (52 * 1024)
#define FRAME (96 * 1024)
#define RAW (100 * 1024)
#define Y PAGE_ALIGN(RAW + 2400 * 1080)
#define UV (Y + out_w * out_h)
#define LENS PAGE_ALIGN(Y + 1920 * 1620)
static struct sg_table *video_out;
#define VIDEO_BYTES (out_w*out_h*3/2)
static bool native, xga;
#define raw_w (xga ? 1024 : 1920)
#define raw_h (xga ? 768 : 1080)
#define raw_stride (raw_w * 5 / 4)
module_param(native, bool, 0400);
#define out_w (xga ? 1024 : native ? 1920 : 1280)
#define out_h (xga ? 768 : native ? 1080 : 720)
#define TOTAL (LENS + 8 * PAGE_SIZE)
/* Layout bits at 0x58 of the filters' lens blocks (blocks.inc). */
#define LENS_LAYOUT (blocks_on ? GENMASK(26, 22) : 0)
/* The firmware puts the tiles from 0. Their copies, with the lens-shading words, follow. */
#define TILES 4096
#define TILE_BYTES 512

static bool lens;
module_param(lens, bool, 0400);
static void tune(void *mem);
#include "history.inc"
#include "map.inc"

static int plan_raw(struct mtk_scp *scp, struct reply *r, void *mem, dma_addr_t pa, dma_addr_t io)
{
	struct img_ipi_frameparam *p = mem + FRAME;
	struct img_config_8183 *cfg = mem + CONFIG_OFFSET;
	struct img_image_buffer *in = &p->inputs[0].buffer;
	struct img_image_buffer *out = &p->outputs[0].buffer;
	struct img_ipi_frameparam original;
	/* Native XGA uses two RAW tiles. Its 4x4 sampling halves the
	 * calibration grid pitch. Center the rounded 24.5-cell vertical
	 * pitch over 384 Bayer rows in the 16 x 25 cell grid. */
	/* The blocks widen the overlap between tiles: another may be needed. */
	const unsigned fewest = xga ? 2 : 3, most = blocks_on ? fewest + 2 : fewest;
	unsigned tiles;
	const u32 pitch_x = xga ? 33 : 66, pitch_y = xga ? 25 : 49;
	const u32 first_row = xga ? 0 : 2, row_count = xga ? 16 : 12;
	const u32 phase_y = xga ? 8 : 24;
	int ret;

	static_assert(sizeof(*cfg) <= FRAME - CONFIG_OFFSET);
	static_assert(sizeof(*p) == 696);
	if (upper_32_bits(pa + TOTAL - 1) || upper_32_bits(io + TOTAL - 1))
		return -ERANGE;
	p->index = 1;
	p->frame_no = 1;
	p->type = 5; /* STREAM_ISP_IC */
	p->num_inputs = p->num_outputs = 1;
	p->subfrm_data.pa = pa;
	p->subfrm_data.iova = io;
	p->tuning_data.pa = pa + TUNING;
	p->tuning_data.iova = io + TUNING;
	p->config_data.pa = pa + CONFIG_OFFSET;
	p->self_data.pa = pa + FRAME;
	in->format = (struct img_pix_format){
		.width = raw_w, .height = raw_h, .colorformat = 0x2c0a94, /* BGGR10 */
		.plane_fmt = {{raw_stride * raw_h, raw_stride}},
	};
	in->iova[0] = io + RAW;
	out->format = (struct img_pix_format){
		.width = out_w, .height = out_h, .colorformat = 0x4c084c, /* NV12 */
		.plane_fmt = {{out_w * out_h, out_w}, {out_w * out_h/2, out_w}},
	};
	dma_addr_t dest = video_out ? sg_dma_address(video_out->sgl) : io + Y;
	if (upper_32_bits(dest + VIDEO_BYTES - 1))
		return -ERANGE;
	out->iova[0] = dest;
	out->iova[1] = dest + out_w*out_h;
	p->outputs[0].crop.width = raw_w;
	p->outputs[0].crop.height = raw_h;
	original = *p;
	dma_wmb();
	ret = exchange(scp, r, IMG_IPI_FRAME, pa + FRAME);
	if (ret)
		return ret;
	dma_rmb();
	if (p->state)
		return -EPROTO;
	*p = original;
	tune(mem);
	ret = plan_history(p) ?: plan_map(mem);
	if (ret)
		return ret;
	if (lens) {
		u32 *t = mem + TUNING;
		u16 *bank = mem + LENS;

		for (int i = 0; i < 16*16*4; i++)
			bank[12*i+11] = 4096;
		t[0x560/4] = io + LENS;
		t[0x568/4] = 0;
		t[0x570/4] = t[0x578/4] = 16*96;
		t[0x574/4] = 16;
		t[0x1340/4] = 0x30400000;
		t[0x1344/4] = 15 << 13 | pitch_x;
		t[0x1348/4] = 15 << 13 | pitch_y;
		t[0x134c/4] = pitch_x << 16 | pitch_y;
		t[0x1350/4] = t[0x1360/4] = 0x20202020;
		t[0xc/4] |= BIT(15);
		t[0x10/4] |= BIT(2);
	}
	p->tuning_data.present = 1;
	p->frame_no = 2;
	memset(mem, 0, TUNING);
	memset(cfg, 0, sizeof(*cfg));
	dma_wmb();
	ret = exchange(scp, r, IMG_IPI_FRAME, pa + FRAME);
	if (ret)
		return ret;
	dma_rmb();
	tiles = cfg->num_subfrms;
	if (cfg->num_components != 5 || tiles < fewest || tiles > most) {
		pr_err("dip_blocks on=%lx: state=%d components=%u tiles=%u\n", blocks_on,
		       (int)p->state, cfg->num_components, tiles);
		return -EPROTO;
	}
	if (lens) {
		u32 *t = mem + TUNING;
		if (p->state || (t[0x58/4] & ~LENS_LAYOUT) != (0x8380002 | (history() ? 0xe1c0 : 0) | (contrast() ? 0x80000420 : 0)) ||
		    t[4] != (0x20000001 | PAST_PORTS | MAP_PORTS) || t[3] != (0x88d5 | block_bits(0xc)) || t[0x560/4] != io+LENS ||
		    t[0x578/4] != 1536 || t[0x574/4] != 16)
			return -EPROTO;
		u32 off = cfg->components[0].isp.cq_iova - io;
		if (off < TUNING || off > CONFIG_OFFSET-0x308 || (off & 3))
			return -EPROTO;
		u32 *q = mem+off+0xb8;
		if (q[0] != 0x04004184 || q[-4] != 0x40062500 ||
		    q[-3] != io+TUNING+0x500)
			return -EPROTO;
		q[0] = 0x40062560;
		q[1] = io+TUNING+0x560;
		t[0x570/4] = 1535;
		t[0x574/4] = 15;
		t[0x578/4] = 0x10600;
		t[4] |= BIT(2);
		/* Separate TDR layout mask for the extra IMGCI pair. */
		t[0x58/4] |= BIT(3);
		for (int i = 0, next = 0; i < tiles; i++) {
			u32 *w = mem + TILES + i*TILE_BYTES;
			/* A tile is a count and that many words. The blocks add theirs at the end. */
			const u32 *planned = mem + next;
			u32 count = planned[0] >> 16, x, width, first, last;
			/* The past's six ports and the map's put their words after the RAW input's. */
			const u32 more = (history() ? 15 : 0) + (contrast() ? 4 : 0);

			if (cfg->components[0].isp.tpipe_iova[i] != io + next ||
			    count < 19 + more || (count + 3)*4 > TILE_BYTES || (!blocks_on && count != 19) ||
			    next + (count + 1)*4 > TILES || memchr_inv(w, 0, TILE_BYTES))
				return -EPROTO;
			next += (count + 1)*4;
			memcpy(w, planned, (count + 1)*4);
			/* RAW origin and width in Bayer cells, overlap included: the packed row's byte
			 * offset, the bit in that word, and the width in pixels. */
			x = (w[5]*8 + (w[7+more] & 31))/10;
			width = w[9+more] & 0xffff;
			if ((w[1] & ~(blocks_on ? BIT(20) : 0)) != (0xc32a0001 | PAST_PORTS | (MAP_PORTS & BIT(7))) ||
			    w[9+more] >> 16 != raw_h || x & 1 || width & 1 || !width ||
			    x + width > raw_w)
				return -EPROTO;
			x = x/2 + (xga ? 16 : 48);
			first = x/pitch_x;
			last = (x + width/2 - 1)/pitch_x;
			if (last >= 16)
				return -EPROTO;
			memmove(w+9, w+7, (count - 6)*sizeof(*w));
			w[0] += 2 << 16;
			w[1] |= BIT(2);
			w[7] = (first_row*16 + first)*96;
			w[8] = ((row_count-1) << 16) | ((last-first+1)*96 - 1);
			w[12+more] = (phase_y << 16) | (x%pitch_x);
			w[13+more] = ((row_count-1) << 16) | (last-first);
			w[14+more] = (pitch_y << 16) | pitch_x;
			cfg->components[0].isp.tpipe_iova[i] = io+TILES+i*TILE_BYTES;
		}
		dma_wmb();
	}
	pr_info("dip_curve postplan ctrl=%x first=%x,%x,%x\n", *(u32 *)(mem+TUNING+12),
		*(u32 *)mem,*(u32 *)(mem+4),*(u32 *)(mem+8));
	pr_info("dip_probe state=%d components=%u tiles=%u\n",
		(int)p->state, cfg->num_components, cfg->num_subfrms);
	if (p->state || !cfg->num_components || cfg->num_components > IMG_MAX_COMPONENTS ||
	    !cfg->num_subfrms || cfg->num_subfrms > IMG_MAX_SUBFRAMES_8183)
		return -EPROTO;
	for (unsigned i = 0; i < cfg->num_components; i++)
		pr_info("dip_probe stage=%u type=%u tiles=%u\n", i,
			cfg->components[i].type, cfg->components[i].num_subfrms);
	{
		const struct isp_data_8183 *isp = &cfg->components[0].isp;
		const struct mdp_wdma_data_8183 *wr = &cfg->components[4].wdma;
		static const u32 ids[] = {4, 9, 15, 19, 21};

		unsigned smx = 0, outside = 0, raw_refs = 0, words = 0;
		for (unsigned i = 0; i < ARRAY_SIZE(isp->smxi_iova); ++i) {
			if (!isp->smxi_iova[i])
				continue;
			smx++;
			outside += isp->smxi_iova[i] - io >= TOTAL;
		}
		for (unsigned i = 0; i < CONFIG_OFFSET; i += 4) {
			u32 word = *(u32 *)(mem + i);
			raw_refs += word == io + RAW;
			words += !!word;
		}
		if (isp->cq_iova - io >= CONFIG_OFFSET)
			return -EPROTO;
		pr_info("dip_probe smx=%u outside=%u direct=%llx cq_in_tuning=%d raw_refs=%u words=%u\n",
			smx, outside, isp->dl_flags, isp->cq_iova - io >= TUNING &&
			isp->cq_iova - io < CONFIG_OFFSET, raw_refs, words);
		pr_info("dip_probe cq=%u in_work=%d tiles_in_work=%d,%d,%d output=%d,%d\n",
			isp->cq_idx, isp->cq_iova - io < CONFIG_OFFSET,
			isp->tpipe_iova[0] - io < CONFIG_OFFSET,
			isp->tpipe_iova[1] - io < CONFIG_OFFSET,
			isp->tpipe_iova[2] - io < CONFIG_OFFSET,
			wr->iova[0] == dest, wr->iova[1] == dest + out_w*out_h);
		for (unsigned t = 0, x = 0; t < tiles; t++) {
			struct img_mmsys_ctrl *ctrl = &cfg->ctrls[t];
			static const u32 regs[] = {0xf80,0xf90,0xfc4,0xfe4,0xfd4,0xfac};
			static const u32 vals[] = {2,4,0,0,0,0};
			u32 wide = wr->subfrms[t].clip & 0xffff;

			if (ctrl->num_sets != ARRAY_SIZE(regs) ||
			    wr->w_in_byte != out_w || wr->uv_stride != out_w ||
			    wr->subfrms[t].clip >> 16 != out_h || !wide || x + wide > out_w ||
			    wr->subfrms[t].offset[0] != x || wr->subfrms[t].offset[1] != x)
				return -EPROTO;
			/* The tiles meet and cover the picture. */
			x += wide;
			if (t == tiles - 1 && x != out_w)
				return -EPROTO;
			for (unsigned i = 0; i < ctrl->num_sets; i++) {
				struct img_mux *m = &ctrl->sets[i];
				if (m->reg != regs[i] || m->value != vals[i] || m->subsys_id)
					return -EPROTO;
				m->subsys_id = 1;
			}
		}
		if (smx || outside || !raw_refs || isp->dl_flags != BIT_ULL(9) ||
		    isp->cq_idx || isp->cq_iova - io < TUNING)
			return -EPROTO;
		if (cfg->num_components != ARRAY_SIZE(ids) || cfg->num_subfrms != tiles)
			return -EPROTO;
		for (unsigned i = 0; i < ARRAY_SIZE(ids); i++)
			if (cfg->components[i].type != ids[i] ||
			    cfg->components[i].num_subfrms != tiles ||
			    cfg->components[i].input || cfg->components[i].num_outputs > 1 ||
			    cfg->components[i].outputs[0])
				return -EPROTO;
		if (wr->iova[0] != dest || wr->iova[1] != dest + out_w*out_h ||
		    isp->cq_iova - io >= CONFIG_OFFSET)
			return -EPROTO;
		for (unsigned i = 0; i < tiles; i++)
			if (isp->tpipe_iova[i] - io >= CONFIG_OFFSET)
				return -EPROTO;
	}
	return find_history(mem) ?: find_map(mem, io);
}
