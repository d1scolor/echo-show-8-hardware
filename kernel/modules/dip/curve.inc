// SPDX-License-Identifier: GPL-2.0
/* The tone curve, and the files the driver reads. No curve is built in: tone_curve names the
 * owner's own file (tools/make-isp-files.py writes one). It holds the output, 0 to 1023, at 193
 * points of the 12-bit linear input: 64 points 8 apart, 32 points 16 apart, then 32 apart. */
#include <linux/fs.h>
#define KNOTS 193
static u32 knots[KNOTS];
static char *tone_curve;
module_param(tone_curve, charp, 0400);

static int read_asset(const char *path, const char *magic, u8 *dst, size_t len)
{
	struct file *file = filp_open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK, 0);
	loff_t pos = 0;
	char header[8];
	int ret = -EINVAL;

	if (IS_ERR(file))
		return PTR_ERR(file);
	if (S_ISREG(file_inode(file)->i_mode) && i_size_read(file_inode(file)) == len+8 &&
	    kernel_read(file, header, 8, &pos) == 8 && !memcmp(header, magic, 8) &&
	    kernel_read(file, dst, len, &pos) == len)
		ret = 0;
	filp_close(file, NULL);
	return ret;
}

static int load_curve(void)
{
	__le16 raw[KNOTS];
	int ret;

	if (!tone_curve || !*tone_curve) {
		pr_err("dip_lab: tone_curve= must name a tone curve file\n");
		return -ENOENT;
	}
	ret = read_asset(tone_curve, "ATHTONE1", (u8 *)raw, sizeof(raw));
	if (ret) {
		pr_err("dip_lab: cannot use the tone curve file: %d\n", ret);
		return ret;
	}
	for (int i = 0; i < KNOTS; i++) {
		knots[i] = le16_to_cpu(raw[i]);
		if (knots[i] > 1023 || (i && knots[i] < knots[i-1])) {
			pr_err("dip_lab: tone curve point %d is out of range or falls\n", i);
			return -EINVAL;
		}
	}
	return 0;
}

/* What the curve makes of a 12-bit linear value, in 8 bits. */
static int curve8(int linear)
{
	int base = linear < 512 ? 0 : linear < 1024 ? 512 : 1024;
	int span = linear < 512 ? 8 : linear < 1024 ? 16 : 32;
	int knot = (base == 0 ? 0 : base == 512 ? 64 : 96) + (linear-base)/span;
	int frac = (linear-base)%span;

	return ((knots[knot]*(span-frac)+knots[knot+1]*frac)*255+span*511)/(1023*span);
}
