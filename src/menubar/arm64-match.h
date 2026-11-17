/* Requires stddef.h and stdint.h. Minimal ARM64 decoding and unique scan. */

/* Common ARM64 instruction-word masks for pattern tables. */
#define MKD_A64_EXACT 0xffffffffu
#define MKD_A64_BRANCH 0xfc000000u
#define MKD_A64_CBZ 0xff00001fu
#define MKD_A64_ADRP 0x9f00001fu
#define MKD_A64_LDR64 0xffc003ffu
#define MKD_A64_ADD 0xff8003ffu
#define MKD_A64_TBZ 0xfff8001fu

static inline int64_t
mkd_arm64_sext(uint64_t val, unsigned bits)
{
	uint64_t sign = 1ULL << (bits - 1);

	return (int64_t)((val ^ sign) - sign);
}

static inline const uint32_t *
mkd_arm64_branch_target(const uint32_t *pc)
{
	uint32_t w = *pc;
	int64_t disp;

	if ((w & 0x7c000000u) != 0x14000000u)
		return NULL;
	disp = mkd_arm64_sext(w & 0x03ffffffu, 26);
	return pc + disp;
}

static inline const uint32_t *
mkd_arm64_bl(const uint32_t *pc)
{
	uint32_t w = *pc;

	if ((w & 0xfc000000u) != 0x94000000u)
		return NULL;
	return pc + mkd_arm64_sext(w & 0x03ffffffu, 26);
}

static inline uintptr_t
mkd_arm64_adrp(const uint32_t *pc, unsigned *rd)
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
		(int64_t)((uint64_t)mkd_arm64_sext((immhi << 2) | immlo, 21)
	                  << 12);
	return (uintptr_t)(((uintptr_t)pc & ~(uintptr_t)0xfffu) +
	                   (uintptr_t)page_off);
}

static inline uintptr_t
mkd_arm64_adrp_add(const uint32_t *pc)
{
	unsigned rd = 0;
	uintptr_t page = mkd_arm64_adrp(pc, &rd);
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
mkd_arm64_adrp_ldr64(const uint32_t *pc)
{
	unsigned rd = 0;
	uintptr_t page = mkd_arm64_adrp(pc, &rd);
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

static inline uintptr_t
mkd_arm64_adrp_str64(const uint32_t *pc, unsigned *rt)
{
	unsigned rd = 0;
	uintptr_t page = mkd_arm64_adrp(pc, &rd);
	uint32_t w, imm12;

	if (!page)
		return 0;
	w = pc[1];
	if ((w & 0xffc00000u) != 0xf9000000u)
		return 0;
	if (((w >> 5) & 0x1fu) != rd)
		return 0;
	if (rt)
		*rt = w & 0x1fu;
	imm12 = (w >> 10) & 0xfffu;
	return page + (uintptr_t)imm12 * 8u;
}

/* Return 1 when all n words are PC-independent ARM64 prologue instructions
 * safe to relocate verbatim into a continuation trampoline.
 */
static inline int
mkd_arm64_prologue_ok(const uint32_t *w, size_t n)
{
	size_t i;

	if (!w || !n)
		return 0;
	for (i = 0; i < n; i++) {
		uint32_t x = w[i];

		if (x == 0xd503237fu || x == 0xd503233fu || x == 0xd503201fu ||
		    (x & 0xffffff3fu) == 0xd503241fu ||
		    (x & 0xff8003ffu) == 0xd10003ffu ||
		    (x & 0xff8003ffu) == 0x910003ffu ||
		    (x & 0xff8003ffu) == 0x910003fdu ||
		    (x & 0xff4003e0u) == 0xa90003e0u ||
		    (x & 0xff4003e0u) == 0x6d0003e0u ||
		    (x & 0xff4003e0u) == 0xad0003e0u ||
		    (x & 0xffc003e0u) == 0xf90003e0u ||
		    (x & 0xffe00fe0u) == 0xf8000fe0u ||
		    (x & 0xffc003e0u) == 0xfd0003e0u ||
		    (x & 0xffc003e0u) == 0xb90003e0u ||
		    (x & 0xffe0ffe0u) == 0xaa0003e0u ||
		    (x & 0xffe0ffe0u) == 0x2a0003e0u ||
		    (x & 0x7f800000u) == 0x52800000u ||
		    (x & 0x7f800000u) == 0x12800000u)
			continue;
		return 0;
	}
	return 1;
}

static inline const uint32_t *
mkd_arm64_find_unique(const uint32_t *start, size_t count,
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

struct mkd_arm64_pat {
	const uint32_t *words;
	const uint32_t *masks;
	size_t len;
};

/* Match up to N masked ARM64 instruction patterns in a single linear scan.
 * Each out[k] receives the unique match pointer, or NULL if 0 or >1 matches.
 */
static inline void
mkd_arm64_find_batch(const uint32_t *start, size_t count,
                     const struct mkd_arm64_pat *pats, size_t npats,
                     const uint32_t **out)
{
	size_t base;

	if (!out)
		return;
	for (base = 0; base < npats; base++)
		out[base] = NULL;
	if (!start || !count || !pats || !npats)
		return;
	for (base = 0; base < npats; base += 64) {
		uint64_t buck[256] = { 0 };
		uint32_t key[64] = { 0 };
		size_t anchor[64] = { 0 };
		uint8_t seen[64] = { 0 };
		size_t chunk = npats - base < 64 ? npats - base : 64;
		size_t i, k, j;

		for (k = 0; k < chunk; k++) {
			const struct mkd_arm64_pat *p = &pats[base + k];
			size_t best = p->len;

			for (j = 0; j < p->len; j++) {
				if (p->masks && p->masks[j] != MKD_A64_EXACT)
					continue;
				if (best == p->len)
					best = j;
				if (p->words[j] != 0xd503237fu &&
				    p->words[j] != 0xd503233fu &&
				    p->words[j] != 0x910003fdu &&
				    p->words[j] != 0xd65f03c0u &&
				    p->words[j] != 0xd503201fu) {
					best = j;
					break;
				}
			}
			if (best < p->len) {
				anchor[k] = best;
				key[k] = p->words[best];
				buck[(key[k] ^ (key[k] >> 16)) & 255u] |= 1ULL
				                                          << k;
			} else {
				out[base + k] = mkd_arm64_find_unique(
					start, count, p->words, p->masks,
					p->len);
				seen[k] = 2;
			}
		}
		for (i = 0; i < count; i++) {
			uint32_t w = start[i];
			uint64_t bm = buck[(w ^ (w >> 16)) & 255u];
			while (bm) {
				const struct mkd_arm64_pat *p;
				size_t st;

				k = (size_t)__builtin_ctzll(bm);
				bm &= bm - 1ULL;
				p = &pats[base + k];
				if (w != key[k] || seen[k] > 1 ||
				    i < anchor[k])
					continue;
				st = i - anchor[k];
				if (st + p->len > count)
					continue;
				for (j = 0; j < p->len; j++) {
					uint32_t m = p->masks ? p->masks[j] :
					                        MKD_A64_EXACT;
					if ((start[st + j] & m) !=
					    (p->words[j] & m))
						break;
				}
				if (j == p->len) {
					out[base + k] =
						seen[k] ? NULL : start + st;
					seen[k]++;
				}
			}
		}
	}
}
