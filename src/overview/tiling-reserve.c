#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <ptrauth.h>
#include <sched.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "../dock/import-page.h"
#include "../inject/calls.h"
#include "../menubar/arm64-match.h"
#include "../menubar/code-page.h"
#include "../menubar/image-uuid.h"
#include "tiling-reserve.h"
#define MAX_RESERVE 256u
#define ARM64_PACIBSP 0xd503237fu
#define ARM64_NOP 0xd503201fu
#define ARM64_MOV_W3_1 0x52800023u
#define TR_CHK(f, o) \
        typedef char tr_chk_##f[(offsetof(struct tr_state, f) == (o)) ? 1 : -1]
typedef int32_t (*mbar_height_fn)(uint32_t, uint32_t *);
typedef int32_t (*autohide_fn)(uint32_t, uint8_t *);
typedef uint32_t (*main_cid_fn)(void);
typedef void (*setdock_fn)(void *, uint32_t, uint32_t, double, double);
static const char wm_path[] =
	"/System/Library/CoreServices/WindowManager.app/Contents/MacOS/"
	"WindowManager";
static const uint32_t pat_guard[6] = { 0x12000008u, 0x3901a668u, 0x6b0802dfu,
                                       0x54000160u, 0xaa1303e0u, 0xaa1303e1u };
static const uint32_t pat_reconfig[6] = { 0x6d03ac0au, 0x6d04bc0du,
                                          0x6d480be0u, 0x6d05a802u,
                                          0x6d06b800u, 0xfd403fe0u };
static const uint32_t pat_reconfig_dock[6] = { 0x6d410fe0u, 0x6d088c02u,
                                               0xfd004c00u, 0xb94037e8u,
                                               0x39028008u, 0x39028415u };
static const uint32_t pat_hiding[9] = {
	0x1e6029cdu, 0x1e603948u, 0x9100077bu, 0xa941539au, 0xfd40278cu,
	0x6d49278bu, 0x39428397u, 0x39428796u, 0x39432398u
};
static const uint32_t pat_setdock[8] = { 0xa90c7bfdu, 0x910303fdu, 0x29058be1u,
                                         0x4ea11c28u, 0x4ea01c09u, 0xaa0003f3u,
                                         0xf9401815u, 0xaa1503e0u };
static const uint32_t pat_dsc[6] = { 0xaa0003e2u, 0x120002a3u, 0xaa1403e0u,
                                     0xad4003e2u, 0x4ea81d01u, 0x4ea91d23u };
static const struct {
	const uint32_t *pat;
	size_t len, delta;
} pats[6] = { { pat_guard, 6, 3 },         { pat_reconfig, 6, 1 },
              { pat_reconfig_dock, 6, 1 }, { pat_hiding, 9, 4 },
              { pat_setdock, 8, 2 },       { pat_dsc, 6, 1 } };
struct tr_state {
	void *dc;
	double tb;
	const uint32_t *ret[4];
	double dk_cur, dk_max, last_y, last_h, last_dcur, last_dmax;
	uint32_t nd, dk_saved, dk_did, dk_ori;
	uint32_t re_hits, hu_hits, sd_hits, last_dhas;
	uint32_t inflight, mb_hits, ah_hits, cur_top;
	int active;
	void **mbar_slot, *mbar_saved, **ah_slot, *ah_saved;
	mbar_height_fn orig_mbar;
	autohide_fn orig_ah;
	main_cid_fn main_cid;
	uint32_t *p[6], *sdi_entry;
	uint8_t patched[6];
};
TR_CHK(dc, 0x00);
TR_CHK(tb, 0x08);
TR_CHK(ret, 0x10);
TR_CHK(dk_cur, 0x30);
TR_CHK(dk_max, 0x38);
TR_CHK(last_y, 0x40);
TR_CHK(last_h, 0x48);
TR_CHK(last_dcur, 0x50);
TR_CHK(last_dmax, 0x58);
TR_CHK(nd, 0x60);
TR_CHK(dk_saved, 0x64);
TR_CHK(dk_did, 0x68);
TR_CHK(dk_ori, 0x6c);
TR_CHK(re_hits, 0x70);
TR_CHK(hu_hits, 0x74);
TR_CHK(sd_hits, 0x78);
TR_CHK(last_dhas, 0x7c);
TR_CHK(inflight, 0x80);
static struct tr_state tr __attribute__((used));
extern void mkd_tr_reconfig(void);
extern void mkd_tr_reconfig_dock(void);
extern void mkd_tr_hiding(void);
extern void mkd_tr_setdock(void);
__asm__(".text\n"
        ".p2align 2\n"
        ".private_extern _mkd_tr_reconfig\n"
        "_mkd_tr_reconfig:\n"
        "adrp x16, _tr@PAGE\n"
        "add x16, x16, _tr@PAGEOFF\n"
        "add x17, x16, #0x80\n"
        "mov w16, #0x1\n"
        "ldaddal w16, wzr, [x17]\n"
        "sub x16, x17, #0x80\n"
        "str x19, [x16, #0x00]\n"
        "stp d13, d15, [x0, #0x48]\n"
        "ldp d0, d2, [sp, #0x80]\n"
        "stp d2, d10, [x0, #0x58]\n"
        "ldr d16, [x16, #0x08]\n"
        "fcmp d16, #0.0\n"
        "b.le 1f\n"
        "fsub d0, d0, d16\n"
        "fmov d17, xzr\n"
        "fmaxnm d0, d0, d17\n"
        "1:\n"
        "stp d2, d0, [x16, #0x40]\n"
        "ldr w17, [x16, #0x70]\n"
        "add w17, w17, #0x1\n"
        "str w17, [x16, #0x70]\n"
        "stp d0, d14, [x0, #0x68]\n"
        "ldr x17, [x16, #0x10]\n"
        "str x17, [sp, #-16]!\n"
        "add x16, x16, #0x80\n"
        "mov w17, #-1\n"
        "ldaddl w17, wzr, [x16]\n"
        "ldr x16, [sp], #16\n"
        "br x16\n"
        ".p2align 2\n"
        ".private_extern _mkd_tr_reconfig_dock\n"
        "_mkd_tr_reconfig_dock:\n"
        "adrp x16, _tr@PAGE\n"
        "add x16, x16, _tr@PAGEOFF\n"
        "add x17, x16, #0x80\n"
        "mov w16, #0x1\n"
        "ldaddal w16, wzr, [x17]\n"
        "sub x16, x17, #0x80\n"
        "ldr w8, [sp, #0x34]\n"
        "ldr w17, [x16, #0x60]\n"
        "cbz w17, 2f\n"
        "cbz w21, 1f\n"
        "stp d3, d0, [x16, #0x30]\n"
        "stp w26, w8, [x16, #0x68]\n"
        "mov w17, #0x1\n"
        "str w17, [x16, #0x64]\n"
        "1:\n"
        "fmov d3, xzr\n"
        "fmov d0, xzr\n"
        "mov w21, wzr\n"
        "b 3f\n"
        "2:\n"
        "cbnz w21, 3f\n"
        "ldr w17, [x16, #0x64]\n"
        "cbz w17, 3f\n"
        "ldr w17, [x16, #0x68]\n"
        "cmp w26, w17\n"
        "b.ne 3f\n"
        "ldp d3, d0, [x16, #0x30]\n"
        "ldr w8, [x16, #0x6c]\n"
        "mov w21, #0x1\n"
        "str wzr, [x16, #0x64]\n"
        "3:\n"
        "stp d3, d0, [x16, #0x50]\n"
        "str w21, [x16, #0x7c]\n"
        "stp d2, d3, [x0, #0x88]\n"
        "str d0, [x0, #0x98]\n"
        "strb w8, [x0, #0xa0]\n"
        "ldr x17, [x16, #0x18]\n"
        "str x17, [sp, #-16]!\n"
        "add x16, x16, #0x80\n"
        "mov w17, #-1\n"
        "ldaddl w17, wzr, [x16]\n"
        "ldr x16, [sp], #16\n"
        "br x16\n"
        ".p2align 2\n"
        ".private_extern _mkd_tr_hiding\n"
        "_mkd_tr_hiding:\n"
        "adrp x16, _tr@PAGE\n"
        "add x16, x16, _tr@PAGEOFF\n"
        "add x17, x16, #0x80\n"
        "mov w16, #0x1\n"
        "ldaddal w16, wzr, [x17]\n"
        "sub x16, x17, #0x80\n"
        "ldr x17, [sp, #0x50]\n"
        "str x17, [x16, #0x00]\n"
        "ldr d16, [x16, #0x08]\n"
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
        "ldr w17, [x16, #0x60]\n"
        "cbz w17, 2f\n"
        "cbz w22, 3f\n"
        "stp d11, d9, [x16, #0x30]\n"
        "stp w19, w23, [x16, #0x68]\n"
        "mov w17, #0x1\n"
        "str w17, [x16, #0x64]\n"
        "3:\n"
        "fmov d11, xzr\n"
        "fmov d9, xzr\n"
        "mov w22, wzr\n"
        "b 4f\n"
        "2:\n"
        "cbnz w22, 4f\n"
        "ldr w17, [x16, #0x64]\n"
        "cbz w17, 4f\n"
        "ldr w17, [x16, #0x68]\n"
        "cmp w19, w17\n"
        "b.ne 4f\n"
        "ldp d11, d9, [x16, #0x30]\n"
        "ldr w23, [x16, #0x6c]\n"
        "mov w22, #0x1\n"
        "str wzr, [x16, #0x64]\n"
        "4:\n"
        "ldr w17, [x16, #0x74]\n"
        "add w17, w17, #0x1\n"
        "str w17, [x16, #0x74]\n"
        "stp d13, d8, [x16, #0x40]\n"
        "stp d11, d9, [x16, #0x50]\n"
        "str w22, [x16, #0x7c]\n"
        "ldr x17, [x16, #0x20]\n"
        "str x17, [sp, #-16]!\n"
        "add x16, x16, #0x80\n"
        "mov w17, #-1\n"
        "ldaddl w17, wzr, [x16]\n"
        "ldr x16, [sp], #16\n"
        "br x16\n"
        ".p2align 2\n"
        ".private_extern _mkd_tr_setdock\n"
        "_mkd_tr_setdock:\n"
        "adrp x16, _tr@PAGE\n"
        "add x16, x16, _tr@PAGEOFF\n"
        "add x17, x16, #0x80\n"
        "mov w16, #0x1\n"
        "ldaddal w16, wzr, [x17]\n"
        "sub x16, x17, #0x80\n"
        "str x0, [x16, #0x00]\n"
        "ldr w17, [x16, #0x78]\n"
        "add w17, w17, #0x1\n"
        "str w17, [x16, #0x78]\n"
        "ldr w17, [x16, #0x60]\n"
        "cbz w17, 2f\n"
        "cbz w2, 1f\n"
        "fcmp d0, #0.0\n"
        "b.gt 0f\n"
        "fcmp d1, #0.0\n"
        "b.gt 0f\n"
        "ldr w17, [x16, #0x64]\n"
        "cbnz w17, 1f\n"
        "0:\n"
        "stp w2, w1, [x16, #0x68]\n"
        "stp d0, d1, [x16, #0x30]\n"
        "mov w17, #0x1\n"
        "str w17, [x16, #0x64]\n"
        "1:\n"
        "mov w2, wzr\n"
        "fmov d0, xzr\n"
        "fmov d1, xzr\n"
        "2:\n"
        "stp d0, d1, [x16, #0x50]\n"
        "cmp w2, #0x0\n"
        "cset w17, ne\n"
        "str w17, [x16, #0x7c]\n"
        "stp w1, w2, [sp, #0x2c]\n"
        "mov.16b v8, v1\n"
        "mov.16b v9, v0\n"
        "mov x19, x0\n"
        "ldr x17, [x16, #0x28]\n"
        "str x17, [sp, #-16]!\n"
        "add x16, x16, #0x80\n"
        "mov w17, #-1\n"
        "ldaddl w17, wzr, [x16]\n"
        "ldr x16, [sp], #16\n"
        "br x16\n");
static int32_t
h_mbar(uint32_t display, uint32_t *height)
{
	int32_t r = 0;
	uint32_t t;
	dispatch_group_enter(mkd_calls());
	__atomic_add_fetch(&tr.mb_hits, 1u, __ATOMIC_RELAXED);
	if (__atomic_load_n(&tr.active, __ATOMIC_ACQUIRE) &&
	    (t = __atomic_load_n(&tr.cur_top, __ATOMIC_ACQUIRE)) > 0) {
		if (height)
			*height = t;
	} else if (tr.orig_mbar)
		r = tr.orig_mbar(display, height);
	dispatch_group_leave(mkd_calls());
	return r;
}
static int32_t
h_ah(uint32_t cid, uint8_t *enabled)
{
	int32_t r = 0;
	dispatch_group_enter(mkd_calls());
	__atomic_add_fetch(&tr.ah_hits, 1u, __ATOMIC_RELAXED);
	if (__atomic_load_n(&tr.active, __ATOMIC_ACQUIRE)) {
		if (enabled)
			*enabled = __atomic_load_n(&tr.cur_top,
			                           __ATOMIC_ACQUIRE) == 0 ?
			                   1u :
			                   0u;
	} else if (tr.orig_ah)
		r = tr.orig_ah(cid, enabled);
	dispatch_group_leave(mkd_calls());
	return r;
}
static int
parse_u32(const char **sp, uint32_t max, uint32_t *out)
{
	const char *p = *sp;
	uint32_t v = 0;
	if (*p < '0' || *p > '9')
		return 0;
	while (*p >= '0' && *p <= '9')
		if ((v = v * 10u + (uint32_t)(*p++ - '0')) > max)
			return 0;
	*sp = p;
	*out = v;
	return 1;
}
int
mkd_tiling_reserve_parse(const char *arg, uint32_t *top, uint32_t *bottom,
                          int *no_dock)
{
	const char *p = arg;
	uint32_t t, b, nd = 0;
	if (!arg || !top || !bottom || !no_dock ||
	    !parse_u32(&p, MAX_RESERVE, &t) || *p++ != ' ' ||
	    !parse_u32(&p, MAX_RESERVE, &b))
		return 0;
	if (*p == ' ' && (p++, !parse_u32(&p, 1u, &nd)))
		return 0;
	if (*p != '\0')
		return 0;
	*top = t;
	*bottom = b;
	*no_dock = (int)nd;
	return 1;
}
int
mkd_tiling_reserve_admit(const uint32_t *text, size_t count,
                         struct mkd_tiling_sites *out)
{
	struct mkd_arm64_pat bpats[6];
	const uint32_t *found[6];
	size_t pos[6], i;
	if (!text || !count || !out)
		return 0;
	for (i = 0; i < 6; i++)
		bpats[i] = (struct mkd_arm64_pat){ pats[i].pat, NULL,
		                                   pats[i].len };
	mkd_arm64_find_batch(text, count, bpats, 6, found);
	for (i = 0; i < 6; i++) {
		if (!found[i])
			return 0;
		pos[i] = (size_t)(found[i] - text) + pats[i].delta;
	}
	if (pos[4] < 12u || text[pos[4] - 12u] != ARM64_PACIBSP)
		return 0;
	out->guard = pos[0];
	out->reconfig = pos[1];
	out->reconfig_dock = pos[2];
	out->hiding = pos[3];
	out->setdock = pos[4];
	out->dsc = pos[5];
	return 1;
}
static int
any_patched(void)
{
	int i;
	for (i = 0; i < 6; i++)
		if (__atomic_load_n(&tr.patched[i], __ATOMIC_ACQUIRE))
			return 1;
	return 0;
}
static inline void
tb_store(double v)
{
	uint64_t bits;
	memcpy(&bits, &v, sizeof(bits));
	__atomic_store_n((uint64_t *)(void *)&tr.tb, bits, __ATOMIC_RELEASE);
}

static inline double
tb_load(void)
{
	uint64_t bits = __atomic_load_n((const uint64_t *)(const void *)&tr.tb,
	                                __ATOMIC_ACQUIRE);
	double v;
	memcpy(&v, &bits, sizeof(v));
	return v;
}

void
mkd_tiling_reserve_restore(void)
{
	uint8_t real_ah = 0;
	int ke = 0, i, stuck = 0, tries;
	__atomic_store_n(&tr.active, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&tr.cur_top, 0, __ATOMIC_RELEASE);
	tb_store(0.0);
	__atomic_store_n(&tr.nd, 0u, __ATOMIC_RELEASE);
	for (i = 5; i >= 0; i--)
		if (__atomic_load_n(&tr.patched[i], __ATOMIC_ACQUIRE) &&
		    tr.p[i]) {
			if (!mkd_code_page_patch(
				    tr.p[i], pats[i].pat + pats[i].delta,
				    (i == 0 || i == 5) ? 1 : 4, &ke))
				__atomic_store_n(&tr.patched[i], 0,
				                 __ATOMIC_RELEASE);
			else
				stuck = 1;
		}
	if (tr.ah_slot && tr.ah_saved) {
		if (!import_page_write(tr.ah_slot, tr.ah_saved)) {
			tr.ah_slot = NULL;
			tr.ah_saved = NULL;
		} else {
			stuck = 1;
		}
	}
	if (tr.mbar_slot && tr.mbar_saved) {
		if (!import_page_write(tr.mbar_slot, tr.mbar_saved)) {
			tr.mbar_slot = NULL;
			tr.mbar_saved = NULL;
		} else {
			stuck = 1;
		}
	}
	if (tr.dc && tr.dk_saved && tr.sdi_entry) {
		setdock_fn fn = (setdock_fn)ptrauth_sign_unauthenticated(
			(void *)tr.sdi_entry, ptrauth_key_function_pointer, 0);
		memcpy((char *)tr.dc + 0x50, &tr.dk_did, sizeof(tr.dk_did));
		memcpy((char *)tr.dc + 0x58, &tr.dk_cur, sizeof(tr.dk_cur));
		memcpy((char *)tr.dc + 0x60, &tr.dk_max, sizeof(tr.dk_max));
		*((uint8_t *)tr.dc + 0x68) = (uint8_t)tr.dk_ori;
		fn(tr.dc, tr.dk_ori, tr.dk_did, tr.dk_cur, tr.dk_max);
	}
	if (tr.dc && tr.orig_ah && tr.main_cid &&
	    tr.orig_ah(tr.main_cid(), &real_ah) == 0) {
		uint8_t *flag = (uint8_t *)tr.dc + 0x69;
		if (*flag == (real_ah != 0))
			*flag ^= 1u;
	}
	if (stuck)
		return;
	for (tries = 0;
	     __atomic_load_n(&tr.inflight, __ATOMIC_ACQUIRE) && tries < 264;
	     tries++)
		tries < 64 ? (void)sched_yield() : (void)usleep(1000);
	if (__atomic_load_n(&tr.inflight, __ATOMIC_ACQUIRE))
		return;
	memset(&tr, 0, sizeof(tr));
}
int
mkd_tiling_reserve_apply(uint32_t top, uint32_t bottom, int no_dock)
{
	static const void *const stubs[4] = { mkd_tr_reconfig,
	                                      mkd_tr_reconfig_dock,
	                                      mkd_tr_hiding,
	                                      mkd_tr_setdock };
	struct mkd_tiling_sites sites;
	const uint32_t *txt = NULL;
	size_t cnt = 0;
	void *sym_mbar, *sym_ah, *sym_cid;
	uint32_t *words, jw[4], w;
	size_t offs[6], i;
	int ke = 0;
	if (!top && !bottom && !no_dock) {
		mkd_tiling_reserve_restore();
		return 1;
	}
	if (tr.active) {
		__atomic_store_n(&tr.nd, no_dock ? 1u : 0u, __ATOMIC_RELEASE);
		__atomic_store_n(&tr.cur_top, top, __ATOMIC_RELEASE);
		tb_store((double)bottom);
		return 1;
	}
	if (!mkd_main_image_text(wm_path, &txt, &cnt) ||
	    !mkd_tiling_reserve_admit((words = (uint32_t *)(uintptr_t)txt),
	                              cnt, &sites))
		return 0;
	sym_mbar = dlsym(RTLD_DEFAULT, "SLSGetDisplayMenubarHeight");
	sym_ah = dlsym(RTLD_DEFAULT, "CGSGetMenuBarAutohideEnabled");
	sym_cid = dlsym(RTLD_DEFAULT, "CGSMainConnectionID");
	if (!sym_mbar || !sym_ah || !sym_cid ||
	    !(tr.mbar_slot = import_page_find_slot(sym_mbar)) ||
	    !(tr.ah_slot = import_page_find_slot(sym_ah))) {
		tr.mbar_slot = tr.ah_slot = NULL;
		return 0;
	}
	tr.orig_mbar = (mbar_height_fn)sym_mbar;
	tr.orig_ah = (autohide_fn)sym_ah;
	tr.main_cid = (main_cid_fn)sym_cid;
	offs[0] = sites.guard;
	offs[1] = sites.reconfig;
	offs[2] = sites.reconfig_dock;
	offs[3] = sites.hiding;
	offs[4] = sites.setdock;
	offs[5] = sites.dsc;
	for (i = 0; i < 6; i++)
		tr.p[i] = words + offs[i];
	tr.sdi_entry = tr.p[4] - 12;
	__atomic_store_n(&tr.cur_top, top, __ATOMIC_RELEASE);
	__atomic_store_n(&tr.nd, no_dock ? 1u : 0u, __ATOMIC_RELEASE);
	tb_store((double)bottom);
	for (i = 0; i < 4; i++)
		tr.ret[i] = tr.p[i + 1] + 4;
	if (import_page_redirect(tr.mbar_slot, (void *)h_mbar,
	                         &tr.mbar_saved) ||
	    import_page_redirect(tr.ah_slot, (void *)h_ah, &tr.ah_saved))
		goto fail;
	w = ARM64_NOP;
	if (mkd_code_page_patch(tr.p[0], &w, 1, &ke))
		goto fail;
	__atomic_store_n(&tr.patched[0], 1, __ATOMIC_RELEASE);
	for (i = 0; i < 4; i++) {
		mkd_code_jump_words(jw, stubs[i]);
		if (mkd_code_page_patch(tr.p[i + 1], jw, 4, &ke))
			goto fail;
		__atomic_store_n(&tr.patched[i + 1], 1, __ATOMIC_RELEASE);
	}
	w = ARM64_MOV_W3_1;
	if (mkd_code_page_patch(tr.p[5], &w, 1, &ke))
		goto fail;
	__atomic_store_n(&tr.patched[5], 1, __ATOMIC_RELEASE);
	__atomic_store_n(&tr.active, 1, __ATOMIC_RELEASE);
	return 1;
fail:
	return mkd_tiling_reserve_restore(), 0;
}
int
mkd_tiling_reserve_active(void)
{
	return __atomic_load_n(&tr.active, __ATOMIC_ACQUIRE) ||
	       __atomic_load_n(&tr.inflight, __ATOMIC_ACQUIRE) != 0 ||
	       tr.ah_slot != NULL || tr.mbar_slot != NULL || any_patched();
}
size_t
mkd_tiling_reserve_status(char *buf, size_t len)
{
	int n;
	if (!buf || !len)
		return 0;
	n = snprintf(buf, len,
	             "tiling=%d top=%u bottom=%.0f no_dock=%u "
	             "hits=%u,%u,%u,%u,%u layout=%.1f,%.1f dock=%.1f,%.1f,%u",
	             __atomic_load_n(&tr.active, __ATOMIC_ACQUIRE) ? 1 : 0,
	             __atomic_load_n(&tr.cur_top, __ATOMIC_ACQUIRE), tb_load(),
	             __atomic_load_n(&tr.nd, __ATOMIC_ACQUIRE),
	             __atomic_load_n(&tr.mb_hits, __ATOMIC_RELAXED),
	             __atomic_load_n(&tr.ah_hits, __ATOMIC_RELAXED),
	             tr.re_hits, tr.hu_hits, tr.sd_hits, tr.last_y, tr.last_h,
	             tr.last_dcur, tr.last_dmax, tr.last_dhas);
	return n < 0 ? (buf[0] = '\0', 0u) :
	               ((size_t)n >= len ? len - 1 : (size_t)n);
}
