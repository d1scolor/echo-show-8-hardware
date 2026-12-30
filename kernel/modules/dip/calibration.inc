// SPDX-License-Identifier: GPL-2.0
/* The unit's lens shading: two tables, read from the directory calibration_dir names, for the
 * video path (stream=1) and the reference comparison self-test (calibrated=1). No default: the
 * driver ships none; whoever loads it says where they are (tools/make-isp-files.py writes neutral ones). No addresses or coefficients are logged. */
#include <linux/slab.h>
#define BANK_BYTES (16*16*96)
#define AXIS_BYTES ((1056+784)*8)
static bool calibrated;
module_param(calibrated, bool, 0400);
static char *calibration_dir;
module_param(calibration_dir, charp, 0400);
static u8 *assets;

static int load_assets(void)
{
	char base[256], ratios[256];
	int ret;

	if (!calibration_dir || !*calibration_dir)
		return -ENOENT;
	if (snprintf(base, sizeof(base), "%s/lens-shading.bin", calibration_dir) >= sizeof(base) ||
	    snprintf(ratios, sizeof(ratios), "%s/lens-shading-ratios.bin", calibration_dir) >= sizeof(ratios))
		return -ENAMETOOLONG;
	assets = kvmalloc(7*BANK_BYTES + AXIS_BYTES, GFP_KERNEL);
	if (!assets)
		return -ENOMEM;
	ret = read_asset(base, "ATHLSC01", assets+6*BANK_BYTES, BANK_BYTES+AXIS_BYTES);
	if (!ret)
		ret = read_asset(ratios, "ATHLSR01", assets, 6*BANK_BYTES);
	return ret;
}

static unsigned product12(unsigned a, unsigned b)
{
	return (a*b+2048)>>12;
}

/* The shading polynomial for one colour, then what grey 128 becomes: black level, gain, curve. */
static int channel(const u16 *p, const u16 *x, const u16 *y)
{
	int basis[] = {
		product12(x[2],y[0]), product12(x[0],y[2]), x[2],
		product12(x[1],y[0]), product12(x[0],y[1]), y[2], x[1],
		product12(x[0],y[0]), y[1], x[0], y[0]
	};
	s64 sum = max(4096, (int)p[11]) << 11;
	int gain;

	for (int i = 0; i < 11; i++)
		sum += (s64)(p[i]&32768 ? 32768-p[i] : p[i])*basis[i];
	gain = sum < 0x801000 ? 8192 : ((sum+4096)>>10)&0xfff8;
	return curve8((273*gain+4096)>>13);
}

static int check_asset(void *mem, unsigned ratio)
{
	const u16 *axes = (const u16 *)(assets+7*BANK_BYTES);
	const u16 *bank = (const u16 *)(assets+ratio*BANK_BYTES);
	u8 *out = mem+Y;
	u8 *uv = mem+UV;
	int chroma = 0, worst = 0, count = 0, total = 0;

	dma_rmb();
	for (int v = 4; v < 716; v+=8)
		for (int u = 4; u < 1276; u+=8) {
			const u16 *x = axes + 4*(48+u*3/4);
			const u16 *y = axes + 4*(1056+122+v*3/4);
			int c[4], expected, diff;

			if (x[3] >= 16 || y[3] >= 16)
				return -EINVAL;
			for (int i = 0; i < 4; i++)
				c[i] = channel(bank+48*(16*y[3]+x[3])+12*i,x,y);
			expected = (114*c[0]+294*c[1]+293*c[2]+299*c[3]+500)/1000;
			diff = abs(expected-out[v*1280+u]);
			int pos = v/2*1280+u;
			int cb = 128 + ((c[0]-expected)*564+256500)/1000-256;
			int cr = 128 + ((c[3]-expected)*713+256500)/1000-256;

			chroma = max(chroma, abs(cb-uv[pos]));
			chroma = max(chroma, abs(cr-uv[pos+1]));
			total += diff;
			worst = max(worst,diff);
			count++;
		}
	static unsigned logged;
	if (logged++ < 7 || worst > 3 || chroma > 3)
		pr_info("dip_asset ratio=%u samples=%d mean_milli=%d worst=%d uv=%d\n",
		26+ratio,count,1000*total/count,worst,chroma);
	return worst > 3 || chroma > 3 ? -EIO : 0;
}
