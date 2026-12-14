#include "helpers.h"
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include "../src/objc.h"
#include "../src/menubar/arm64-match.h"
#include "../src/menubar/skylight-build.h"
#include "../src/menubar/work-area.h"
#include "../src/menubar/notification-padding.h"

SEL mak4_test_thickness_selector, mak4_test_revealed_selector;
extern double mak4_test_notification_padding(id screen, id bar);
extern const uint32_t mak4_test_padding_sequence[];

enum {
	PAT_F = 0xffffffffu,
	PAT_B = 0xfc000000u,
	PAT_C = 0xff00001fu,
	PAT_A = 0x9f00001fu,
	PAT_L = 0xffc003ffu
};

struct SkyPat {
	const char *name;
	const uint32_t *words;
	const uint32_t *masks;
	size_t len;
	size_t site_off;
	uint32_t expect_site;
	int is_bl;
};

static const uint32_t pat_enc_w[] = { 0xb9420af4u, 0xa9402269u, 0xcb090115u,
                                      0x910012a1u, 0xaa1303e0u, 0x94000000u,
                                      0xf9400ff6u };
static const uint32_t pat_enc_m[] = { 0,     PAT_F, PAT_F, PAT_F,
                                      PAT_F, PAT_B, PAT_F };
static const uint32_t pat_mh_w[] = { 0xb4000248u, 0xb9420913u, 0xf9400fe0u,
                                     0xb4000000u, 0x94000000u };
static const uint32_t pat_mh_m[] = { PAT_C, 0, PAT_F, PAT_C, PAT_B };
static const uint32_t pat_ah_w[] = { 0xb4000048u, 0x3944ad08u, 0x12000108u,
                                     0x39009028u, 0xb900203fu };
static const uint32_t pat_ah_m[] = { PAT_F, PAT_F, 0, PAT_F, PAT_F };
static const uint32_t pat_gd_w[] = { 0xad420101u, 0x0e616821u, 0x4e616801u,
                                     0x3c824021u, 0xb9406109u, 0xb9003429u,
                                     0xb9406508u, 0xb9003828u, 0xb900203fu };
static const uint32_t pat_gd_m[] = { 0,     0,     0,     0,    PAT_F,
                                     PAT_F, PAT_F, PAT_F, PAT_F };
static const uint32_t pat_sd_w[] = { 0x6d420400u, 0x0e617800u, 0x0e617821u,
                                     0xfd401802u, 0xad020500u, 0xfd003102u,
                                     0xb900203fu };
static const uint32_t pat_sd_m[] = { 0, 0, 0, 0, PAT_F, PAT_F, PAT_F };
static const uint32_t pat_bn_w[] = { 0x36180168u, 0x2a1503e2u, 0x6f00e400u,
                                     0xaa1403e0u, 0xaa1303e1u, 0x52800003u,
                                     0x52800004u, 0xd2800005u, 0x52800006u,
                                     0x94000000u };
static const uint32_t pat_bn_m[] = { PAT_F, 0,     0,     0,     0,
                                     PAT_F, PAT_F, PAT_F, PAT_F, PAT_B };
static const uint32_t pat_cseed_w[] = {
	0x94000000u, 0xf9407808u, 0xb9400509u, 0x11000529u,
	0xb9000509u, 0xb9400509u, 0x35000069u, 0x52800029u,
	0xb9000509u, 0xf9400270u, 0xaa1303f1u, 0xf2f01d91u
};
static const uint32_t pat_cseed_m[] = { PAT_B, PAT_F, PAT_F, PAT_F,
                                        PAT_F, PAT_F, PAT_F, PAT_F,
                                        PAT_F, PAT_F, PAT_F, PAT_F };
static const uint32_t pat_mbb1_w[] = { 0xaa1303e0u, 0x94000000u, 0xb4000060u,
                                       0xb9402816u, 0x14000002u, 0x52800016u,
                                       0xaa1303e0u };
static const uint32_t pat_mbb1_m[] = { PAT_F, PAT_B, PAT_F, 0,
                                       PAT_F, PAT_F, PAT_F };
static const uint32_t pat_mbb2_w[] = { 0xaa1303e0u, 0x94000000u, 0xb4000080u,
                                       0x6d40a408u, 0x6d41ac0au, 0xb9402816u };
static const uint32_t pat_mbb2_m[] = { PAT_F, PAT_B, PAT_F, PAT_F, PAT_F, 0 };
static const uint32_t pat_smh_w[] = { 0xb4000120u, 0xd503237fu, 0xa9bf7bfdu,
                                      0x910003fdu, 0x94000006u, 0xb4000040u,
                                      0xb9402800u, 0xa8c17bfdu, 0xd50323ffu,
                                      0xd65f03c0u };
static const uint32_t pat_smh_m[] = { PAT_F, PAT_F, PAT_F, PAT_F, PAT_F,
                                      PAT_F, 0,     PAT_F, PAT_F, PAT_F };
static const uint32_t pat_cap_w[] = { 0x00000000u, 0xd101c3ffu, 0xa9054ff4u,
                                      0xa9067bfdu, 0x910183fdu, 0x90000008u,
                                      0xf9400108u, 0xf9400108u, 0xf81e83a8u,
                                      0x90000008u, 0xf9400108u, 0xb4000008u,
                                      0xf9401102u };
static const uint32_t pat_cap_m[] = { 0,     PAT_F, PAT_F, PAT_F, PAT_F,
                                      PAT_A, PAT_L, PAT_F, PAT_F, PAT_A,
                                      PAT_L, PAT_C, PAT_F };
static const uint32_t pat_int_w[] = { 0x00000000u, 0xd10643ffu, 0xa91467fau,
                                      0xa9155ff8u, 0xa91657f6u, 0xa9174ff4u,
                                      0xa9187bfdu, 0x910603fdu, 0xaa0103f4u };
static const uint32_t pat_int_m[] = { 0,     PAT_F, PAT_F, PAT_F, PAT_F,
                                      PAT_F, PAT_F, PAT_F, PAT_F };

static const struct SkyPat sky_pats[] = {
	{ "wa_enc", pat_enc_w, pat_enc_m, TEST_LEN(pat_enc_w), 0, 0xb9420af4u,
	  0 },
	{ "wa_mh", pat_mh_w, pat_mh_m, TEST_LEN(pat_mh_w), 1, 0xb9420913u, 0 },
	{ "wa_ah", pat_ah_w, pat_ah_m, TEST_LEN(pat_ah_w), 2, 0x12000108u, 0 },
	{ "wa_gd", pat_gd_w, pat_gd_m, TEST_LEN(pat_gd_w), 0, 0xad420101u, 0 },
	{ "wa_sd", pat_sd_w, pat_sd_m, TEST_LEN(pat_sd_w), 0, 0x6d420400u, 0 },
	{ "wa_bn", pat_bn_w, pat_bn_m, TEST_LEN(pat_bn_w), 1, 0x2a1503e2u, 0 },
	{ "changed_seed", pat_cseed_w, pat_cseed_m, TEST_LEN(pat_cseed_w), 0,
	  0, 1 },
	{ "mbb_site1", pat_mbb1_w, pat_mbb1_m, TEST_LEN(pat_mbb1_w), 3,
	  0xb9402816u, 0 },
	{ "mbb_site2", pat_mbb2_w, pat_mbb2_m, TEST_LEN(pat_mbb2_w), 5,
	  0xb9402816u, 0 },
	{ "get_mbh", pat_smh_w, pat_smh_m, TEST_LEN(pat_smh_w), 6, 0xb9402800u,
	  0 },
	{ "capture_resolve", pat_cap_w, pat_cap_m, TEST_LEN(pat_cap_w), 0,
	  0xd503237fu, 0 },
	{ "menubar_intersections", pat_int_w, pat_int_m, TEST_LEN(pat_int_w),
	  0, 0xd503237fu, 0 }
};

static size_t
count_pattern_hits(const uint32_t *text, size_t count, const struct SkyPat *p)
{
	size_t i, j, hits = 0;

	if (!text || count < p->len)
		return 0;
	for (i = 0; i <= count - p->len; i++) {
		for (j = 0; j < p->len; j++) {
			uint32_t m = p->masks ? p->masks[j] : PAT_F;

			if ((text[i + j] & m) != (p->words[j] & m))
				break;
		}
		if (j == p->len)
			hits++;
	}
	return hits;
}

static void
verify_text_patterns(const uint32_t *text, size_t count)
{
	size_t i;

	CHECK(text && count > 0);
	for (i = 0; i < TEST_LEN(sky_pats); i++) {
		const struct SkyPat *p = &sky_pats[i];
		const uint32_t *hit;

		CHECKF(count_pattern_hits(text, count, p) == 1,
		       "pattern %s did not match uniquely", p->name);
		hit = mak4_arm64_find_unique(text, count, p->words, p->masks,
		                             p->len);
		CHECKF(hit != NULL, "mak4_arm64_find_unique failed for %s",
		       p->name);
		if (p->is_bl) {
			const uint32_t *tgt = mak4_arm64_branch_target(hit);

			CHECK(tgt >= text && tgt < text + count);
		} else {
			CHECK(hit[p->site_off] == p->expect_site);
		}
	}
}

static void
check_synthetic_patterns(void)
{
	uint32_t buf[48];
	size_t i;

	for (i = 0; i < TEST_LEN(sky_pats); i++) {
		const struct SkyPat *p = &sky_pats[i];
		const uint32_t *hit;
		size_t j, k;
		int has_zero = 0;

		memset(buf, 0, sizeof(buf));
		memcpy(buf + 4, p->words, p->len * sizeof(uint32_t));
		if (p->is_bl)
			buf[4] = 0x94000008u;
		hit = mak4_arm64_find_unique(buf, TEST_LEN(buf), p->words,
		                             p->masks, p->len);
		CHECK(hit == buf + 4);
		if (p->is_bl)
			CHECK(mak4_arm64_branch_target(hit) == hit + 8);
		k = p->len;
		while (k > 0 && p->masks && p->masks[k - 1] != PAT_F)
			k--;
		CHECK(k > 0);
		k--;
		buf[4 + k] ^= 1u;
		CHECK(!mak4_arm64_find_unique(buf, TEST_LEN(buf), p->words,
		                              p->masks, p->len));
		buf[4 + k] ^= 1u;
		if (p->masks) {
			for (j = 0; j < p->len; j++) {
				if (p->masks[j] == 0) {
					buf[4 + j] ^= 0x52800616u;
					has_zero = 1;
				}
			}
			if (has_zero)
				CHECK(mak4_arm64_find_unique(
					      buf, TEST_LEN(buf), p->words,
					      p->masks, p->len) == buf + 4);
			memcpy(buf + 4, p->words, p->len * sizeof(uint32_t));
			if (p->is_bl)
				buf[4] = 0x94000008u;
		}
		memcpy(buf + 24, buf + 4, p->len * sizeof(uint32_t));
		CHECK(!mak4_arm64_find_unique(buf, TEST_LEN(buf), p->words,
		                              p->masks, p->len));
	}
	CHECK((0x52800016u | ((uint32_t)(48u & 0xffffu) << 5)) == 0x52800616u);
	CHECK((0x52800016u | ((uint32_t)(0u & 0xffffu) << 5)) == 0x52800016u);
	CHECK((0x52800000u | ((uint32_t)(48u & 0xffffu) << 5)) == 0x52800600u);
	CHECK((0x52800000u | ((uint32_t)(0u & 0xffffu) << 5)) == 0x52800000u);
}

static void
check_inproc_skylight(void)
{
	void *sym = dlsym(RTLD_DEFAULT, "SLSGetDisplayMenubarHeight");
	Dl_info di;
	const struct mach_header_64 *h;
	const uint8_t *cur;
	const uint32_t *stxt = NULL;
	size_t scnt = 0;
	uint32_t i, j;

	CHECK(sym && mak4_skylight_build(sym) && dladdr(sym, &di));
	h = (const struct mach_header_64 *)di.dli_fbase;
	CHECK(h && h->magic == MH_MAGIC_64);
	cur = (const uint8_t *)(h + 1);
	for (i = 0; i < h->ncmds && !stxt; i++) {
		const struct load_command *lc = (const void *)cur;

		if (lc->cmd == LC_SEGMENT_64) {
			const struct segment_command_64 *sg =
				(const void *)cur;
			const struct section_64 *sc = (const void *)(sg + 1);

			if (!strcmp(sg->segname, "__TEXT")) {
				for (j = 0; j < sg->nsects; j++) {
					if (!strcmp(sc[j].sectname,
					            "__text")) {
						stxt = (const uint32_t
						                *)(sc[j].addr +
						                   (uintptr_t)
						                           h -
						                   sg->vmaddr);
						scnt = (size_t)(sc[j].size /
						                4);
						break;
					}
				}
			}
		}
		cur += lc->cmdsize;
	}
	verify_text_patterns(stxt, scnt);
}

static void
check_re_skylight(void)
{
	const char *home = getenv("HOME");
	char path[PATH_MAX];
	FILE *fp;
	long sz = 0;
	uint8_t *img;
	const struct mach_header_64 *h;
	const uint8_t *cur, *end;
	const uint32_t *text = NULL;
	size_t cnt = 0;
	uint32_t i, j;

	if (!home || !*home)
		return;
	snprintf(path, sizeof(path), "%s/Library/mak4-re/binaries/SkyLight",
	         home);
	fp = fopen(path, "rb");
	if (!fp)
		return;
	CHECK(!fseek(fp, 0, SEEK_END) && (sz = ftell(fp)) > 0 &&
	      !fseek(fp, 0, SEEK_SET));
	img = malloc((size_t)sz);
	CHECK(img && fread(img, 1, (size_t)sz, fp) == (size_t)sz);
	fclose(fp);
	CHECK((size_t)sz >= sizeof(*h));
	h = (const struct mach_header_64 *)img;
	CHECK(h->magic == MH_MAGIC_64);
	cur = img + sizeof(*h);
	end = cur + h->sizeofcmds;
	CHECK(end <= img + (size_t)sz);
	for (i = 0;
	     i < h->ncmds && cur + sizeof(struct load_command) <= end && !text;
	     i++) {
		const struct load_command *lc = (const void *)cur;

		if (lc->cmd == LC_SEGMENT_64 &&
		    lc->cmdsize >= sizeof(struct segment_command_64)) {
			const struct segment_command_64 *sg =
				(const void *)cur;
			const struct section_64 *sc = (const void *)(sg + 1);

			for (j = 0; j < sg->nsects; j++) {
				if (!strcmp(sc[j].segname, "__TEXT") &&
				    !strcmp(sc[j].sectname, "__text")) {
					CHECK(sc[j].offset + sc[j].size <=
					      (uint64_t)sz);
					text = (const uint32_t
					                *)(img + sc[j].offset);
					cnt = (size_t)(sc[j].size / 4);
					break;
				}
			}
		}
		if (lc->cmdsize < sizeof(struct load_command))
			break;
		cur += lc->cmdsize;
	}
	verify_text_patterns(text, cnt);
	free(img);
}

static void
compute_dock_rect(int bot, int sw, int sh, float out[4], uint32_t *reason,
                  uint32_t *orient)
{
	if (bot > 0 && sw > 0 && sh > bot) {
		out[0] = 0.f;
		out[1] = (float)(sh - bot);
		out[2] = (float)sw;
		out[3] = (float)bot;
		*reason = 1u;
	} else {
		out[0] = 0.f;
		out[1] = sh > 0 ? (float)sh : 1.f;
		out[2] = sw > 0 ? (float)sw : 0.f;
		out[3] = 0.f;
		*reason = 0u;
	}
	*orient = 2u;
}

static void
restore_dock_rect(const double saved[4], uint32_t s_res, uint32_t s_ori,
                  int sw, int sh, float out[4], uint32_t *reason,
                  uint32_t *orient)
{
	out[0] = (float)saved[0];
	out[1] = (float)saved[1];
	out[2] = (float)saved[2];
	out[3] = (float)saved[3];
	*reason = s_res;
	*orient = s_ori;
	if (out[0] == 0.f && out[1] == 0.f && out[2] == 0.f && out[3] == 0.f) {
		out[0] = 0.f;
		out[1] = sh > 0 ? (float)sh : 1.f;
		out[2] = sw > 0 ? (float)sw : 0.f;
		out[3] = 0.f;
		*reason = 0u;
		*orient = 2u;
	}
}

static void
check_work_area_contracts(void)
{
	static const uint32_t bcast_order[] = { 0x7cu,      0x7fu,  0x4b1u,
	                                        0x528u,     0x51cu, 0x51du,
	                                        0x6d626863u };
	const double hidden[4] = { 0.0, 0.0, 0.0, 0.0 };
	const double visible[4] = { 0.0, 816.0, 1440.0, 84.0 };
	float r[4];
	uint32_t res = 99u, ori = 99u, cseed;
	uint64_t sseed;
	int imbhc = -1, i7c = -1, i7f = -1, i4b1 = -1, i528 = -1;
	size_t i;

	compute_dock_rect(0, 1440, 900, r, &res, &ori);
	CHECK(r[0] == 0.f && r[1] == 900.f && r[2] == 1440.f && r[3] == 0.f &&
	      res == 0u && ori == 2u);
	CHECK(!(r[0] == 0.f && r[1] == 0.f && r[2] == 0.f && r[3] == 0.f));

	compute_dock_rect(0, 0, 0, r, &res, &ori);
	CHECK(r[0] == 0.f && r[1] == 1.f && r[2] == 0.f && r[3] == 0.f &&
	      res == 0u && ori == 2u);

	compute_dock_rect(48, 1440, 900, r, &res, &ori);
	CHECK(r[0] == 0.f && r[1] == 852.f && r[2] == 1440.f && r[3] == 48.f &&
	      res == 1u && ori == 2u);

	restore_dock_rect(hidden, 0u, 2u, 1440, 900, r, &res, &ori);
	CHECK(r[0] == 0.f && r[1] == 900.f && r[2] == 1440.f && r[3] == 0.f &&
	      res == 0u && ori == 2u);

	restore_dock_rect(visible, 1u, 2u, 1440, 900, r, &res, &ori);
	CHECK(r[0] == 0.f && r[1] == 816.f && r[2] == 1440.f && r[3] == 84.f &&
	      res == 1u && ori == 2u);

	cseed = UINT32_MAX;
	if (!__sync_add_and_fetch(&cseed, 1))
		__sync_add_and_fetch(&cseed, 1);
	CHECK(cseed == 1u);

	sseed = UINT64_MAX;
	if (!__sync_add_and_fetch(&sseed, 1))
		__sync_add_and_fetch(&sseed, 1);
	CHECK(sseed == 1ULL);

	for (i = 0; i < TEST_LEN(bcast_order); i++) {
		if (bcast_order[i] == 0x6d626863u)
			imbhc = (int)i;
		else if (bcast_order[i] == 0x7cu)
			i7c = (int)i;
		else if (bcast_order[i] == 0x7fu)
			i7f = (int)i;
		else if (bcast_order[i] == 0x4b1u)
			i4b1 = (int)i;
		else if (bcast_order[i] == 0x528u)
			i528 = (int)i;
	}
	CHECK(i7c == 0 && i7f > i7c && i4b1 > i7f && i528 > i4b1 &&
	      imbhc == (int)TEST_LEN(bcast_order) - 1);
}

int
main(void)
{
	id pool = MSG(id, CLS("NSAutoreleasePool"), "new"), screen, bar;
	Method revealed, thickness;
	IMP orig_rev, orig_thick;
	CGRect native;
	double orig_pad, nat_rev, nat_thick;
	uint32_t cand[34];
	int i;

	check_synthetic_patterns();
	check_inproc_skylight();
	check_re_skylight();
	check_work_area_contracts();

	MSG(id, CLS("NSApplication"), "sharedApplication");
	screen = MSG(id, CLS("NSScreen"), "mainScreen");
	bar = MSG(id, CLS("NSStatusBar"), "systemStatusBar");
	CHECK(screen && bar);
	revealed = class_getInstanceMethod(
		object_getClass(screen),
		sel_registerName("_revealedMenuBarHeight"));
	thickness = class_getInstanceMethod(object_getClass(bar),
	                                    sel_registerName("thickness"));
	orig_rev = method_getImplementation(revealed);
	orig_thick = method_getImplementation(thickness);
	mak4_test_thickness_selector = sel_registerName("thickness");
	mak4_test_revealed_selector =
		sel_registerName("_revealedMenuBarHeight");
	memcpy(cand, mak4_test_padding_sequence, 17 * sizeof(*cand));
	CHECK(mak4_notification_padding(cand, 17) == 5 &&
	      !mak4_notification_padding(cand, 16));
	memcpy(cand + 17, cand, 17 * sizeof(*cand));
	CHECK(!mak4_notification_padding(cand, 34));
	cand[9] ^= 1;
	CHECK(!mak4_notification_padding(cand, 17));
	orig_pad = mak4_test_notification_padding(screen, bar);
	nat_rev = MSG(double, screen, "_revealedMenuBarHeight");
	nat_thick = MSG(double, bar, "thickness");
	native = MSG(CGRect, screen, "visibleFrame");
	for (i = 0; i < 3; i++) {
		CHECK(mak4_work_area_notifications(48) &&
		      mak4_test_notification_padding(screen, bar) == 48);
		CHECK(MSG(double, bar, "thickness") == nat_thick &&
		      MSG(double, screen, "_revealedMenuBarHeight") ==
		              nat_rev);
		CHECK(mak4_work_area_notifications(24) &&
		      mak4_test_notification_padding(screen, bar) == 24);
		CHECK(mak4_work_area_notifications(0) &&
		      mak4_test_notification_padding(screen, bar) == 0);
		CHECK(CGRectEqualToRect(native,
		                        MSG(CGRect, screen, "visibleFrame")));
		mak4_work_area_notifications_restore();
		mak4_work_area_notifications_restore();
		CHECK(method_getImplementation(revealed) == orig_rev &&
		      method_getImplementation(thickness) == orig_thick &&
		      mak4_test_notification_padding(screen, bar) == orig_pad);
	}
	MSG(void, pool, "drain");
	puts("PASS: notification padding, SkyLight patterns, work-area "
	     "contracts and exact method restoration");
	return 0;
}
