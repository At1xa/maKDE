#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../dock/import-page.h"
#include "../inject/calls.h"
#include "../menubar/arm64-match.h"
#include "../menubar/code-page.h"
#include "../menubar/image-uuid.h"
#include "tiling-reserve.h"

#define MAX_RESERVE 256u
#define ARM64_PACIBSP 0xd503237fu
#define ARM64_MOV_W3_1 0x52800023u

typedef int32_t (*mbar_height_fn)(uint32_t display, uint32_t *height);
typedef int32_t (*autohide_fn)(uint32_t cid, uint8_t *enabled);
typedef uint32_t (*main_cid_fn)(void);
typedef void (*setdock_fn)(void *dc, uint32_t ori, uint32_t did, double cur,
                           double max);
typedef void *(*cf_center_fn)(void);
typedef void *(*cf_str_fn)(const void *, const char *, uint32_t);
typedef void (*cf_post_fn)(void *, const void *, const void *, const void *,
                           uint8_t);
typedef void (*cf_rel_fn)(const void *);

static const uint8_t wm_uuid[16] = { 0xda, 0x71, 0x53, 0x08, 0xd7, 0x0a,
                                     0x37, 0xc0, 0xb0, 0x20, 0x14, 0x31,
                                     0xa9, 0x9e, 0x41, 0xa1 };

static const uint32_t pat_guard[] = { 0x12000008u, 0x3901a668u, 0x6b0802dfu,
                                      0x54000160u, 0xaa1303e0u, 0xaa1303e1u };
static const uint32_t pat_reconfig[] = {
	0x6d03ac0au, 0x6d04bc0du, 0x6d480be0u,
	0x6d05a802u, 0x6d06b800u, 0xfd403fe0u
};
static const uint32_t pat_reconfig_dock[] = { 0x6d410fe0u, 0x6d088c02u,
                                              0xfd004c00u, 0xb94037e8u,
                                              0x39028008u, 0x39028415u };
static const uint32_t pat_hiding[] = { 0x1e6029cdu, 0x1e603948u, 0x9100077bu,
                                       0xa941539au, 0xfd40278cu, 0x6d49278bu,
                                       0x39428397u, 0x39428796u, 0x39432398u };
static const uint32_t pat_setdock[] = { 0xa90c7bfdu, 0x910303fdu, 0x29058be1u,
                                        0x4ea11c28u, 0x4ea01c09u, 0xaa0003f3u,
                                        0xf9401815u, 0xaa1503e0u };
static const uint32_t pat_dsc[] = { 0xaa0003e2u, 0x120002a3u, 0xaa1403e0u,
                                    0xad4003e2u, 0x4ea81d01u, 0x4ea91d23u };

static void *s_dc __attribute__((used));
static double s_tb __attribute__((used));
static const uint32_t *s_rr __attribute__((used));
static const uint32_t *s_rdr __attribute__((used));
static const uint32_t *s_hr __attribute__((used));
static const uint32_t *s_sdr __attribute__((used));
static uint32_t s_nd __attribute__((used));

static uint32_t s_dk_saved __attribute__((used));
static uint32_t s_dk_did __attribute__((used));
static uint32_t s_dk_ori __attribute__((used));
static double s_dk_cur __attribute__((used));
static double s_dk_max __attribute__((used));

static uint32_t s_mb_hits;
static uint32_t s_ah_hits;
static uint32_t s_re_hits __attribute__((used));
static uint32_t s_hu_hits __attribute__((used));
static uint32_t s_sd_hits __attribute__((used));
static double s_last_y __attribute__((used));
static double s_last_h __attribute__((used));
static double s_last_dcur __attribute__((used));
static double s_last_dmax __attribute__((used));
static uint32_t s_last_dhas __attribute__((used));

static uint32_t cur_top;
static int active;
static int s_resync;

static void **mbar_slot;
static void *mbar_saved;
static void **ah_slot;
static void *ah_saved;
static mbar_height_fn orig_mbar;
static autohide_fn orig_ah;
static main_cid_fn main_cid;

static uint32_t *p_re;
static uint32_t *p_redk;
static uint32_t *p_hu;
static uint32_t *p_sdi;
static uint32_t *s_sdi_entry;
static uint32_t *p_dsc;
static int re_patched;
static int redk_patched;
static int hu_patched;
static int sdi_patched;
static int dsc_patched;

extern void mak4_tr_reconfig(void);
extern void mak4_tr_reconfig_dock(void);
extern void mak4_tr_hiding(void);
extern void mak4_tr_setdock(void);

__asm__(".text\n"
        ".p2align 2\n"
        ".private_extern _mak4_tr_reconfig\n"
        "_mak4_tr_reconfig:\n"
        "adrp x16, _s_dc@PAGE\n"
        "str x19, [x16, _s_dc@PAGEOFF]\n"
        "stp d13, d15, [x0, #0x48]\n"
        "ldp d0, d2, [sp, #0x80]\n"
        "stp d2, d10, [x0, #0x58]\n"
        "adrp x16, _s_tb@PAGE\n"
        "ldr d16, [x16, _s_tb@PAGEOFF]\n"
        "fcmp d16, #0.0\n"
        "b.le 1f\n"
        "fsub d0, d0, d16\n"
        "fmov d17, xzr\n"
        "fmaxnm d0, d0, d17\n"
        "1:\n"
        "adrp x16, _s_last_y@PAGE\n"
        "str d2, [x16, _s_last_y@PAGEOFF]\n"
        "adrp x16, _s_last_h@PAGE\n"
        "str d0, [x16, _s_last_h@PAGEOFF]\n"
        "adrp x16, _s_re_hits@PAGE\n"
        "ldr w17, [x16, _s_re_hits@PAGEOFF]\n"
        "add w17, w17, #0x1\n"
        "str w17, [x16, _s_re_hits@PAGEOFF]\n"
        "stp d0, d14, [x0, #0x68]\n"
        "adrp x16, _s_rr@PAGE\n"
        "ldr x16, [x16, _s_rr@PAGEOFF]\n"
        "br x16\n"
        ".p2align 2\n"
        ".private_extern _mak4_tr_reconfig_dock\n"
        "_mak4_tr_reconfig_dock:\n"
        "ldr w8, [sp, #0x34]\n"
        "adrp x16, _s_nd@PAGE\n"
        "ldr w17, [x16, _s_nd@PAGEOFF]\n"
        "cbz w17, 2f\n"
        "cbz w21, 1f\n"
        "adrp x16, _s_dk_did@PAGE\n"
        "str w26, [x16, _s_dk_did@PAGEOFF]\n"
        "adrp x16, _s_dk_cur@PAGE\n"
        "str d3, [x16, _s_dk_cur@PAGEOFF]\n"
        "adrp x16, _s_dk_max@PAGE\n"
        "str d0, [x16, _s_dk_max@PAGEOFF]\n"
        "adrp x16, _s_dk_ori@PAGE\n"
        "str w8, [x16, _s_dk_ori@PAGEOFF]\n"
        "mov w17, #0x1\n"
        "adrp x16, _s_dk_saved@PAGE\n"
        "str w17, [x16, _s_dk_saved@PAGEOFF]\n"
        "1:\n"
        "fmov d3, xzr\n"
        "fmov d0, xzr\n"
        "mov w21, wzr\n"
        "b 3f\n"
        "2:\n"
        "cbnz w21, 3f\n"
        "adrp x16, _s_dk_saved@PAGE\n"
        "ldr w17, [x16, _s_dk_saved@PAGEOFF]\n"
        "cbz w17, 3f\n"
        "adrp x16, _s_dk_did@PAGE\n"
        "ldr w17, [x16, _s_dk_did@PAGEOFF]\n"
        "cmp w26, w17\n"
        "b.ne 3f\n"
        "adrp x16, _s_dk_cur@PAGE\n"
        "ldr d3, [x16, _s_dk_cur@PAGEOFF]\n"
        "adrp x16, _s_dk_max@PAGE\n"
        "ldr d0, [x16, _s_dk_max@PAGEOFF]\n"
        "adrp x16, _s_dk_ori@PAGE\n"
        "ldr w8, [x16, _s_dk_ori@PAGEOFF]\n"
        "mov w21, #0x1\n"
        "adrp x16, _s_dk_saved@PAGE\n"
        "str wzr, [x16, _s_dk_saved@PAGEOFF]\n"
        "3:\n"
        "adrp x16, _s_last_dcur@PAGE\n"
        "str d3, [x16, _s_last_dcur@PAGEOFF]\n"
        "adrp x16, _s_last_dmax@PAGE\n"
        "str d0, [x16, _s_last_dmax@PAGEOFF]\n"
        "adrp x16, _s_last_dhas@PAGE\n"
        "str w21, [x16, _s_last_dhas@PAGEOFF]\n"
        "stp d2, d3, [x0, #0x88]\n"
        "str d0, [x0, #0x98]\n"
        "strb w8, [x0, #0xa0]\n"
        "adrp x16, _s_rdr@PAGE\n"
        "ldr x16, [x16, _s_rdr@PAGEOFF]\n"
        "br x16\n"
        ".p2align 2\n"
        ".private_extern _mak4_tr_hiding\n"
        "_mak4_tr_hiding:\n"
        "ldr x17, [sp, #0x50]\n"
        "adrp x16, _s_dc@PAGE\n"
        "str x17, [x16, _s_dc@PAGEOFF]\n"
        "adrp x16, _s_tb@PAGE\n"
        "ldr d16, [x16, _s_tb@PAGEOFF]\n"
        "fcmp d16, #0.0\n"
        "b.le 1f\n"
        "fsub d8, d8, d16\n"
        "fmov d17, xzr\n"
        "fmaxnm d8, d8, d17\n"
        "1:\n"
        "ldr d12, [x28, #0x48]\n"
        "ldp d11, d9, [x28, #0x90]\n"
        "ldrb w23, [x28, #0xa0]\n"
        "ldrb w22, [x28, #0xa1]\n"
        "adrp x16, _s_nd@PAGE\n"
        "ldr w17, [x16, _s_nd@PAGEOFF]\n"
        "cbz w17, 2f\n"
        "cbz w22, 3f\n"
        "adrp x16, _s_dk_did@PAGE\n"
        "str w19, [x16, _s_dk_did@PAGEOFF]\n"
        "adrp x16, _s_dk_cur@PAGE\n"
        "str d11, [x16, _s_dk_cur@PAGEOFF]\n"
        "adrp x16, _s_dk_max@PAGE\n"
        "str d9, [x16, _s_dk_max@PAGEOFF]\n"
        "adrp x16, _s_dk_ori@PAGE\n"
        "str w23, [x16, _s_dk_ori@PAGEOFF]\n"
        "mov w17, #0x1\n"
        "adrp x16, _s_dk_saved@PAGE\n"
        "str w17, [x16, _s_dk_saved@PAGEOFF]\n"
        "3:\n"
        "fmov d11, xzr\n"
        "fmov d9, xzr\n"
        "mov w22, wzr\n"
        "b 4f\n"
        "2:\n"
        "cbnz w22, 4f\n"
        "adrp x16, _s_dk_saved@PAGE\n"
        "ldr w17, [x16, _s_dk_saved@PAGEOFF]\n"
        "cbz w17, 4f\n"
        "adrp x16, _s_dk_did@PAGE\n"
        "ldr w17, [x16, _s_dk_did@PAGEOFF]\n"
        "cmp w19, w17\n"
        "b.ne 4f\n"
        "adrp x16, _s_dk_cur@PAGE\n"
        "ldr d11, [x16, _s_dk_cur@PAGEOFF]\n"
        "adrp x16, _s_dk_max@PAGE\n"
        "ldr d9, [x16, _s_dk_max@PAGEOFF]\n"
        "adrp x16, _s_dk_ori@PAGE\n"
        "ldr w23, [x16, _s_dk_ori@PAGEOFF]\n"
        "mov w22, #0x1\n"
        "adrp x16, _s_dk_saved@PAGE\n"
        "str wzr, [x16, _s_dk_saved@PAGEOFF]\n"
        "4:\n"
        "adrp x16, _s_hu_hits@PAGE\n"
        "ldr w17, [x16, _s_hu_hits@PAGEOFF]\n"
        "add w17, w17, #0x1\n"
        "str w17, [x16, _s_hu_hits@PAGEOFF]\n"
        "adrp x16, _s_last_y@PAGE\n"
        "str d13, [x16, _s_last_y@PAGEOFF]\n"
        "adrp x16, _s_last_h@PAGE\n"
        "str d8, [x16, _s_last_h@PAGEOFF]\n"
        "adrp x16, _s_last_dcur@PAGE\n"
        "str d11, [x16, _s_last_dcur@PAGEOFF]\n"
        "adrp x16, _s_last_dmax@PAGE\n"
        "str d9, [x16, _s_last_dmax@PAGEOFF]\n"
        "adrp x16, _s_last_dhas@PAGE\n"
        "str w22, [x16, _s_last_dhas@PAGEOFF]\n"
        "adrp x16, _s_hr@PAGE\n"
        "ldr x16, [x16, _s_hr@PAGEOFF]\n"
        "br x16\n"
        ".p2align 2\n"
        ".private_extern _mak4_tr_setdock\n"
        "_mak4_tr_setdock:\n"
        "adrp x16, _s_dc@PAGE\n"
        "str x0, [x16, _s_dc@PAGEOFF]\n"
        "adrp x16, _s_sd_hits@PAGE\n"
        "ldr w17, [x16, _s_sd_hits@PAGEOFF]\n"
        "add w17, w17, #0x1\n"
        "str w17, [x16, _s_sd_hits@PAGEOFF]\n"
        "adrp x16, _s_nd@PAGE\n"
        "ldr w17, [x16, _s_nd@PAGEOFF]\n"
        "cbz w17, 2f\n"
        "cbz w2, 1f\n"
        "fcmp d0, #0.0\n"
        "b.gt 0f\n"
        "fcmp d1, #0.0\n"
        "b.gt 0f\n"
        "adrp x16, _s_dk_saved@PAGE\n"
        "ldr w17, [x16, _s_dk_saved@PAGEOFF]\n"
        "cbnz w17, 1f\n"
        "0:\n"
        "adrp x16, _s_dk_ori@PAGE\n"
        "str w1, [x16, _s_dk_ori@PAGEOFF]\n"
        "adrp x16, _s_dk_did@PAGE\n"
        "str w2, [x16, _s_dk_did@PAGEOFF]\n"
        "adrp x16, _s_dk_cur@PAGE\n"
        "str d0, [x16, _s_dk_cur@PAGEOFF]\n"
        "adrp x16, _s_dk_max@PAGE\n"
        "str d1, [x16, _s_dk_max@PAGEOFF]\n"
        "mov w17, #0x1\n"
        "adrp x16, _s_dk_saved@PAGE\n"
        "str w17, [x16, _s_dk_saved@PAGEOFF]\n"
        "1:\n"
        "mov w2, wzr\n"
        "fmov d0, xzr\n"
        "fmov d1, xzr\n"
        "2:\n"
        "adrp x16, _s_last_dcur@PAGE\n"
        "str d0, [x16, _s_last_dcur@PAGEOFF]\n"
        "adrp x16, _s_last_dmax@PAGE\n"
        "str d1, [x16, _s_last_dmax@PAGEOFF]\n"
        "cmp w2, #0x0\n"
        "cset w17, ne\n"
        "adrp x16, _s_last_dhas@PAGE\n"
        "str w17, [x16, _s_last_dhas@PAGEOFF]\n"
        "stp w1, w2, [sp, #0x2c]\n"
        "mov.16b v8, v1\n"
        "mov.16b v9, v0\n"
        "mov x19, x0\n"
        "adrp x16, _s_sdr@PAGE\n"
        "ldr x16, [x16, _s_sdr@PAGEOFF]\n"
        "br x16\n");

static int32_t
h_mbar(uint32_t display, uint32_t *height)
{
	int32_t r = 0;
	uint32_t t;

	dispatch_group_enter(mak4_calls());
	__atomic_add_fetch(&s_mb_hits, 1u, __ATOMIC_RELAXED);
	if (__atomic_load_n(&active, __ATOMIC_ACQUIRE) &&
	    (t = __atomic_load_n(&cur_top, __ATOMIC_ACQUIRE)) > 0) {
		if (height)
			*height = t;
	} else if (orig_mbar) {
		r = orig_mbar(display, height);
	}
	dispatch_group_leave(mak4_calls());
	return r;
}

static void
repost_hiding(void *ctx)
{
	cf_center_fn get_dc;
	cf_str_fn mk_str;
	cf_post_fn post;
	cf_rel_fn rel;
	void *dc, *nm;

	(void)ctx;
	if (__atomic_load_n(&active, __ATOMIC_ACQUIRE)) {
		get_dc = (cf_center_fn)dlsym(
			RTLD_DEFAULT,
			"CFNotificationCenterGetDistributedCenter");
		mk_str = (cf_str_fn)dlsym(RTLD_DEFAULT,
		                          "CFStringCreateWithCString");
		post = (cf_post_fn)dlsym(
			RTLD_DEFAULT, "CFNotificationCenterPostNotification");
		rel = (cf_rel_fn)dlsym(RTLD_DEFAULT, "CFRelease");
		if (get_dc && mk_str && post && rel && (dc = get_dc()) &&
		    (nm = mk_str(NULL,
		                 "AppleInterfaceMenuBarHidingChangedNotificati"
		                 "on",
		                 0x08000100u))) {
			post(dc, nm, NULL, NULL, 1);
			rel(nm);
		}
	}
	dispatch_group_leave(mak4_calls());
}

static void
mark_dirty(uint32_t top)
{
	uint8_t *flag;
	uint8_t real_ah = 0, want = top == 0 ? 1u : 0u;

	if (s_dc) {
		__atomic_store_n(&s_resync, 0, __ATOMIC_RELEASE);
		flag = (uint8_t *)s_dc + 0x69;
		if (*flag == want)
			*flag ^= 1u;
		return;
	}
	if (orig_ah && main_cid && orig_ah(main_cid(), &real_ah) == 0 &&
	    (real_ah != 0) == want)
		__atomic_store_n(&s_resync, 1, __ATOMIC_RELEASE);
}

static int32_t
h_ah(uint32_t cid, uint8_t *enabled)
{
	int32_t r = 0;
	uint8_t want;

	dispatch_group_enter(mak4_calls());
	__atomic_add_fetch(&s_ah_hits, 1u, __ATOMIC_RELAXED);
	if (__atomic_load_n(&active, __ATOMIC_ACQUIRE)) {
		want = __atomic_load_n(&cur_top, __ATOMIC_ACQUIRE) == 0 ? 1u :
		                                                          0u;
		if (__atomic_exchange_n(&s_resync, 0, __ATOMIC_ACQ_REL)) {
			want ^= 1u;
			dispatch_group_enter(mak4_calls());
			dispatch_async_f(dispatch_get_main_queue(), NULL,
			                 repost_hiding);
		}
		if (enabled)
			*enabled = want;
	} else if (orig_ah) {
		r = orig_ah(cid, enabled);
	}
	dispatch_group_leave(mak4_calls());
	return r;
}

static int
parse_u32(const char **sp, uint32_t max, uint32_t *out)
{
	const char *p = *sp;
	uint32_t v = 0;

	if (*p < '0' || *p > '9')
		return 0;
	while (*p >= '0' && *p <= '9') {
		v = v * 10u + (uint32_t)(*p - '0');
		if (v > max)
			return 0;
		p++;
	}
	*sp = p;
	*out = v;
	return 1;
}

int
mak4_tiling_reserve_parse(const char *arg, uint32_t *top, uint32_t *bottom,
                          int *no_dock)
{
	const char *p = arg;
	uint32_t t, b, nd = 0;

	if (!arg || !top || !bottom || !no_dock)
		return 0;
	if (!parse_u32(&p, MAX_RESERVE, &t) || *p != ' ')
		return 0;
	p++;
	if (!parse_u32(&p, MAX_RESERVE, &b))
		return 0;
	if (*p == ' ') {
		p++;
		if (!parse_u32(&p, 1u, &nd))
			return 0;
	}
	if (*p != '\0')
		return 0;
	*top = t;
	*bottom = b;
	*no_dock = (int)nd;
	return 1;
}

int
mak4_tiling_reserve_admit(const uint32_t *text, size_t count,
                          struct mak4_tiling_sites *out)
{
	const uint32_t *g, *r, *rd, *h, *sd, *dc;
	size_t sdi;

	if (!text || !count || !out)
		return 0;
	g = mak4_arm64_find_unique(text, count, pat_guard, NULL,
	                           sizeof(pat_guard) / sizeof(*pat_guard));
	r = mak4_arm64_find_unique(text, count, pat_reconfig, NULL,
	                           sizeof(pat_reconfig) /
	                                   sizeof(*pat_reconfig));
	rd = mak4_arm64_find_unique(text, count, pat_reconfig_dock, NULL,
	                            sizeof(pat_reconfig_dock) /
	                                    sizeof(*pat_reconfig_dock));
	h = mak4_arm64_find_unique(text, count, pat_hiding, NULL,
	                           sizeof(pat_hiding) / sizeof(*pat_hiding));
	sd = mak4_arm64_find_unique(text, count, pat_setdock, NULL,
	                            sizeof(pat_setdock) /
	                                    sizeof(*pat_setdock));
	dc = mak4_arm64_find_unique(text, count, pat_dsc, NULL,
	                            sizeof(pat_dsc) / sizeof(*pat_dsc));
	if (!g || !r || !rd || !h || !sd || !dc)
		return 0;
	sdi = (size_t)(sd - text) + 2u;
	if (sdi < 12u || text[sdi - 12u] != ARM64_PACIBSP)
		return 0;
	out->guard = (size_t)(g - text) + 3u;
	out->reconfig = (size_t)(r - text) + 1u;
	out->reconfig_dock = (size_t)(rd - text) + 1u;
	out->hiding = (size_t)(h - text) + 4u;
	out->setdock = sdi;
	out->dsc = (size_t)(dc - text) + 1u;
	return 1;
}

void
mak4_tiling_reserve_restore(void)
{
	uint32_t w;
	uint8_t real_ah = 0;
	uint8_t *flag;
	setdock_fn fn;
	int ke = 0;

	__atomic_store_n(&active, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&s_resync, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&cur_top, 0, __ATOMIC_RELEASE);
	s_tb = 0.0;
	__atomic_store_n(&s_nd, 0u, __ATOMIC_RELEASE);
	if (dsc_patched && p_dsc) {
		w = pat_dsc[1];
		mak4_code_page_patch(p_dsc, &w, 1, &ke);
		dsc_patched = 0;
	}
	if (sdi_patched && p_sdi) {
		mak4_code_page_patch(p_sdi, pat_setdock + 2, 4, &ke);
		sdi_patched = 0;
	}
	if (hu_patched && p_hu) {
		mak4_code_page_patch(p_hu, pat_hiding + 4, 4, &ke);
		hu_patched = 0;
	}
	if (redk_patched && p_redk) {
		mak4_code_page_patch(p_redk, pat_reconfig_dock + 1, 4, &ke);
		redk_patched = 0;
	}
	if (re_patched && p_re) {
		mak4_code_page_patch(p_re, pat_reconfig + 1, 4, &ke);
		re_patched = 0;
	}
	if (ah_slot && ah_saved)
		import_page_write(ah_slot, ah_saved);
	if (mbar_slot && mbar_saved)
		import_page_write(mbar_slot, mbar_saved);
	if (s_dc && s_dk_saved && s_sdi_entry) {
		fn = (setdock_fn)ptrauth_sign_unauthenticated(
			(void *)s_sdi_entry, ptrauth_key_function_pointer, 0);
		memcpy((char *)s_dc + 0x50, &s_dk_did, sizeof(s_dk_did));
		memcpy((char *)s_dc + 0x58, &s_dk_cur, sizeof(s_dk_cur));
		memcpy((char *)s_dc + 0x60, &s_dk_max, sizeof(s_dk_max));
		*((uint8_t *)s_dc + 0x68) = (uint8_t)s_dk_ori;
		fn(s_dc, s_dk_ori, s_dk_did, s_dk_cur, s_dk_max);
	}
	if (s_dc && orig_ah && main_cid &&
	    orig_ah(main_cid(), &real_ah) == 0) {
		flag = (uint8_t *)s_dc + 0x69;
		if (*flag == (real_ah != 0))
			*flag ^= 1u;
	}
	s_dc = NULL;
	s_rr = NULL;
	s_rdr = NULL;
	s_hr = NULL;
	s_sdr = NULL;
	s_dk_saved = 0;
	s_dk_did = 0;
	s_dk_ori = 0;
	s_dk_cur = 0.0;
	s_dk_max = 0.0;
	s_mb_hits = 0;
	s_ah_hits = 0;
	s_re_hits = 0;
	s_hu_hits = 0;
	s_sd_hits = 0;
	s_last_y = 0.0;
	s_last_h = 0.0;
	s_last_dcur = 0.0;
	s_last_dmax = 0.0;
	s_last_dhas = 0;
	cur_top = 0;
	active = 0;
	mbar_slot = NULL;
	mbar_saved = NULL;
	ah_slot = NULL;
	ah_saved = NULL;
	orig_mbar = NULL;
	orig_ah = NULL;
	main_cid = NULL;
	p_re = NULL;
	p_redk = NULL;
	p_hu = NULL;
	p_sdi = NULL;
	s_sdi_entry = NULL;
	p_dsc = NULL;
}

int
mak4_tiling_reserve_apply(uint32_t top, uint32_t bottom, int no_dock)
{
	const struct mach_header_64 *hdr;
	struct mak4_tiling_sites sites;
	uint8_t *txt;
	unsigned long sz = 0;
	void *sym_mbar, *sym_ah, *sym_cid;
	uint32_t *words, j_re[4], j_redk[4], j_hu[4], j_sdi[4], w;
	int ke = 0;

	if (!top && !bottom && !no_dock) {
		mak4_tiling_reserve_restore();
		return 1;
	}
	if (active) {
		uint32_t nd = no_dock ? 1u : 0u;
		int chg =
			top != cur_top || (double)bottom != s_tb || nd != s_nd;
		__atomic_store_n(&s_nd, nd, __ATOMIC_RELEASE);
		__atomic_store_n(&cur_top, top, __ATOMIC_RELEASE);
		s_tb = (double)bottom;
		if (chg)
			mark_dirty(top);
		return 1;
	}
	hdr = (const struct mach_header_64 *)_dyld_get_image_header(0);
	if (!hdr ||
	    !mak4_image_uuid(hdr, sizeof(*hdr) + hdr->sizeofcmds, wm_uuid))
		return 0;
	txt = getsectiondata(hdr, "__TEXT", "__text", &sz);
	if (!txt || sz < sizeof(uint32_t))
		return 0;
	words = (uint32_t *)txt;
	if (!mak4_tiling_reserve_admit(words, sz / sizeof(uint32_t), &sites))
		return 0;
	sym_mbar = dlsym(RTLD_DEFAULT, "SLSGetDisplayMenubarHeight");
	sym_ah = dlsym(RTLD_DEFAULT, "CGSGetMenuBarAutohideEnabled");
	sym_cid = dlsym(RTLD_DEFAULT, "CGSMainConnectionID");
	if (!sym_mbar || !sym_ah || !sym_cid)
		return 0;
	mbar_slot = import_page_find_slot(sym_mbar);
	ah_slot = import_page_find_slot(sym_ah);
	if (!mbar_slot || !ah_slot) {
		mbar_slot = NULL;
		ah_slot = NULL;
		return 0;
	}
	orig_mbar = (mbar_height_fn)sym_mbar;
	orig_ah = (autohide_fn)sym_ah;
	main_cid = (main_cid_fn)sym_cid;
	p_re = words + sites.reconfig;
	p_redk = words + sites.reconfig_dock;
	p_hu = words + sites.hiding;
	p_sdi = words + sites.setdock;
	s_sdi_entry = p_sdi - 12;
	p_dsc = words + sites.dsc;
	__atomic_store_n(&cur_top, top, __ATOMIC_RELEASE);
	__atomic_store_n(&s_nd, no_dock ? 1u : 0u, __ATOMIC_RELEASE);
	s_tb = (double)bottom;
	s_rr = p_re + 4;
	s_rdr = p_redk + 4;
	s_hr = p_hu + 4;
	s_sdr = p_sdi + 4;
	if (import_page_redirect(mbar_slot, (void *)h_mbar, &mbar_saved))
		goto fail;
	if (import_page_redirect(ah_slot, (void *)h_ah, &ah_saved))
		goto fail;
	mak4_code_jump_words(j_re, (const void *)mak4_tr_reconfig);
	if (mak4_code_page_patch(p_re, j_re, 4, &ke))
		goto fail;
	re_patched = 1;
	mak4_code_jump_words(j_redk, (const void *)mak4_tr_reconfig_dock);
	if (mak4_code_page_patch(p_redk, j_redk, 4, &ke))
		goto fail;
	redk_patched = 1;
	mak4_code_jump_words(j_hu, (const void *)mak4_tr_hiding);
	if (mak4_code_page_patch(p_hu, j_hu, 4, &ke))
		goto fail;
	hu_patched = 1;
	mak4_code_jump_words(j_sdi, (const void *)mak4_tr_setdock);
	if (mak4_code_page_patch(p_sdi, j_sdi, 4, &ke))
		goto fail;
	sdi_patched = 1;
	w = ARM64_MOV_W3_1;
	if (mak4_code_page_patch(p_dsc, &w, 1, &ke))
		goto fail;
	dsc_patched = 1;
	mark_dirty(top);
	__atomic_store_n(&active, 1, __ATOMIC_RELEASE);
	return 1;
fail:
	mak4_tiling_reserve_restore();
	return 0;
}

int
mak4_tiling_reserve_active(void)
{
	return active;
}

size_t
mak4_tiling_reserve_status(char *buf, size_t len)
{
	int n, act;
	uint32_t top, nd, dh, mbh, ahh, reh, huh, sdh;
	double bot, ly, lh, dc, dm;

	if (!buf || !len)
		return 0;
	act = __atomic_load_n(&active, __ATOMIC_ACQUIRE) ? 1 : 0;
	top = __atomic_load_n(&cur_top, __ATOMIC_ACQUIRE);
	bot = s_tb;
	nd = __atomic_load_n(&s_nd, __ATOMIC_ACQUIRE);
	mbh = __atomic_load_n(&s_mb_hits, __ATOMIC_RELAXED);
	ahh = __atomic_load_n(&s_ah_hits, __ATOMIC_RELAXED);
	reh = s_re_hits;
	huh = s_hu_hits;
	sdh = s_sd_hits;
	ly = s_last_y;
	lh = s_last_h;
	dc = s_last_dcur;
	dm = s_last_dmax;
	dh = s_last_dhas;
	n = snprintf(buf, len,
	             "tiling=%d top=%u bottom=%.0f no_dock=%u "
	             "hits=%u,%u,%u,%u,%u layout=%.1f,%.1f dock=%.1f,%.1f,%u",
	             act, top, bot, nd, mbh, ahh, reh, huh, sdh, ly, lh, dc,
	             dm, dh);
	if (n < 0)
		return buf[0] = '\0', 0;
	return (size_t)n >= len ? len - 1 : (size_t)n;
}
