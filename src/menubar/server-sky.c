/* SkyLight hooks, output retirement and drag exclusion inside WindowServer. */
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <math.h>
#include <notify.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../color.h"
#include "../inject/calls.h"
#include "arm64-match.h"
#include "code-page.h"
#include "image-uuid.h"
#include "reveal-state.h"
#include "server-popup.h"
#include "server-sky.h"
#include "skylight-build.h"
#define F MKD_A64_EXACT
#define B MKD_A64_BRANCH
#define C MKD_A64_CBZ
#define A MKD_A64_ADRP
#define L MKD_A64_LDR64
#define D MKD_A64_ADD
#define SFN(p) mkd_code_sign_fn(p)
#define FAIL(e, m) ((e) ? (*(e) = (m)) : 0, 0)
#define EF(x) ((e = (x)) && !first ? (first = e) : 0)
#define R4(r) (r).origin.x, (r).origin.y, (r).size.width, (r).size.height
#define PW(t, w)                                               \
        (mkd_server_patch_clear(),                            \
         mkd_server_patch((t), (const uint32_t[]){ (w) }, 1), \
         mkd_server_patch_error())
#define INTXT(p) ((CU32 *)(p) >= stxt && (CU32 *)(p) < stxt + scnt)
#define WC(r, o, p)                                             \
        for ((p) = (r) ? *(r) : 0, wi = 0; (p) && wi < 3; wi++) \
        memcpy(&((p)), (const char *)((p)) + ((o)[wi]), sizeof((p)))
#define RWALK(w, e) (!(*(w) = SFN(fpat(5, 0, 0, &(e)))))
#define OG(t, e)                                              \
        ((t = gate_site(3, 3, 0x39460108u, 0x52800028u, e)) ? \
                 (*t == 0x52800028u) :                        \
                 -1)
#define EQ(s) (!strcmp(cmd, (s)))
#define ER(m) return *err = (m), 1
typedef uint32_t U32;
typedef const uint32_t CU32;
typedef void (*Walk)(void (^)(void *));
struct Resume {
	const CGRect *rect;
	uintptr_t epilogue;
};
struct CompLit {
	void *hdr[4];
	uint64_t mode;
	CGRect bar;
	double travel;
	void *space;
};
struct RevEnt {
	struct RevEnt *next;
	void *space;
	double amount;
};
static CU32 P[] = {
	0xf9402c13, 0xb4000013, 0xaa0103f5, 0x4ea01c0c, 0xaa0003f4, 0x94000000,
	0x4ea01c0b, 0xaa1403e0, 0x94000000, 0xf9402e88, 0xb4000008, 0xf944b115,
	0xaa1403e0, 0x94000000, 0x39402ec8, 0x12000108, 0x3902ca88, 0x39402ac8,
	0x12000108, 0x3902c688, 0x39403ac8, 0x12000108, 0x3902c288, 0xf10022bf,
	0x54000060, 0xaa1403e0, 0x94000000, 0xf9400308, 0xf9401108, 0xf9404908,
	0,          0x36000068, 0xd2800016, 0x14000000, 0,          0xd101c3ff,
	0xa9054ff4, 0xa9067bfd, 0x910183fd, 0x90000008, 0xf9400108, 0xf9400108,
	0xf81e83a8, 0x90000008, 0xf9400108, 0xb4000008, 0xf9401102, 0xd503237f,
	0xd10303ff, 0x6d0823e9, 0xa90957f6, 0xa90a4ff4, 0xa90b7bfd, 0x9102c3fd,
	0xaa0003f4, 0x90000008, 0xf9400108, 0xb40000a8, 0xf9401108, 0xb4000068,
	0xf9406d02, 0x14000002, 0xd2800002, 0x394e0048, 0x7100051f, 0x54000281,
	0xd503237f, 0xa9bf7bfd, 0x910003fd, 0x390e005f, 0xd503237f, 0x6dbc2beb,
	0x6d0123e9, 0xa9024ff4, 0xa9037bfd, 0x9100c3fd, 0x4ea31c68, 0x4ea21c49,
	0x4ea11c2a, 0x4ea01c0b, 0x94000000, 0xaa0003f3, 0x94000000, 0x94000000,
	0x90000008, 0x91000108, 0x6d00290b, 0x6d012109, 0xb4000088, 0xf9401108,
	0xb4000048, 0xf9406d08, 0x3945f109, 0x7100053f, 0x54000081, 0x1e6e1000,
	0x1e60286b, 0x3942dea8, 0x34000168, 0x3902debf, 0x90000000, 0x91000000,
	0x90000010, 0x91000210, 0xdac123f0, 0xaa1003e1, 0xaa1503e2, 0x94000000,
	0xf94066a0, 0xb4000100, 0xf9400010, 0xaa0003f1, 0xf2ea8151, 0xdac11a30,
	0xf8408e08, 0xf2f56850, 0xd73f0910, 0xf90066b7, 0x910143e1, 0xaa1403e0,
	0x94000000, 0xb9420af4, 0xa9402269, 0xcb090115, 0x910012a1, 0xaa1303e0,
	0x94000000, 0xf9400ff6, 0xb4000248, 0xb9420913, 0xf9400fe0, 0xb4000000,
	0x94000000, 0xb4000048, 0x3944ad08, 0x12000108, 0x39009028, 0xb900203f,
	0xad420101, 0x0e616821, 0x4e616801, 0x3c824021, 0xb9406109, 0xb9003429,
	0xb9406508, 0xb9003828, 0xb900203f, 0x6d420400, 0x0e617800, 0x0e617821,
	0xfd401802, 0xad020500, 0xfd003102, 0xb900203f, 0x36180168, 0x2a1503e2,
	0x6f00e400, 0xaa1403e0, 0xaa1303e1, 0x52800003, 0x52800004, 0xd2800005,
	0x52800006, 0x94000000, 0x94000000, 0xf9407808, 0xb9400509, 0x11000529,
	0xb9000509, 0xb9400509, 0x35000069, 0x52800029, 0xb9000509, 0xf9400270,
	0xaa1303f1, 0xf2f01d91, 0xaa1303e0, 0x94000000, 0xb4000060, 0xb9402816,
	0x14000002, 0x52800016, 0xaa1303e0, 0xaa1303e0, 0x94000000, 0xb4000080,
	0x6d40a408, 0x6d41ac0a, 0xb9402816, 0xb4000120, 0xd503237f, 0xa9bf7bfd,
	0x910003fd, 0x94000006, 0xb4000040, 0xb9402800, 0xa8c17bfd, 0xd50323ff,
	0xd65f03c0, 0,          0xd10643ff, 0xa91467fa, 0xa9155ff8, 0xa91657f6,
	0xa9174ff4, 0xa9187bfd, 0x910603fd, 0xaa0103f4
};
static CU32 PRO_PREP[10] = { 0xd503237f, 0x6db923e9, 0xa9016ffc, 0xa90267fa,
                             0xa9035ff8, 0xa90457f6, 0xa9054ff4, 0xa9067bfd,
                             0x910183fd, 0xd10683ff };
static CU32 VIS_TAIL[7] = { 0xf9401129, 0xf9406d29, 0xf9412129, 0xfd404280,
                            0xfd407121, 0x1e612000, 0x1e614c00 };
static CU32 VIS_RP[2] = { 0x39009268, 0xb900227f };
static CU32 DRAG_ORIG[4] = { 0x4ea01c0a, 0x4ea11c29, 0x4ea21c48, 0xf9422ea8 };
static CU32 M[] = { F, C, F, F, F, B, F, F, B, F, C, F, F, B, F, F, F, F, F, F,
                    F, F, F, F, F, F, B, L, F, F, 0, F, F, B, 0, F, F, F, F, A,
                    L, F, F, A, L, C, F, A, L, F, F, F, F, F, F, F, F, F, F, F,
                    F, F, F, F, F, F, F, F, F, F, F, F, B, F, B, B, A, D, F, F,
                    F, F, F, A, D, A, D, F, F, F, B, F, F, F, F, F, F, F, F, F,
                    F, F, F, B, 0, F, F, F, F, B, F, C, 0, F, C, B, F, F, 0, F,
                    F, 0, 0, 0, 0, F, F, F, F, F, 0, 0, 0, 0, F, F, F, F, 0, 0,
                    0, 0, F, F, F, F, B, B, F, F, F, F, F, F, F, F, F, F, F, F,
                    B, F, 0, F, F, F, F, B, F, F, F, 0, F, F, F, F, F, F, 0, F,
                    F, F, 0, F, F, F, F, F, F, F, F };
static const int16_t PO[] = { 0,   9,   14,  27,  34,  47,  55,  70,
                              88,  97,  118, 121, 128, 133, 138, 147,
                              154, 164, 176, 183, 189, 199 },
		     PL[] = { 9, 5, 13, 7, 13, 8,  15, 18, 9, 21, 3,
		              7, 5, 5,  9, 7,  10, 12, 7,  6, 10, 9 },
		     MO[] = { 0,   9,   14,  27,  34,  -1,  47,  62,
		              -1,  80,  101, 104, 111, 116, 121, 130,
		              137, 147, 159, 166, 172, 182 };
static const char *PE[] = {
	"SkyLight companion reposition does not match",
	"SkyLight menu-bar visibility does not match",
	"SkyLight menu-bar status routine does not match",
	"SkyLight output decision does not match",
	"SkyLight menu capture resolver does not match",
	"SkyLight managed-menu-Space iterator not matched",
	"SkyLight menu-bar rebuild entry not matched",
	"SkyLight tracking writer not uniquely matched",
	"SkyLight drag rectangle site not found",
	"SkyLight menu context teardown does not match",
	"SkyLight companion walk call mismatch",
	"SkyLight display menu height encoder does not match",
	"SkyLight display menu height getter does not match",
	"SkyLight menu bar autohide getter does not match",
	"SkyLight dock rect getter does not match",
	"SkyLight dock rect setter does not match",
	"SkyLight broadcast notification poster missing",
	"SkyLight display set changed seed does not match",
	"SkyLight menu-bar bounds site 1 does not match",
	"SkyLight menu-bar bounds site 2 does not match",
	"SkyLight managed menu space bar height does not match",
	"SkyLight menu-bar intersections helper does not match"
};
typedef char chk_p[sizeof(P) == 832 && sizeof(M) == 764 &&
                                   sizeof(PO) / sizeof(*PO) == 22 &&
                                   sizeof(PL) / sizeof(*PL) == 22 &&
                                   sizeof(MO) / sizeof(*MO) == 22 &&
                                   sizeof(PE) / sizeof(*PE) == 22 &&
                                   offsetof(struct CompLit, space) == 0x50 ?
                           1 :
                           -1];
struct DkRect {
	double r[4];
	uint32_t reason, orient;
};
struct WaBcast {
	float r[4];
	uint32_t reason, orient;
};
struct WaSite {
	uint8_t pat, off, res, is_jmp;
	U32 base;
	void (*fn)(void);
	uintptr_t *resume;
};
static CU32 *stxt, *vrep, *vsp, *pat_cache[22];
static pthread_mutex_t fpat_mu = PTHREAD_MUTEX_INITIALIZER;
static U32 *vtgt, *dsite, vsav[4], csav[4], asav[4], *wa_ptr[9];
static size_t scnt, coff[3];
static int sres, sadm, pat_cached, csav_ok, asav_ok, tr_on, wa_on, dk_saved,
	wa_top, wa_bot, wa_sw, wa_sh;
static uint32_t wa_did = 1u;
static double cbarh, (*c_h)(void *);
static CGRect (*c_b)(void *), (*c_wb)(void *);
static float (*c_o)(void *);
static int (*c_s)(void *), (*v_stat)(void *);
static void (*c_w)(void *, void (^)(void *, void *)),
	(*c_inv)(struct CompLit *, void *, void *), **csess, **vsess,
	**wa_sess, *(*wa_camgr)(void), *(*wa_dset)(void *),
	(*wa_post)(uint32_t, const void *, unsigned long, int, double, int,
	           const uint32_t *, int);
static unsigned cpl, cmv, cent, cnull, trn, vans, vvis;
static unsigned long rpost, rfail;
static struct RevEnt *rhead;
static char *tr[1024], rmsg[128];
static struct mkd_menu_context_ops ctx_ops;
static struct mkd_menu_status st_st, *st_hk;
static struct Resume cp_res;
__attribute__((visibility("hidden"))) char mkd_server_pmsg[128];
__attribute__((used, visibility("hidden"))) uintptr_t s_vo, s_vr, s_mr, s_dr,
	s_gdr, s_sdr, s_bnr;
__attribute__((used, visibility("hidden"))) double s_dh;
__attribute__((used, visibility("hidden"))) unsigned long s_dc;
__attribute__((used, visibility("hidden"))) struct WaBcast s_wa_bc
	__attribute__((aligned(16)));
__attribute__((used, visibility("hidden"))) struct DkRect s_dk_rect
	__attribute__((aligned(16)));
extern void s_cs(void), s_vs(void), s_ms(void), s_de(void), s_gd(void),
	s_sd(void), s_bn(void);
static const struct WaSite wa_sites[9] = {
	{ 15, 0, 6, 1, 0, s_sd, &s_sdr },   { 14, 0, 8, 1, 0, s_gd, &s_gdr },
	{ 16, 1, 4, 1, 0, s_bn, &s_bnr },   { 11, 0, 0, 0, 0x52800014u, 0, 0 },
	{ 12, 1, 0, 0, 0x52800013u, 0, 0 }, { 13, 2, 0, 0, 0, 0, 0 },
	{ 18, 3, 0, 0, 0x52800016u, 0, 0 }, { 19, 5, 0, 0, 0x52800016u, 0, 0 },
	{ 20, 6, 0, 0, 0x52800000u, 0, 0 }
};
static void
tr_add(const char *fmt, ...)
{
	char b[256];
	va_list a;
	if (!tr_on || trn == 1024)
		return;
	va_start(a, fmt);
	vsnprintf(b, 256, fmt, a);
	va_end(a);
	if ((tr[trn] = strdup(b)))
		trn++;
}
__attribute__((visibility("hidden"))) void
mkd_sky_rhead_clear(void)
{
	struct RevEnt *e;
	while ((e = rhead)) {
		rhead = e->next;
		free(e);
	}
}
__attribute__((visibility("hidden"))) void
mkd_sky_rhead_prune(void *const *live, size_t cnt)
{
	struct RevEnt **pp = &rhead, *e;
	size_t i;
	while ((e = *pp)) {
		for (i = 0; i < cnt && live[i] != e->space; i++)
			;
		i == cnt ? (*pp = e->next, free(e)) : (void)(pp = &e->next);
	}
}
__attribute__((visibility("hidden"))) int
mkd_sky_rhead_get(void *sp, double *amt)
{
	struct RevEnt *e;
	for (e = rhead; e; e = e->next)
		if (e->space == sp)
			return amt ? (*amt = e->amount, 1) : 1;
	return 0;
}
__attribute__((visibility("hidden"))) size_t
mkd_sky_rhead_len(void)
{
	struct RevEnt *e = rhead;
	size_t n = 0;
	for (; e; e = e->next, n++)
		;
	return n;
}
__attribute__((visibility("hidden"))) void
mkd_sky_test_bind(double (*h)(void *), CGRect (*b)(void *),
                   float (*o)(void *), int (*s)(void *),
                   void (*w)(void *, void (^)(void *, void *)), void **vs,
                   void **cs)
{
	c_h = h;
	c_b = b;
	c_o = o;
	c_s = s;
	c_w = w;
	v_stat = s;
	vsess = vs;
	csess = cs;
	rpost = rfail = 0;
}
__attribute__((visibility("hidden"))) unsigned long
mkd_sky_rpost(void)
{
	return rpost;
}
static void
clear_traces(int both)
{
	while (trn) {
		free(tr[--trn]);
		tr[trn] = 0;
	}
	if (both)
		mkd_sky_rhead_clear();
}
static unsigned
count_ptr(Walk walk, size_t off)
{
	__block unsigned n = 0;
	walk(^(void *s) {
	  void *p;
	  if (s)
		  memcpy(&p, (const char *)s + off, sizeof(p)), n += p != 0;
	});
	return n;
}
unsigned
mkd_menu_context_count(Walk walk)
{
	return count_ptr(walk, 0xc8);
}
int
mkd_menu_context_clear_ops(void *sp, const struct mkd_menu_context_ops *ops)
{
	unsigned char *b = sp;
	void *c, *o, **vt;
	void (*dt)(void *);
	if (!sp || !ops || !ops->queue || !ops->debounce || !ops->deschedule ||
	    b[0xb3] ||
	    (memcpy(&o, (const char *)b + 0x58, sizeof(o)),
	     memcpy(&c, (const char *)b + 0xc8, sizeof(c)), o || !c))
		return 0;
	if (b[0xb7]) {
		b[0xb7] = 0;
		ops->deschedule(ops->queue, ops->debounce, sp);
	}
	vt = ptrauth_auth_data(*(void **)c,
	                       ptrauth_key_process_independent_data,
	                       ptrauth_blend_discriminator(c, 0x540a));
	dt = (void (*)(void *))ptrauth_auth_function(
		vt[1], ptrauth_key_function_pointer,
		ptrauth_blend_discriminator(&vt[1], 0xab42));
	dt(c);
	c = 0;
	memcpy(b + 0xc8, &c, sizeof(c));
	return 1;
}
static void
fpat_populate(void)
{
	struct mkd_arm64_pat pats[22];
	int k;

	for (k = 0; k < 22; k++) {
		pats[k].words = P + PO[k];
		pats[k].masks = MO[k] < 0 ? NULL : M + MO[k];
		pats[k].len = (size_t)PL[k];
	}
	mkd_arm64_find_batch(stxt, scnt, pats, 22, pat_cache);
}
static CU32 *
fpat(int id, CU32 *base, size_t cnt, const char **err)
{
	CU32 *r;
	void *sym;
	const void *raw;

	if (base)
		return (r = mkd_arm64_find_unique(base, cnt, P + PO[id],
		                                  MO[id] < 0 ? 0 : M + MO[id],
		                                  PL[id])) ?
		               r :
		               (FAIL(err, PE[id]), (CU32 *)0);
	pthread_mutex_lock(&fpat_mu);
	if (__atomic_load_n(&sres, __ATOMIC_ACQUIRE))
		goto ready;
	sym = dlsym(RTLD_DEFAULT, "SLSGetDisplayMenubarHeight");
	raw = sym ? ptrauth_strip(sym, ptrauth_key_function_pointer) : 0;
	if (mkd_skylight_build(raw) &&
	    mkd_image_text_for_symbol(raw, NULL, &stxt, &scnt))
		sadm = 1;
	__atomic_store_n(&sres, 1, __ATOMIC_RELEASE);
ready:
	if (!sadm) {
		pthread_mutex_unlock(&fpat_mu);
		return FAIL(err, "SkyLight image is not admitted"), (CU32 *)0;
	}
	if (!pat_cached) {
		fpat_populate();
		pat_cached = 1;
	}
	r = pat_cache[id];
	pthread_mutex_unlock(&fpat_mu);
	return r ? r : (FAIL(err, PE[id]), (CU32 *)0);
}
void
mkd_sky_prewarm(void)
{
	const char *ign = 0;
	(void)fpat(5, 0, 0, &ign);
}
int
mkd_sky_text(CU32 **start, size_t *count, const char **err)
{
	const char *ign = 0;
	if (!__atomic_load_n(&sres, __ATOMIC_ACQUIRE))
		(void)fpat(5, 0, 0, &ign);
	if (!sadm)
		return FAIL(err, "SkyLight image is not admitted");
	if (start)
		*start = stxt;
	if (count)
		*count = scnt;
	return 1;
}
Walk
mkd_sky_space_walk(const char **err)
{
	CU32 *m = fpat(5, 0, 0, err);
	return m ? (Walk)SFN(m) : 0;
}
void (*mkd_sky_rebuild_entry(const char **err))(void)
{
	CU32 *m = fpat(6, 0, 0, err);
	return m ? (void (*)(void))SFN(m) : 0;
}
void
mkd_server_patch(U32 *tgt, CU32 *w, size_t n)
{
	const char *e;
	int c = 0;
	if (!mkd_server_pmsg[0] && (e = mkd_code_page_patch(tgt, w, n, &c)))
		c ? snprintf(mkd_server_pmsg, 128, "%s: %d", e, c) :
		    snprintf(mkd_server_pmsg, 128, "%s", e);
}
void
mkd_server_restore_patch(U32 *tgt, CU32 *w, size_t n)
{
	const char *e;
	int c = 0;
	if ((e = mkd_code_page_patch(tgt, w, n, &c)) && !mkd_server_pmsg[0])
		c ? snprintf(mkd_server_pmsg, 128, "%s: %d", e, c) :
		    snprintf(mkd_server_pmsg, 128, "%s", e);
}
static double
canon_reveal(double r, int stat)
{
	static const size_t off[3] = { 0x20, 0xd8, 0x240 };
	unsigned char *ch;
	double lim;
	int wi;
	if (!stat)
		return r;
	WC(vsess, off, ch);
	if (!ch)
		return 0.0;
	memcpy(&lim, (const char *)ch + 0xe0, sizeof(lim));
	return r < lim ? r : lim;
}
__attribute__((used, visibility("hidden"))) struct Resume
s_cp(void *sp, void *out_t, double reveal)
{
	static const size_t def[3] = { 0x20, 0xe0, 0x290 };
	static const char f1[] =
		"space=%p type=%d ctx=%d reveal=%.3f tgt=%.3f f134=%d "
		"f135=%d compH=%.1f travel=%.1f";
	static const char f2[] =
		"  win=%llu {%.0f,%.0f,%.0f,%.0f} -> {%.0f,%.0f,%.0f,%.0f}";
	struct CompLit lit = { 0 }, *cap = &lit;
	unsigned char *b = sp, *ch;
	struct RevEnt **pp, *e = NULL;
	double a = 0, ht, tgt;
	void *ctx;
	size_t rlen = 0;
	int ty, wi, stat;

	dispatch_group_enter(mkd_calls());
	if ((void)out_t, (void)reveal, cent++, !sp) {
		cnull++;
		dispatch_group_leave(mkd_calls());
		return cp_res;
	}
	if (memcpy(&a, (const char *)b + 0x80, sizeof(a)),
	    !(a >= 0 && a <= 1)) {
		dispatch_group_leave(mkd_calls());
		return cp_res;
	}
	ht = c_h(sp);
	lit.bar = c_b(sp);
	lit.space = sp;
	cpl++;
	if (cbarh == 0 || cbarh > lit.bar.size.height)
		lit.bar.size.height = cbarh;
	stat = c_s(sp);
	a = canon_reveal(a, stat);
	lit.travel =
		mkd_reveal_travel(a, lit.bar.size.height, ht, c_o(sp), stat);
	WC(csess, coff[0] ? coff : def, ch);
	if (ch)
		memcpy(&lit.mode, (const char *)ch + 0x10, sizeof(lit.mode));
	if (tr_on && trn < 1024) {
		memcpy(&ty, (const char *)b + 8, sizeof(ty));
		memcpy(&tgt, (const char *)b + 0x88, sizeof(tgt));
		memcpy(&ctx, (const char *)b + 0xc8, sizeof(ctx));
		tr_add(f1, sp, ty, ctx != 0, a, tgt, b[0x134], b[0x135], ht,
		       lit.travel);
	}
	c_w(sp, ^(void *ms, void *w) {
	  CGRect bf, af;
	  int t = (cmv++, tr_on && trn < 1024);
	  if (t)
		  bf = c_wb(w);
	  c_inv(cap, ms, w);
	  if (t)
		  af = c_wb(w),
		  tr_add(f2, (unsigned long long)((uintptr_t)w & 0xffffff),
			 R4(bf), R4(af));
	});
	for (pp = &rhead; *pp; pp = &(*pp)->next, rlen++) {
		if ((*pp)->space == sp) {
			e = *pp;
			if (pp != &rhead) {
				*pp = e->next;
				e->next = rhead;
				rhead = e;
			}
			break;
		}
	}
	if (!e || e->amount != a) {
		if (notify_post("org.makde.panel.reveal")) {
			rfail++;
		} else {
			rpost++;
			if (!e) {
				if (rlen >= 64) {
					for (pp = &rhead; *pp && (*pp)->next;
					     pp = &(*pp)->next)
						;
					if (*pp) {
						e = *pp;
						*pp = NULL;
					}
				} else {
					e = malloc(sizeof(*e));
				}
				if (e) {
					e->space = sp;
					e->next = rhead;
					rhead = e;
				}
			}
			if (e)
				e->amount = a;
		}
	}
	dispatch_group_leave(mkd_calls());
	return cp_res;
}
__attribute__((used, visibility("hidden"))) int
s_va(uint8_t *sp)
{
	double r;
	int sh;
	dispatch_group_enter(mkd_calls());
	vans++;
	memcpy(&r, (const char *)sp + 0x80, sizeof(r));
	r = canon_reveal(r, v_stat(sp));
	sh = r > 0;
	vvis += sh;
	dispatch_group_leave(mkd_calls());
	return sh;
}
__attribute__((used, visibility("hidden"))) void
s_mb(void *sp)
{
	void *o;
	dispatch_group_enter(mkd_calls());
	if (st_hk && sp && !((unsigned char *)sp)[0xb3] &&
	    (memcpy(&o, (const char *)sp + 0x58, sizeof(o)),
	     st_hk->context_ops && !o))
		st_hk->contexts +=
			mkd_menu_context_clear_ops(sp, st_hk->context_ops);
	dispatch_group_leave(mkd_calls());
}
__asm__(".macro E n\n.text\n.p2align 2\n.private_extern _s_\\n\n_s_\\n:\n.e"
        "ndm\n.macro L r,s\nadrp x16,_s_\\s@PAGE\nldr \\r,[x16,_s_\\s@PAGEO"
        "FF]\n.endm\nE cs\nbl _s_cp\nldp d8,d11,[x0]\nldp d9,d10,[x0,#16]\n"
        "br x1\nE vs\nldr x8,[x20,#0x58]\ncbz x8,1f\nldr x21,[x8,#0x960]\nm"
        "ov x0,x20\nL x16,vo\nbr x16\n1:\nmov x0,x20\nbl _s_va\nmov w8,w0\n"
        "L x16,vr\nbr x16\nE ms\nstp x29,x30,[sp,#-32]!\nmov x29,sp\nstr x1"
        "9,[sp,#16]\nmov x19,x0\nL x16,mr\nblr x16\nmov x0,x19\nbl _s_mb\nl"
        "dr x19,[sp,#16]\nldp x29,x30,[sp],#32\nret\nE de\nL x17,dc\nadd x1"
        "7,x17,#1\nstr x17,[x16,_s_dc@PAGEOFF]\nstp d4,d5,[sp,#-16]!\nL d4,"
        "dh\nfcmp d4,#0.0\nb.gt 1f\nfmov d2,xzr\nfmov d3,#-1.0\nb 2f\n1:\n"
        "fmax d3,d3,d4\n2:\nldp d4,d5,[sp],#16\nmov.16b v10,v0\nmov.16b v9,"
        "v1\nmov.16b v8,v2\nldr x8,[x21,#0x458]\nL x16,dr\nbr x16\n"
        "E gd\nadrp x16,_s_wa_bc@PAGE\nadd x16,x16,_s_wa_bc@PAGEOFF\nldr q1,"
        "[x16]\nstur q1,[x1,#0x24]\nldr d0,[x16,#0x10]\nstur d0,[x1,#0x34]\nL"
        " x16,gdr\nbr x16\n"
        "E sd\nldp d0,d1,[x0,#0x20]\nfcvtl v0.2d,v0.2s\nfcvtl v1.2d,v1.2s\nld"
        "r d2,[x0,#0x30]\nadrp x16,_s_dk_rect@PAGE\nadd x16,x16,_s_dk_rect@PA"
        "GEOFF\nldr w17,[x0,#0x28]\nlsl w17,w17,#1\ncbnz w17,1f\nldr w17,[x0,#"
        "0x2c]\nlsl w17,w17,#1\ncbnz w17,1f\nldr w17,[x0,#0x30]\ncbnz w17,1f\n"
        "ldr x17,[x16,#0x10]\nlsl x17,x17,#1\ncbnz x17,2f\nldr x17,[x16,#0x18]"
        "\nlsl x17,x17,#1\ncbnz x17,2f\nldr w17,[x16,#0x20]\ncbnz w17,2f\n1:\n"
        "stp q0,q1,[x16]\nstr d2,[x16,#0x20]\n2:\nL x16,sdr\nbr x16\n"
        "E bn\nmov w2,w21\nmovi.2d v0,#0\nmov x0,x20\nmov x1,x19\ncmp w20,#0x"
        "4b1\nb.ne 1f\nadrp x1,_s_wa_bc@PAGE\nadd x1,x1,_s_wa_bc@PAGEOFF\nmov"
        " w2,#0x18\n1:\nL x16,bnr\nbr x16\n");
static U32 *
comp_site(CU32 **ent, CU32 **epi, const char **err)
{
	CU32 *mt = fpat(0, 0, 0, err), *nb, *ep;
	if (!mt)
		return 0;
	nb = mt + 1 + mkd_arm64_sext((mt[1] >> 5) & 0x7ffffu, 19);
	ep = nb >= stxt && nb + 16 <= stxt + scnt ?
	             mkd_arm64_branch_target(nb + 4) :
	             0;
	if (!ep || ep <= nb + 16 || ep >= stxt + scnt) {
		FAIL(err, "SkyLight companion null block invalid");
		return (U32 *)0;
	}
	return ent ? (*ent = mt) : 0, epi ? (*epi = ep) : 0, (U32 *)nb;
}
static U32 *
vis_site(const char **err)
{
	CU32 *mt, *rp, *sp;
	void **ss;
	if (vtgt || !(mt = fpat(1, 0, 0, err)))
		return vtgt;
	if ((size_t)(mt - stxt) + 16 > scnt || (mt[5] & C) != 0x34000000u ||
	    memcmp(mt + 9, VIS_TAIL, 28)) {
		FAIL(err, PE[1]);
		return (U32 *)0;
	}
	rp = mt + 1 + mkd_arm64_sext((mt[1] >> 5) & 0x7ffffu, 19);
	sp = mkd_arm64_branch_target(mt + 4);
	ss = (void **)mkd_arm64_adrp_ldr64(mt + 7);
	if (rp < stxt || (size_t)(rp - stxt) + 2 > scnt ||
	    memcmp(rp, VIS_RP, 8) || !sp || !ss) {
		FAIL(err, "SkyLight visibility targets differ");
		return (U32 *)0;
	}
	memcpy(vsav, mt, 16);
	vrep = rp;
	vsp = sp;
	vsess = ss;
	return vtgt = (U32 *)mt;
}
int
mkd_menu_status_hook_owns(CU32 *s)
{
	return mkd_code_jumps_to(s, (const void *)s_ms);
}
const char *
mkd_menu_status_hook(U32 *site, CU32 orig[4], struct mkd_menu_status *st,
                      MkdServerPatch patch)
{
	U32 w[4];
	const char *err;
	void *page;
	if (!s_mr) {
		if ((err = mkd_code_continuation_err(
			     orig, (uintptr_t)(site + 4), &page, "SkyLight")))
			return err;
		s_mr = (uintptr_t)page;
	}
	st_hk = st;
	mkd_code_jump_words(w, (const void *)s_ms);
	patch(site, w, 4);
	return (const char *)0;
}
static U32 *
assign_site(const char **err)
{
	CU32 *mt = fpat(2, 0, 0, err),
	     *t = mt ? mkd_arm64_branch_target(mt + 12) : 0;
	if (!mt)
		return 0;
	if (!t || t < stxt || t + 4 > stxt + scnt)
		return FAIL(err, PE[2]), (U32 *)0;
	if (mkd_code_is_jump(t))
		return (U32 *)t;
	if (!mkd_arm64_prologue_ok(t, 4))
		return FAIL(err, PE[2]), (U32 *)0;
	if (!asav_ok) {
		memcpy(asav, t, sizeof(asav));
		asav_ok = 1;
	}
	return (U32 *)t;
}
static U32 *
gate_site(int id, int off, U32 nat, U32 ret, const char **err)
{
	CU32 *mt = fpat(id, 0, 0, err);
	return mt && (mt[off] == nat || mt[off] == ret) ?
	               (U32 *)(mt + off) :
	               (mt ? FAIL(err, PE[id]) : 0, (U32 *)0);
}
static const char *
rebuild_all(int seed_dark)
{
	U32 *site;
	CU32 *rmt, *prep, *ent = 0;
	Walk walk;
	void (*set_n)(void *, uint64_t), (*reb)(void);
	int (*is_dark)(void *, CGRect) = 0;
	const char *err = 0;
	__block void **sp = 0;
	__block size_t cnt = 0, cap = 0;
	__block int bad = 0;
	size_t k;
	if (RWALK(&walk, err) ||
	    !(site = gate_site(3, 3, 0x39460108u, 0x52800028u, (&err))))
		return err;
	for (k = 10;
	     k < 256 && site - k >= stxt && memcmp(site - k, PRO_PREP, 40);
	     k++)
		;
	if (k == 256 || site - k < stxt) {
		for (k = 4; k < 256 && site - k >= stxt; k++)
			if (*(site - k) == 0xd503237fu &&
			    mkd_arm64_prologue_ok(site - k, 4))
				break;
		if (k == 256 || site - k < stxt)
			return "SkyLight menu-bar rebuild preparer prologue "
			       "not found";
	}
	if (!(rmt = fpat(6, 0, 0, &err)))
		return err;
	prep = site - k;
	set_n = SFN(prep);
	reb = SFN(rmt);
	if (seed_dark) {
		CU32 *hit = 0, *end = prep + 900;
		size_t lim;
		if (end > stxt + scnt)
			end = stxt + scnt;
		lim = (size_t)(end - prep);
		for (k = 5; k < lim; k++) {
			CU32 *p = prep + k, *tgt;
			if (!mkd_arm64_bl(p - 5) ||
			    !mkd_arm64_adrp_ldr64(p - 4) ||
			    (p[-2] & 0xfffffc1fu) != 0x6d400400u ||
			    (p[-1] & 0xffe0ffffu) != 0xaa0003e0u ||
			    !(tgt = mkd_arm64_bl(p)) || !INTXT(tgt))
				continue;
			if (hit) {
				hit = 0;
				break;
			}
			hit = tgt;
		}
		if (hit)
			is_dark = SFN(hit);
		if (!c_b && comp_site(&ent, 0, 0) && ent)
			c_b = SFN(mkd_arm64_branch_target(ent + 8));
	}
	walk(^(void *s) {
	  void **g;
	  if (!s || bad)
		  return;
	  if (cnt == cap) {
		  size_t nc = cap ? cap * 2 : 8;
		  if (!(g = realloc(sp, nc * sizeof(*sp))))
			  return (void)(bad = 1);
		  sp = g, cap = nc;
	  }
	  sp[cnt++] = s;
	});
	if (bad) {
		free(sp);
		return "Out of memory collecting menu Spaces";
	}
	mkd_sky_rhead_prune(sp, cnt);
	for (k = 0; k < cnt; k++) {
		set_n(sp[k], k + 1 < cnt ? 0xc03u : 0x803u);
		if (seed_dark && is_dark && c_b) {
			unsigned char *ctx = 0;
			void *desk = 0;
			memcpy(&ctx, (const char *)sp[k] + 0xc8, sizeof(ctx));
			memcpy(&desk, (const char *)sp[k] + 0x60,
			       sizeof(desk));
			if (ctx && desk) {
				CGRect b = c_b(sp[k]);
				unsigned bit =
					is_dark(desk,
					        CGRectMake(0, 0, b.size.width,
					                   b.size.height)) !=
					0;
				if ((ctx[0x18] & 1u) != bit)
					ctx[0x18] =
						(unsigned char)((ctx[0x18] &
						                 ~3u) |
						                bit);
			}
		}
	}
	free(sp);
	reb();
	return (const char *)0;
}
static const char *
unhook_hooks(int mask, int clear_err)
{
	U32 *t;
	const char *e = 0, *first = 0;

	if (clear_err)
		mkd_server_patch_clear();
	if ((mask & 4) && (st_st.context_ops = 0,
	                   (t = assign_site(0)) && mkd_code_is_jump(t))) {
		if (asav_ok)
			mkd_server_restore_patch(t, asav, 4);
		else
			EF("SkyLight menu-bar status has no restore");
	}
	if ((mask & 2) && mkd_code_is_jump(vis_site(0))) {
		e = 0;
		if ((t = vis_site(&e)))
			mkd_server_restore_patch(t, vsav, 4);
		else
			EF(e);
	}
	if (mask & 1) {
		cbarh = 0;
		tr_on = 0;
		clear_traces(1);
		if ((t = comp_site(0, 0, 0)) && mkd_code_is_jump(t)) {
			if (csav_ok)
				mkd_server_restore_patch(t, csav, 4);
			else
				EF("SkyLight companion has no restore");
		}
	}
	return first ? first : mkd_server_patch_error();
}
static const char *
outputs_report(FILE *out)
{
	static const char f1[] =
		"Native menu contexts: %u remaining, %u released.\nPASS: "
		"native menu-bar outputs %s; %u output(s) on menu Spaces; "
		"companions placed by ";
	static const char f2[] =
		"mkd (%u entries, %u without a Space, %u placements, %u "
		"windows, bar %d pt, %lu reveal wake-ups, %lu refused)";
	static const char f3[] =
		"; status appearance (%s); visibility answered by ";
	Walk walk;
	U32 *gt;
	const char *err = 0;
	int gated = OG(gt, &err);
	if (gated < 0 || RWALK(&walk, err))
		return err;
	fprintf(out, f1, count_ptr(walk, 0xc8), st_st.contexts,
	        gated ? "retired" : "produced", count_ptr(walk, 0x58));
	mkd_code_is_jump(comp_site(0, 0, 0)) ?
		fprintf(out, f2, cent, cnull, cpl, cmv, (int)cbarh, rpost,
		        rfail) :
		fputs("Apple", out);
	fprintf(out, f3, st_st.appearance ? "dark" : "light");
	mkd_code_is_jump(vis_site(0)) ?
		fprintf(out, "mkd (%u answers, %u visible).\n", vans, vvis) :
		fputs("Apple.\n", out);
	return 0;
}
static const char *
outputs_retire(const float bg[3], double bar, FILE *out)
{
	Walk walk;
	CU32 *mt, *ds, *ent, *epi, *in;
	U32 *os, *nb, *as, *cs, *is, *vt, jw[4];
	const char *err = 0;
	uintptr_t qa, da, ss, got;
	size_t win, i;
	unsigned left, ctxs;
	int stg = 0;
	if (RWALK(&walk, err) ||
	    !(os = gate_site(3, 3, 0x39460108u, 0x52800028u, (&err))))
		return err;
	if (!INTXT(os))
		return "SkyLight output site is outside __text";
	win = (size_t)(stxt + scnt - os);
	if (!(mt = fpat(9, os, win > 512 ? 512 : win, &err)))
		return err;
	if (qa = mkd_arm64_adrp_add(mt + 3), da = mkd_arm64_adrp_add(mt + 5),
	    ds = mkd_arm64_branch_target(mt + 10),
	    !qa || !INTXT(da) || !INTXT(ds))
		return "SkyLight menu context targets could not be decoded";
	ctx_ops = (struct mkd_menu_context_ops){ (void *)qa,
	                                          SFN((const void *)da),
	                                          SFN(ds) };
	if (!(nb = comp_site(&ent, &epi, &err)))
		return err;
	if (!(c_h = SFN(mkd_arm64_branch_target(ent + 5))) ||
	    !(c_b = SFN(mkd_arm64_branch_target(ent + 8))) ||
	    !(c_o = SFN(mkd_arm64_branch_target(ent + 14))) ||
	    !(c_s = SFN(mkd_arm64_branch_target(ent + 17))) ||
	    !(ss = mkd_arm64_adrp_ldr64(nb + 6)))
		return "SkyLight companion helpers do not match";
	for (i = 0; i < 3; i++)
		if ((nb[9 + i * 2] & L) != 0xf9400108u)
			return "SkyLight companion session chain mismatch";
		else
			coff[i] = (size_t)((nb[9 + i * 2] >> 10) & 0xfffu) * 8;
	if (!(mt = fpat(10, nb + 6, (size_t)(epi - (nb + 6)), &err)) ||
	    mt < nb + 18)
		return err ? err : PE[10];
	if (!(c_w = SFN(mkd_arm64_branch_target(mt + 2))) ||
	    !(in = (CU32 *)mkd_arm64_adrp_add(mt - 12)) ||
	    !(c_wb = SFN(mkd_arm64_branch_target(in + 17))))
		return "SkyLight companion closure helpers mismatch";
	if (!(vt = vis_site(&err)))
		return err;
	csess = (void **)ss;
	c_inv = SFN(in);
	if (!mkd_code_is_jump(nb)) {
		if (!(got = mkd_arm64_adrp_ldr64(nb)) ||
		    nb[2] != 0x6d402d08u || nb[3] != 0x6d412909u)
			return "SkyLight companion null block mismatch";
		memcpy(csav, nb, 16);
		csav_ok = 1;
		cp_res = (struct Resume){ *(const CGRect **)got,
		                          (uintptr_t)epi };
		cent = cnull = cpl = cmv = 0;
		rpost = rfail = 0;
		clear_traces(1);
	} else if (!csav_ok)
		return "SkyLight companion placement patched without restore";
	else
		mkd_sky_rhead_clear();
	cbarh = bar;
	mkd_server_patch_clear();
	mkd_code_jump_words(jw, (const void *)s_cs);
	mkd_server_patch(nb, jw, 4);
	if ((err = mkd_server_patch_error()))
		goto fail;
	stg = 1;
	v_stat = SFN(vsp);
	s_vo = (uintptr_t)(vt + 4);
	s_vr = (uintptr_t)vrep;
	if (!mkd_code_is_jump(vt))
		vans = vvis = 0;
	mkd_code_jump_words(jw, (const void *)s_vs);
	mkd_server_patch(vt, jw, 4);
	if ((err = mkd_server_patch_error()))
		goto fail;
	stg = 2;
	if (!(as = assign_site(&err)))
		goto fail;
	if (bg)
		st_st.appearance = mkd_srgb_luma(bg[0], bg[1], bg[2]) < 0.5;
	if (!mkd_menu_status_hook_owns(as)) {
		if (!asav_ok) {
			err = "SkyLight menu-bar status prologue unavailable";
			goto fail;
		}
		st_st.contexts = 0;
		st_st.context_ops = 0;
		err = mkd_menu_status_hook(as, asav, &st_st, mkd_server_patch);
		if (!err)
			err = mkd_server_patch_error();
		if (err)
			goto fail;
	}
	st_st.context_ops = &ctx_ops;
	stg = 3;
	if (!(cs = gate_site(4, 0, 0xd503237fu, 0xd65f03c0u, (&err))))
		goto fail;
	if ((err = PW(cs, 0xd65f03c0u)))
		goto fail;
	stg = 4;
	if (!(is = gate_site(21, 0, 0xd503237fu, 0xd65f03c0u, (&err))))
		goto fail;
	if ((err = PW(is, 0xd65f03c0u)))
		goto fail;
	stg = 5;
	if ((err = PW(os, 0x52800028u)))
		goto fail;
	stg = 6;
	if ((err = rebuild_all(0)))
		goto fail;
	walk(^(void *sp) {
	  st_st.contexts += mkd_menu_context_clear_ops(sp, &ctx_ops);
	});
	left = count_ptr(walk, 0x58);
	ctxs = count_ptr(walk, 0xc8);
	if (!left && !ctxs)
		return outputs_report(out);
	snprintf(rmsg, 128,
	         "%u native menu-bar output(s) and %u context(s) remained; "
	         "production restored",
	         left, ctxs);
	err = rmsg;
fail:
	if (stg >= 6) {
		(void)PW(os, 0x39460108u);
		(void)rebuild_all(1);
	}
	if (stg >= 5)
		(void)PW(is, 0xd503237fu);
	if (stg >= 4)
		(void)PW(cs, 0xd503237fu);
	unhook_hooks((stg >= 3) * 4 | (stg >= 2) * 2 | (stg >= 1), 1);
	return err;
}
static const char *
outputs_restore(FILE *out)
{
	Walk walk;
	U32 *ct, *it, *ot;
	const char *e = 0, *first = 0;
	unsigned outs = 0;
	int gated = OG(ot, &e), hkd;
	if (gated < 0)
		return e;
	mkd_server_patch_clear();
	ct = gate_site(4, 0, 0xd503237fu, 0xd65f03c0u, (&e));
	EF(e);
	e = 0;
	it = gate_site(21, 0, 0xd503237fu, 0xd65f03c0u, (&e));
	EF(e);
	hkd = (ct && *ct == 0xd65f03c0u) || (it && *it == 0xd65f03c0u) ||
	      mkd_code_is_jump(assign_site(0)) ||
	      mkd_code_is_jump(vis_site(0)) ||
	      mkd_code_is_jump(comp_site(0, 0, 0));
	if (ct)
		mkd_server_restore_patch(ct, (const U32[]){ 0xd503237fu }, 1);
	if (it)
		mkd_server_restore_patch(it, (const U32[]){ 0xd503237fu }, 1);
	EF(unhook_hooks(7, 0));
	if (RWALK(&walk, e))
		EF(e);
	else
		outs = count_ptr(walk, 0x58);
	if (gated) {
		e = 0;
		if ((ot = gate_site(3, 3, 0x39460108u, 0x52800028u, (&e))))
			mkd_server_restore_patch(
				ot, (const U32[]){ 0x39460108u }, 1);
		else
			EF(e);
	}
	EF(mkd_server_patch_error());
	if (first)
		return first;
	if ((gated || !outs || hkd) &&
	    ((e = rebuild_all(1)) ||
	     (outs = count_ptr(walk, 0x58), (const char *)0)))
		return e;
	return outs ? outputs_report(out) :
	              "WindowServer menu-bar outputs did not restore";
}
static void *
wa_session(void)
{
	void *p = wa_sess ? *wa_sess : 0;
	if (p && (memcpy(&p, (const char *)p + 0x20, sizeof(p)), p))
		memcpy(&p, (const char *)p + 0xd8, sizeof(p));
	return p;
}
static int
wa_resolve(const char **err)
{
	CU32 *mt, *ca1, *pn, *ds;
	uintptr_t ss;
	size_t i;
	for (i = 0; i < 9; i++) {
		int pat = wa_sites[i].pat;
		if (wa_ptr[i])
			continue;
		if (!(mt = fpat(pat, 0, 0, err)))
			return 0;
		if (pat == 12 && ((size_t)(mt - stxt) < 18 ||
		                  !(ca1 = mkd_arm64_branch_target(mt - 11)) ||
		                  ca1 != mkd_arm64_branch_target(mt - 18) ||
		                  !(wa_camgr = SFN(ca1)))) {
			FAIL(err, PE[12]);
			return 0;
		}
		if (pat == 14 && ((size_t)(mt - stxt) < 4 ||
		                  !(ss = mkd_arm64_adrp_ldr64(mt - 4)) ||
		                  !(wa_sess = (void **)ss))) {
			FAIL(err, PE[14]);
			return 0;
		}
		if (pat == 16 && (!(pn = mkd_arm64_branch_target(mt + 9)) ||
		                  !(wa_post = SFN(pn)))) {
			FAIL(err, PE[16]);
			return 0;
		}
		wa_ptr[i] = (U32 *)(mt + wa_sites[i].off);
	}
	if (!wa_dset &&
	    (!(mt = fpat(17, 0, 0, err)) ||
	     ((!(ds = mkd_arm64_branch_target(mt)) || !INTXT(ds)) &&
	      (FAIL(err, PE[17]), 1)) ||
	     !(wa_dset = SFN(ds))))
		return 0;
	return 1;
}
static struct WaBcast
wa_make_bc(int bot, int sw, int sh)
{
	float x = sw > 2 ? 1.f : 0.f, w = sw > 2 ? (float)(sw - 2) : (float)sw;
	return bot > 0 && sw > 0 && sh > bot ?
	               (struct WaBcast){
			       { x, (float)(sh - bot), w, (float)bot }, 1u, 2u
		       } :
	               (struct WaBcast){ { 0.f, sh > 0 ? (float)sh : 1.f,
	                                   sw > 0 ? (float)sw : 0.f, 0.f },
	                                 0u,
	                                 2u };
}
struct WaEv {
	uint32_t id;
	const void *p;
	unsigned long sz;
};
static void
wa_notify(const struct WaBcast *msg)
{
	static const uint32_t coord[3] = { 10u, 0u, 0u };
	void *mgr, *ds, *seeds;
	uint64_t seed = 0, *sp64;
	uint32_t did = wa_did ? wa_did : 1u, *sp32;
	const struct WaEv ev[7] = { { 0x7cu, &seed, sizeof(seed) },
	                            { 0x7fu, &did, sizeof(did) },
	                            { 0x4b1u, msg, sizeof(*msg) },
	                            { 0x528u, coord, sizeof(coord) },
	                            { 0x51cu, 0, 0 },
	                            { 0x51du, 0, 0 },
	                            { 0x6d626863u, 0, 0 } };
	size_t i;
	if (wa_camgr && (mgr = wa_camgr())) {
		sp64 = (uint64_t *)((char *)mgr + 0x398);
		if (!(seed = __sync_add_and_fetch(sp64, 1)))
			seed = __sync_add_and_fetch(sp64, 1);
		if (wa_dset && (ds = wa_dset(mgr)) &&
		    (memcpy(&seeds, (const char *)ds + 0xf0, sizeof(seeds)),
		     seeds) &&
		    (sp32 = (uint32_t *)((char *)seeds + 4),
		     !__sync_add_and_fetch(sp32, 1)))
			__sync_add_and_fetch(sp32, 1);
	}
	if (!wa_post)
		return;
	for (i = 0; i < 7; i++)
		if (ev[i].id != 0x7cu || seed)
			wa_post(ev[i].id, ev[i].p, ev[i].sz, 0, 0.0, 0, 0, 0);
}
static const char *
wa_restore(void)
{
	struct WaBcast bc = { { 0 }, 0, 2 };
	void *sess;
	size_t i;
	int patched = 0;
	if (!wa_dset)
		(void)wa_resolve(0);
	for (mkd_server_patch_clear(), i = 0; i < 9; i++) {
		const struct WaSite *s = &wa_sites[i];
		CU32 *orig = P + PO[s->pat] + s->off;
		if (wa_ptr[i] && (s->is_jmp ? mkd_code_is_jump(wa_ptr[i]) :
		                              (*wa_ptr[i] != *orig))) {
			patched = 1;
			mkd_server_restore_patch(wa_ptr[i], orig,
			                         s->is_jmp ? 4 : 1);
		}
	}
	if (dk_saved) {
		if ((sess = wa_session()))
			memcpy((char *)sess + 0x40, &s_dk_rect,
			       sizeof(s_dk_rect));
		for (i = 0; i < 4; i++)
			bc.r[i] = (float)s_dk_rect.r[i];
		bc.reason = s_dk_rect.reason;
		bc.orient = s_dk_rect.orient;
		dk_saved = 0;
	}
	if (wa_on || patched) {
		if (!bc.r[0] && !bc.r[1] && !bc.r[2] && !bc.r[3])
			bc = wa_make_bc(0, wa_sw, wa_sh);
		wa_on = wa_top = wa_bot = wa_sw = wa_sh = 0;
		wa_notify(&bc);
		wa_did = 1u;
	}
	return mkd_server_patch_error();
}
static const char *
wa_apply(int top, int bot, int sw, int sh)
{
	const char *err = 0;
	struct DkRect dr;
	U32 jw[4], w;
	void *sess;
	size_t i;
	if (!wa_resolve(&err))
		return err;
	s_wa_bc = wa_make_bc(bot, sw, sh);
	if ((sess = wa_session())) {
		if (!dk_saved) {
			memcpy(&s_dk_rect, (char *)sess + 0x40,
			       sizeof(s_dk_rect));
			dk_saved = 1;
		}
		for (i = 0; i < 4; i++)
			dr.r[i] = s_wa_bc.r[i];
		dr.reason = s_wa_bc.reason;
		dr.orient = s_wa_bc.orient;
		memcpy((char *)sess + 0x40, &dr, sizeof(dr));
	}
	for (mkd_server_patch_clear(), i = 0; i < 9; i++) {
		const struct WaSite *s = &wa_sites[i];
		if (s->is_jmp) {
			*s->resume = (uintptr_t)(wa_ptr[i] + s->res);
			mkd_code_jump_words(jw, (const void *)s->fn);
			if (memcmp(wa_ptr[i], jw, 16))
				mkd_server_patch(wa_ptr[i], jw, 4);
		} else {
			w = s->base ? (s->base | ((U32)(top & 0xffffu) << 5)) :
			              (top == 0 ? 0x52800028u : 0x52800008u);
			if (*wa_ptr[i] != w)
				mkd_server_patch(wa_ptr[i], &w, 1);
		}
		if ((err = mkd_server_patch_error())) {
			(void)wa_restore();
			return err;
		}
	}
	wa_on = 1;
	wa_top = top;
	wa_bot = bot;
	wa_sw = sw;
	wa_sh = sh;
	wa_notify(&s_wa_bc);
	return 0;
}
static const char *
drag_restore(void)
{
	CU32 *af;
	if (!dsite && (af = fpat(8, 0, 0, 0)) && (size_t)(af - stxt) >= 6)
		dsite = (U32 *)(uintptr_t)(af - 4);
	if (mkd_server_patch_clear(), dsite && mkd_code_is_jump(dsite))
		mkd_server_patch(dsite, DRAG_ORIG, 4);
	s_dh = 0;
	return mkd_server_patch_error();
}
static const char *
restore_all(FILE *out, int do_out)
{
	char saved[128];
	const char *e;

	saved[0] = '\0';
	if ((e = mkd_server_popup_restore()))
		strlcpy(saved, e, sizeof(saved));
	if ((e = wa_restore()))
		strlcpy(saved, e, sizeof(saved));
	if ((e = drag_restore()))
		strlcpy(saved, e, sizeof(saved));
	if (do_out && (e = outputs_restore(out)))
		strlcpy(saved, e, sizeof(saved));
	if (!saved[0])
		return 0;
	strlcpy(rmsg, saved, sizeof(rmsg));
	return rmsg;
}
static int
outputs_any_patched(void)
{
	U32 *t;

	if (!__atomic_load_n(&sres, __ATOMIC_ACQUIRE) || !sadm)
		return 0;
	if ((t = gate_site(3, 3, 0x39460108u, 0x52800028u, 0)) &&
	    *t == 0x52800028u)
		return 1;
	if ((t = gate_site(4, 0, 0xd503237fu, 0xd65f03c0u, 0)) &&
	    *t == 0xd65f03c0u)
		return 1;
	if ((t = gate_site(21, 0, 0xd503237fu, 0xd65f03c0u, 0)) &&
	    *t == 0xd65f03c0u)
		return 1;
	if ((t = comp_site(0, 0, 0)) && mkd_code_is_jump(t))
		return 1;
	if ((t = vis_site(0)) && mkd_code_is_jump(t))
		return 1;
	if ((t = assign_site(0)) && mkd_code_is_jump(t))
		return 1;
	return 0;
}
static int
mkd_window_drag_installed(void)
{
	return mkd_code_jumps_to(dsite, (const void *)s_de);
}
int
mkd_sky_installed(void)
{
	size_t i;
	if (mkd_window_drag_installed() || wa_on)
		return 1;
	for (i = 0; i < 9; i++) {
		const struct WaSite *s = &wa_sites[i];
		CU32 *orig = P + PO[s->pat] + s->off;
		if (wa_ptr[i] && (s->is_jmp ? mkd_code_is_jump(wa_ptr[i]) :
		                              (*wa_ptr[i] != *orig)))
			return 1;
	}
	return outputs_any_patched();
}
void
mkd_sky_destroy(void)
{
	void *page = (void *)s_mr;
	s_mr = 0;
	st_hk = NULL;
	mkd_code_page_free(&page);
	clear_traces(1);
}
int
mkd_server_cmd(const char *cmd, FILE *out, const char **err)
{
	static const char tf[] =
		"space %p type %u appearance %u context %s output %s\n";
	Walk walk;
	CU32 *af, *wr, *lf;
	U32 w[4], *t;
	uintptr_t ra, ga = 0;
	CGRect r;
	size_t k;
	unsigned i, did = 1u;
	int a[7] = { 0 }, g, n;
	*err = 0;
	if (EQ("retire")) {
		if ((g = OG(t, err)) >= 0)
			*err = restore_all(out, g || outputs_any_patched());
		return 1;
	}
	if (!strncmp(cmd, "outputs-retire ", 15)) {
		n = sscanf(cmd + 15, "%d %d %d %d %d %d %d %u", a, a + 1,
		           a + 2, a + 3, a + 4, a + 5, a + 6, &did);
		if ((n != 4 && n != 7 && n != 8) ||
		    (a[0] | a[1] | a[2] | a[3] | a[4] | a[5] | a[6]) < 0 ||
		    a[0] >= 256 || a[1] >= 256 || a[2] >= 256 || a[3] > 256 ||
		    a[4] > 256 || a[5] > 32768 || a[6] > 32768 ||
		    (a[4] > 0 && (a[5] <= 0 || a[6] <= a[4])))
			ER("outputs-retire takes R G B TOP [BOTTOM W H "
			   "[DID]]");
		wa_did = did ? did : 1u;
		if (!(af = fpat(8, 0, 0, err)))
			return 1;
		if ((size_t)(af - stxt) < 6)
			ER(PE[8]);
		t = (U32 *)(uintptr_t)(af - 4);
		mkd_code_jump_words(w, (const void *)s_de);
		if (memcmp(t, DRAG_ORIG, 16) && !mkd_code_is_jump(t))
			ER("SkyLight drag rectangle differs from recovered "
			   "build");
		if (t[-2] != 0xaa1403e0u || (t[-1] & B) != 0x94000000u)
			ER("SkyLight drag rectangle call site differs");
		if (mkd_server_patch_clear(), dsite = t, s_dh = a[3],
		    s_dr = (uintptr_t)(t + 4), mkd_server_patch(t, w, 4),
		    (*err = mkd_server_patch_error()))
			return 1;
		*err = outputs_retire(
			(float[]){ a[0] / 255.f, a[1] / 255.f, a[2] / 255.f },
			a[3], out);
		if (!*err && (*err = wa_apply(a[3], a[4], a[5], a[6])))
			(void)outputs_restore(out);
		if (!*err && (*err = mkd_server_popup_install(stxt, scnt))) {
			(void)wa_restore();
			(void)outputs_restore(out);
		}
		return *err ? (void)drag_restore() : (void)0, 1;
	}
	if (EQ("outputs-restore")) {
		*err = restore_all(out, 1);
		return 1;
	}
	if (EQ("outputs-status")) {
		if (!(*err = outputs_report(out)))
			fprintf(out,
			        "Window drag exclusion %s, %lu rectangle(s)."
			        "\nWork area %s (top %d pt, bottom %d pt, "
			        "screen %dx%d).\nPopup anchor %s.\n",
			        mkd_window_drag_installed() ? "installed" :
			                                      "native",
			        s_dc, wa_on ? "installed" : "native", wa_top,
			        wa_bot, wa_sw, wa_sh,
			        mkd_server_popup_installed() ? "installed" :
			                                       "native");
		return 1;
	}
	if (EQ("outputs-trace")) {
		if (tr_on = 1,
		    (*err = outputs_report(out)) || RWALK(&walk, *err))
			return 1;
		walk(^(void *s) {
		  uint8_t *c;
		  void *o;
		  U32 ty;
		  if (s)
			  memcpy(&c, (const char *)s + 0xc8, sizeof(c)),
				  memcpy(&o, (const char *)s + 0x58,
				         sizeof(o)),
				  memcpy(&ty, (const char *)s + 8, sizeof(ty)),
				  fprintf(out, tf, s, ty, c ? c[0x18] & 1u : 0,
				          c ? "yes" : "no", o ? "yes" : "no");
		});
		for (i = 0; i < trn; i++)
			fprintf(out, "%s\n", tr[i]);
		fprintf(out, "(%u trace lines; drained)\n", trn);
		clear_traces(0);
		return 1;
	}
	if (EQ("track-status")) {
		if (!(wr = fpat(7, 0, 0, err)))
			return 1;
		ra = mkd_arm64_adrp_add(wr + 14);
		lf = mkd_arm64_branch_target(wr + 10);
		if (lf && lf >= stxt && lf + 2 <= stxt + scnt)
			for (k = 0; k < 16 && lf + k + 2 <= stxt + scnt &&
			            !(ga = mkd_arm64_adrp_add(lf + k));
			     k++)
				;
		if (!ra || !ga)
			ER("SkyLight tracking rect or guard could not be "
			   "decoded");
		memcpy(&r, (const void *)ra, sizeof(r));
		fprintf(out,
		        "PASS: menu-bar tracking rect guard=%d "
		        "rect={%g,%g,%g,%g}.\n",
		        (int)*(const uint8_t *)ga, R4(r));
		return 1;
	}
	return 0;
}
