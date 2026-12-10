/* Requires stddef.h and stdint.h. Minimal ARM64 decoding and unique scan. */

static inline int64_t
mak4_arm64_sext(uint64_t val, unsigned bits)
{
	uint64_t sign = 1ULL << (bits - 1);

	return (int64_t)((val ^ sign) - sign);
}

static inline const uint32_t *
mak4_arm64_branch_target(const uint32_t *pc)
{
	uint32_t w = *pc;
	int64_t disp;

	if ((w & 0x7c000000u) != 0x14000000u)
		return NULL;
	disp = mak4_arm64_sext(w & 0x03ffffffu, 26);
	return pc + disp;
}

static inline const uint32_t *
mak4_arm64_bl(const uint32_t *pc)
{
	uint32_t w = *pc;

	if ((w & 0xfc000000u) != 0x94000000u)
		return NULL;
	return pc + mak4_arm64_sext(w & 0x03ffffffu, 26);
}

static inline uintptr_t
mak4_arm64_adrp(const uint32_t *pc, unsigned *rd)
{
	uint32_t w = *pc;
	uint64_t immlo, immhi;
	int64_t page_off;

	if ((w & 0x9f000000u) != 0x90000000u)
		return 0;
	if (rd)
		*rd = w & 0x1fu;
	immlo = (w >> 29) & 0x3u;
	immhi = (w >> 5) & 0x7ffffu;
	page_off =
		(int64_t)((uint64_t)mak4_arm64_sext((immhi << 2) | immlo, 21)
	                  << 12);
	return (uintptr_t)(((uintptr_t)pc & ~(uintptr_t)0xfffu) +
	                   (uintptr_t)page_off);
}

static inline uintptr_t
mak4_arm64_adrp_add(const uint32_t *pc)
{
	unsigned rd = 0;
	uintptr_t page = mak4_arm64_adrp(pc, &rd);
	uint32_t w, imm12, shift;

	if (!page)
		return 0;
	w = pc[1];
	if ((w & 0xff800000u) != 0x91000000u)
		return 0;
	if (((w >> 5) & 0x1fu) != rd)
		return 0;
	imm12 = (w >> 10) & 0xfffu;
	shift = (w >> 22) & 0x1u;
	return page + ((uintptr_t)imm12 << (shift ? 12 : 0));
}

static inline uintptr_t
mak4_arm64_adrp_ldr64(const uint32_t *pc)
{
	unsigned rd = 0;
	uintptr_t page = mak4_arm64_adrp(pc, &rd);
	uint32_t w, imm12;

	if (!page)
		return 0;
	w = pc[1];
	if ((w & 0xffc00000u) != 0xf9400000u)
		return 0;
	if (((w >> 5) & 0x1fu) != rd)
		return 0;
	imm12 = (w >> 10) & 0xfffu;
	return page + (uintptr_t)imm12 * 8u;
}

static inline const uint32_t *
mak4_arm64_find_unique(const uint32_t *start, size_t count,
                       const uint32_t *words, const uint32_t *masks,
                       size_t len)
{
	const uint32_t *found = NULL;
	size_t i, j;

	if (!start || !len || count < len)
		return NULL;
	for (i = 0; i <= count - len; i++) {
		for (j = 0; j < len; j++) {
			uint32_t m = masks ? masks[j] : 0xffffffffu;

			if ((start[i + j] & m) != (words[j] & m))
				break;
		}
		if (j == len) {
			if (found)
				return NULL; /* Ambiguous */
			found = start + i;
		}
	}
	return found;
}
