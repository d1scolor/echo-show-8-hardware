// SPDX-License-Identifier: GPL-2.0
/* Picture blocks the stream's owner may tune: (register offset, value) pairs, only inside the
 * ranges below. The enable bits stay the driver's. Which blocks run is fixed before the stream
 * is planned, since each filter widens the overlap between tiles. Their values may change
 * between frames: queue zero fetches them again at each frame's start. */
struct tuning_word {
	__u32 offset, value;
};
struct tuning_request {
	__u64 words;
	__u32 count, pad;
};
static const struct block {
	u16 first, last;	/* register offsets */
	u16 enable;		/* byte offset of the enable word */
	u8 bit;
	u8 lens;		/* the block it cannot run without, 0 none */
} blocks[] = {
	{ 0x1240, 0x12b8, 0xc, 13 },	/* hot pixels and noise in the Bayer picture */
	{ 0x1540, 0x1598, 0xc, 4 },	/* demosaicing: always on, the driver's own values otherwise */
	{ 0x3700, 0x37e4, 0x4, 5, 5 },	/* luma and chroma noise */
	{ 0x4800, 0x4874, 0x4, 6, 6 },	/* chroma noise, wider */
	{ 0x46c4, 0x4750, 0x4, 8 },	/* edges */
	/* Each pixel's distance from the lens's centre, for the last three above in turn. The two
	 * noise filters wait for theirs, and without it the frame never ends (take_blocks). */
	{ 0x3800, 0x382c, 0x4, 11 },
	{ 0x4900, 0x492c, 0x4, 12 },
	{ 0x4780, 0x47ac, 0x4, 13 },
	{ 0x15c0, 0x15ec, 0xc, 3 },	/* the same for demosaicing */
	{ 0x5280, 0x52a0, 0x8, 4, 10 },	/* grain; its last two words seed the noise */
	{ 0x52c0, 0x52ec, 0x8, 5 },	/* and its distance from the lens's centre */
	{ 0x5380, 0x53e8, 0x4, 10, 12 }, /* noise against the frame before (history.inc) */
	{ 0x5440, 0x546c, 0x4, 14 },
	{ 0x2118, 0x2170, 0xc, 5 },	/* local contrast's four brightness steps and curve (map.inc) */
};
#define WIDE 3		/* the wide chroma filter, above */
#define WIDE_MODE 0x1033	/* the bits of its first word the firmware plans with */
#define GRAIN 9
#define PAST 11
#define CONTRAST 13
#define BLOCK_WORDS 58	/* the longest range */
static u32 block_value[ARRAY_SIZE(blocks)][BLOCK_WORDS];
static u64 block_set[ARRAY_SIZE(blocks)];
static unsigned long blocks_on;

/* The enable bits of the blocks in use that sit in one enable word. */
static u32 block_bits(unsigned int word)
{
	u32 bits = 0;

	for (unsigned int i = 0; i < ARRAY_SIZE(blocks); i++)
		if ((blocks_on & BIT(i)) && blocks[i].enable == word)
			bits |= BIT(blocks[i].bit);
	return bits;
}

static void write_blocks(u32 *t)
{
	for (unsigned int i = 0; i < ARRAY_SIZE(blocks); i++) {
		if (!(blocks_on & BIT(i)))
			continue;
		for (unsigned int w = 0; w < BLOCK_WORDS; w++)
			if (block_set[i] & BIT_ULL(w))
				t[blocks[i].first/4+w] = block_value[i][w];
	}
}

/* Under render_lock. Before the stream starts, any blocks; after, only those it runs. */
static int take_blocks(const struct tuning_request *req, bool running)
{
	static u32 value[ARRAY_SIZE(blocks)][BLOCK_WORDS];
	u64 set[ARRAY_SIZE(blocks)] = {};
	struct tuning_word *words;
	unsigned long on = 0;
	int ret = -EINVAL;

	if (req->pad || req->count > ARRAY_SIZE(blocks) * BLOCK_WORDS)
		return -EINVAL;
	words = memdup_array_user(u64_to_user_ptr(req->words), req->count, sizeof(*words));
	if (IS_ERR(words))
		return PTR_ERR(words);
	for (unsigned int n = 0; n < req->count; n++) {
		u32 off = words[n].offset;
		unsigned int i = 0, w;

		while (i < ARRAY_SIZE(blocks) && (off < blocks[i].first || off > blocks[i].last))
			i++;
		if (i == ARRAY_SIZE(blocks) || off & 3)
			goto free;
		/* Hot pixels from a table in memory: there is none, and the frame would wait for it. */
		if (off == 0x1240 && words[n].value & BIT(4))
			goto free;
		w = (off - blocks[i].first)/4;
		value[i][w] = words[n].value;
		set[i] |= BIT_ULL(w);
		on |= BIT(i);
	}
	if (running && on & ~blocks_on)
		goto free;
	/* The tiles are planned for the wide filter's mode: another needs a new plan. */
	if (running && (set[WIDE] & 1) && (value[WIDE][0] ^ block_value[WIDE][0]) & WIDE_MODE) {
		ret = -EBUSY;
		goto free;
	}
	for (unsigned int i = 0; !running && i < ARRAY_SIZE(blocks); i++)
		if ((on & BIT(i)) && blocks[i].lens && !(on & BIT(blocks[i].lens)))
			goto free;
	for (unsigned int i = 0; i < ARRAY_SIZE(blocks); i++) {
		if (!(on & BIT(i)))
			continue;
		memcpy(block_value[i], value[i], sizeof(value[i]));
		block_set[i] = set[i];
	}
	if (!running)
		blocks_on = on;
	ret = 0;
free:
	kfree(words);
	return ret;
}
