// SPDX-License-Identifier: GPL-2.0
// Synthetic RAW10, in CAMSV little-endian packing. Alternate the first
// grey row to distinguish a completed frame from stale output.
static void pattern(void *mem, unsigned frame)
{
	for (unsigned i = 0; i < (frame ? 1 : 8); ++i) {
		u8 *row = mem + RAW + 2400 * 134 * i;
		for (unsigned dy = 0; dy < 2; ++dy)
			for (unsigned x = 0; x < 1920; x += 4) {
				u32 step = x / 120;
				u32 level = i ? step * 16 : (frame & 1 ? 15-step : step) * 64;
				u64 value = 0;
				for (unsigned j = 0; j < 4; ++j) {
					unsigned c = dy + (j & 1);
					u32 v = i < 2 ? level : (c == ((i-2)%3) ? level : 64);
					value |= (u64)v << (10*j);
				}
				memcpy(row + dy * 2400 + x/4*5, &value, 5);
			}
		for (unsigned y = 2; y < (i == 7 ? 142 : 134); y += 2)
			memcpy(row + 2400*y, row, 4800);
	}
	dma_wmb();
}

static int check_pattern(void *mem, unsigned frame)
{
	u8 *y = mem + Y, *uv = mem + UV;
	int worst = 0;

	dma_rmb();
	for (int x = 4; x < out_w-4; ++x) {
		unsigned step = frame & 1 ? 15 - x/(out_w/16) : x/(out_w/16);
		/* Same 12-bit optical black and interpolation in 9-bit fixed point. */
		int linear = (max(0, (int)step * 256 - 256)*546 + 256) >> 9;
		int expect = curve8(linear);
		int actual = y[44*out_w+x];

		if (x%(out_w/16) < 4 || x%(out_w/16) >= out_w/16-4)
			continue;
		worst = max(worst, abs(actual-expect));
		worst = max(worst, abs((int)uv[22*out_w+x]-128));
	}
	pr_info_once("dip_curve %u %u %u %u %u %u\n", y[44*out_w+40],y[44*out_w+120],y[44*out_w+200],y[44*out_w+280],y[44*out_w+360],y[44*out_w+1240]);
	if (worst > 3 || uv[(native ? 168 : 112)*out_w+out_w-40] < 140 || uv[(native ? 303 : 202)*out_w+out_w-39] < 140) {
		pr_err("dip_pixels check failed frame=%u error=%d blue=%u red=%u\n",
		       frame, worst, uv[(native ? 168 : 112)*out_w+out_w-40], uv[(native ? 303 : 202)*out_w+out_w-39]);
		return -EIO;
	}
	return 0;
}

static int compare_us(const void *a, const void *b)
{
	return *(const int *)a - *(const int *)b;
}

static void lens_pattern(void *mem, unsigned frame)
{
	u16 *bank = mem + LENS;

	if (frame == 1) {
		u64 grey = 128ULL * (1 + (1ULL<<10) + (1ULL<<20) + (1ULL<<30));
		for (unsigned x = 0; x < 2400; x += 5)
			memcpy(mem+RAW+x, &grey, 5);
		for (unsigned y = 1; y < 1080; y++)
			memcpy(mem+RAW+y*2400, mem+RAW, 2400);
	}
	for (int i = 0; i < 256; i++)
		for (int c = 0; c < 4; c++)
			bank[(4*i+c)*12+11] = ((i ^ (i>>4) ^ frame) & 1) ? 6144 : 4096;
	dma_wmb();
}

static int check_lens(void *mem, unsigned frame)
{
	/* Grey 128 through a gain of 1.5 and of 1. */
	const int bright = curve8(410), plain = curve8(273);
	u8 *y = mem + Y;
	dma_rmb();
	for (int row = 2; row < 14; row++) {
		int v = clamp((row*49 + 24 - 122)*out_h/540, 10, out_h-10);
		int pitch = native ? 132 : 88, origin = native ? 96 : 64;
		for (int x = 4; x < out_w-4; x++) {
			int expected = ((row ^ ((x+origin)/pitch) ^ frame) & 1) ? bright : plain;
			int actual = y[v*out_w+x];
			if ((x+origin)%pitch < 4 || (x+origin)%pitch >= pitch-4)
				continue;
			if (abs(actual-expected) > 3) {
				pr_err("dip_lens frame=%u x=%d y=%d got=%d expected=%d\n",
				       frame,x,v,actual,expected);
				return -EIO;
			}
		}
	}
	return 0;
}
