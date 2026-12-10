/* SkyLight hooks, output retirement and drag exclusion inside WindowServer. */
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <math.h>
#include <notify.h>
#include <ptrauth.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "arm64-match.h"
#include "code-page.h"
#include "reveal-state.h"
#include "server-sky.h"
#include "skylight-build.h"
#define F 0xffffffffu
#define B 0xfc000000u
#define C 0xff00001fu
#define A 0x9f00001fu
#define L 0xffc003ffu
#define D 0xff8003ffu
#define VIS __attribute__((used, visibility("hidden")))
#define HID __attribute__((visibility("hidden")))
#define PAF ptrauth_key_function_pointer
#define SFN(p) ((p) ? ptrauth_sign_unauthenticated((void *)(p), PAF, 0) : 0)
#define FAIL(e, m) ((e) ? (*(e) = (m)) : 0, 0)
#define EF(x) ((e = (x)) && !first ? (first = e) : 0)
#define RD(p, o, v) memcpy(&(v), (const char *)(p) + (o), sizeof(v))
#define R4(r) (r).origin.x, (r).origin.y, (r).size.width, (r).size.height
#define BT mak4_arm64_branch_target
#define AL mak4_arm64_adrp_ldr64
#define AA mak4_arm64_adrp_add
#define ISJ mak4_code_is_jump
#define JMW(w, f) mak4_code_jump_words(w, (const void *)(f))
#define PCLR mak4_server_patch_clear
#define PERR mak4_server_patch_error
#define PTCH mak4_server_patch
#define PW(t, w) (PCLR(), PTCH((t), (const uint32_t[]){ (w) }, 1), PERR())
#define INTXT(p) ((CU32 *)(p) >= stxt && (CU32 *)(p) < stxt + scnt)
#define WC(r, o, p)                                             \
        for ((p) = (r) ? *(r) : 0, wi = 0; (p) && wi < 3; wi++) \
        RD((p), (o)[wi], (p))
#define RWALK(w, e) (!(*(w) = SFN(fpat(5, 0, 0, &(e)))))
#define OS(e) gate_site(3, 3, 0x39460108u, 0x52800028u, (e))
#define CS(e) gate_site(4, 0, 0xd503237fu, 0xd65f03c0u, (e))
#define OG(t, e) ((t = OS(e)) ? (*t == 0x52800028u) : -1)
#define DREM()                                                             \
        (PCLR(),                                                           \
         mak4_window_drag_installed() ? PTCH(dsite, P + 152, 4) : (void)0, \
         s_dh = 0, PERR())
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
	0,          0x36000068, 0xd2800016, 0x14000000, 0,          0x6db63bef,
	0x6d0133ed, 0x6d022beb, 0x6d0323e9, 0xa9046ffc, 0xa90567fa, 0xa9065ff8,
	0xa90757f6, 0xa9084ff4, 0xa9097bfd, 0x910243fd, 0xd110c3ff, 0x90000008,
	0xf9400108, 0xf9400108, 0xf81583a8, 0xb4000001, 0xaa0103f4, 0xf9406435,
	0xb4000015, 0xd503237f, 0xd10303ff, 0x6d0823e9, 0xa90957f6, 0xa90a4ff4,
	0xa90b7bfd, 0x9102c3fd, 0xaa0003f4, 0x90000008, 0xf9400108, 0xb40000a8,
	0xf9401108, 0xb4000068, 0xf9406d02, 0x14000002, 0xd2800002, 0x394e0048,
	0x7100051f, 0x54000281, 0xd503237f, 0xa9bf7bfd, 0x910003fd, 0x390e005f,
	0xd503237f, 0x6dbc2beb, 0x6d0123e9, 0xa9024ff4, 0xa9037bfd, 0x9100c3fd,
	0x4ea31c68, 0x4ea21c49, 0x4ea11c2a, 0x4ea01c0b, 0x94000000, 0xaa0003f3,
	0x94000000, 0x94000000, 0x90000008, 0x91000108, 0x6d00290b, 0x6d012109,
	0xb4000088, 0xf9401108, 0xb4000048, 0xf9406d08, 0x3945f109, 0x7100053f,
	0x54000081, 0x1e6e1000, 0x1e60286b, 0x3942dea8, 0x34000168, 0x3902debf,
	0x90000000, 0x91000000, 0x90000010, 0x91000210, 0xdac123f0, 0xaa1003e1,
	0xaa1503e2, 0x94000000, 0xf94066a0, 0xb4000100, 0xf9400010, 0xaa0003f1,
	0xf2ea8151, 0xdac11a30, 0xf8408e08, 0xf2f56850, 0xd73f0910, 0xf90066b7,
	0x910143e1, 0xaa1403e0, 0x94000000, 0xd503237f, 0x6db923e9, 0xa9016ffc,
	0xa90267fa, 0xa9035ff8, 0xa90457f6, 0xa9054ff4, 0xa9067bfd, 0x910183fd,
	0xd10683ff, 0xf9401129, 0xf9406d29, 0xf9412129, 0xfd404280, 0xfd407121,
	0x1e612000, 0x1e614c00, 0x39009268, 0xb900227f, 0xd503237f, 0xd101c3ff,
	0xa9035ff8, 0xa90457f6, 0x4ea01c0a, 0x4ea11c29, 0x4ea21c48, 0xf9422ea8
};
static CU32 M[] = { F, C, F, F, F, B, F, F, B, F, C, F, F, B, F, F, F, F, F,
                    F, F, F, F, F, F, F, B, L, F, F, 0, F, F, B, 0, F, F, F,
                    F, F, F, F, F, F, F, F, F, A, L, F, F, C, F, F, C, A, L,
                    F, F, F, F, F, F, F, F, F, F, F, F, F, F, F, F, F, F, F,
                    F, F, F, F, B, F, B, B, A, D, F, F, F, F, F, A, D, A, D,
                    F, F, F, B, F, F, F, F, F, F, F, F, F, F, F, F, B };
static const int16_t PO[] = { 0, 9, 14, 27, 34, 55, 63, 78, 96, 105, 126 },
		     PL[] = { 9, 5, 13, 7, 21, 8, 15, 18, 9, 21, 3 },
		     MO[] = { 0, 9, 14, 27, 34, -1, 55, 70, -1, 88, 109 };
static const char *PE[] = { "SkyLight companion reposition does not match",
                            "SkyLight menu-bar visibility does not match",
                            "SkyLight menu-bar status routine does not match",
                            "SkyLight output decision does not match",
                            "SkyLight menu capture block does not match",
                            "SkyLight managed-menu-Space iterator not matched",
                            "SkyLight menu-bar rebuild entry not matched",
                            "SkyLight tracking writer not uniquely matched",
                            "SkyLight drag rectangle site not found",
                            "SkyLight menu context teardown does not match",
                            "SkyLight companion walk call mismatch" };
typedef char chk_p[sizeof(P) == 624 && sizeof(M) == 448 &&
                                   offsetof(struct CompLit, space) == 0x50 ?
                           1 :
                           -1];
static CU32 *stxt, *vrep, *vsp;
static U32 *vtgt, *dsite, vsav[4], csav[4];
static size_t scnt, coff[3];
static int sres, sadm, csav_ok;
static double cbarh, (*c_h)(void *);
static CGRect (*c_b)(void *), (*c_wb)(void *);
static float (*c_o)(void *);
static int (*c_s)(void *), (*v_stat)(void *);
static void (*c_w)(void *, void (^)(void *, void *)),
	(*c_inv)(struct CompLit *, void *, void *), **csess, **vsess;
static unsigned cpl, cmv, cent, cnull, trn, vans, vvis;
static unsigned long rpost, rfail;
static struct RevEnt *rhead;
static char *tr[1024], rmsg[128];
static struct mak4_menu_context_ops ctx_ops;
static struct mak4_menu_status st_st, *st_hk;
static struct Resume cp_res;
HID char mak4_server_pmsg[128];
VIS uintptr_t s_vo, s_vr, s_mr, s_dr;
VIS double s_dh;
VIS unsigned long s_dc;
extern void s_cs(void), s_vs(void), s_ms(void), s_de(void);
static void
tr_add(const char *fmt, ...)
{
	char b[256];
	va_list a;
	if (trn == 1024)
		return;
	va_start(a, fmt), vsnprintf(b, 256, fmt, a), va_end(a);
	(tr[trn] = strdup(b)) ? trn++ : 0;
}
static void
clear_traces(int both)
{
	struct RevEnt *e;
	while (trn)
		free(tr[--trn]), tr[trn] = 0;
	while (both && (e = rhead))
		rhead = e->next, free(e);
}
static unsigned
count_ptr(Walk walk, size_t off)
{
	__block unsigned n = 0;
	walk(^(void *s) {
	  void *p;
	  s ? (RD(s, off, p), n += p != 0) : 0;
	});
	return n;
}
unsigned
mak4_menu_context_count(Walk walk)
{
	return count_ptr(walk, 0xc8);
}
int
mak4_menu_context_clear_ops(void *sp, const struct mak4_menu_context_ops *ops)
{
	unsigned char *b = sp;
	void *c, *o, **vt;
	void (*dt)(void *);
	if (!sp || !ops || !ops->queue || !ops->debounce || !ops->deschedule ||
	    b[0xb3] || (RD(b, 0x58, o), RD(b, 0xc8, c), o || !c))
		return 0;
	b[0xb7] ?
		(b[0xb7] = 0, ops->deschedule(ops->queue, ops->debounce, sp)) :
		(void)0;
	vt = ptrauth_auth_data(*(void **)c,
	                       ptrauth_key_process_independent_data,
	                       ptrauth_blend_discriminator(c, 0x540a));
	dt = (void (*)(void *))ptrauth_auth_function(
		vt[1], PAF, ptrauth_blend_discriminator(&vt[1], 0xab42));
	return dt(c), c = 0, memcpy(b + 0xc8, &c, sizeof(c)), 1;
}
static CU32 *
fpat(int id, CU32 *base, size_t cnt, const char **err)
{
	CU32 *r;
	void *sym;
	Dl_info di;
	const struct mach_header_64 *h;
	const struct load_command *lc;
	const struct segment_command_64 *sg;
	const struct section_64 *sc;
	const uint8_t *cur;
	U32 i, j;
	if (base)
		goto scan;
	if (!sres &&
	    (sres = 1,
	     (sym = dlsym(RTLD_DEFAULT, "SLSGetDisplayMenubarHeight")),
	     mak4_skylight_build(sym) && dladdr(sym, &di)))
		for (h = di.dli_fbase, cur = (const uint8_t *)(h + 1), i = 0;
		     i < h->ncmds && !sadm; i++, cur += lc->cmdsize)
			if ((lc = (const void *)cur)->cmd == LC_SEGMENT_64 &&
			    !strcmp((sg = (const void *)cur)->segname,
			            "__TEXT"))
				for (sc = (const void *)(sg + 1), j = 0;
				     j < sg->nsects && !sadm; j++)
					if (!strcmp(sc[j].sectname, "__text"))
						stxt = (CU32 *)(sc[j].addr +
						                (uintptr_t)h -
						                sg->vmaddr),
						scnt = sc[j].size / 4,
						sadm = 1;
	if (!sadm)
		return FAIL(err, "SkyLight image is not admitted"), (CU32 *)0;
	base = stxt, cnt = scnt;
scan:
	return (r = mak4_arm64_find_unique(base, cnt, P + PO[id],
	                                   MO[id] < 0 ? 0 : M + MO[id],
	                                   PL[id])) ?
	               r :
	               (FAIL(err, PE[id]), (CU32 *)0);
}
void
mak4_server_patch(U32 *tgt, CU32 *w, size_t n)
{
	const char *e;
	int c = 0;
	if (!mak4_server_pmsg[0] && (e = mak4_code_page_patch(tgt, w, n, &c)))
		c ? snprintf(mak4_server_pmsg, 128, "%s: %d", e, c) :
		    snprintf(mak4_server_pmsg, 128, "%s", e);
}
VIS struct Resume
s_cp(void *sp, void *out_t, double reveal)
{
	static const size_t def[3] = { 0x20, 0xe0, 0x290 };
	static const char f1[] =
		"space=%p type=%d ctx=%d conn=0 info=0 icur=-1.000 "
		"itgt=-1.000 reveal=%.3f cur=%.3f tgt=%.3f f134=%d "
		"f135=%d compH=%.1f travel=%.1f";
	static const char f2[] =
		"  win=%llu {%.0f,%.0f,%.0f,%.0f} -> {%.0f,%.0f,%.0f,%.0f}";
	struct CompLit lit = { 0 }, *cap = &lit;
	unsigned char *b = sp, *ch;
	struct RevEnt *e;
	double a = 0, ht, tgt;
	void *ctx;
	int ty, wi;
	if ((void)out_t, (void)reveal, cent++, !sp)
		return cnull++, cp_res;
	if (RD(b, 0x80, a), !(a >= 0 && a <= 1))
		return cp_res;
	ht = c_h(sp), lit.bar = c_b(sp), lit.space = sp, cpl++;
	cbarh > lit.bar.size.height ? (lit.bar.size.height = cbarh) : 0;
	lit.travel = mak4_reveal_travel(a, lit.bar.size.height, ht, c_o(sp),
	                                c_s(sp));
	WC(csess, coff[0] ? coff : def, ch);
	if (ch)
		RD(ch, 0x10, lit.mode);
	if (trn < 1024)
		RD(b, 8, ty), RD(b, 0x88, tgt), RD(b, 0xc8, ctx),
			tr_add(f1, sp, ty, ctx != 0, a, a, tgt, b[0x134],
			       b[0x135], ht, lit.travel);
	c_w(sp, ^(void *ms, void *w) {
	  CGRect bf, af;
	  int t = (cmv++, trn < 1024);
	  t ? (bf = c_wb(w), 0) : 0, c_inv(cap, ms, w);
	  if (t)
		  af = c_wb(w),
		  tr_add(f2, (unsigned long long)((uintptr_t)w & 0xffffff),
			 R4(bf), R4(af));
	});
	for (e = rhead; e && e->space != sp; e = e->next)
		;
	if (!e || e->amount != a) {
		if (notify_post("org.mak4.panel.reveal"))
			rfail++;
		else if (rpost++,
		         e || ((e = malloc(sizeof(*e))) &&
		               (e->space = sp, e->next = rhead, rhead = e)))
			e->amount = a;
	}
	return cp_res;
}
VIS int
s_va(uint8_t *sp)
{
	static const size_t off[3] = { 0x20, 0xd8, 0x240 };
	unsigned char *ch;
	double r, lim;
	int sh, wi;
	if (vans++, RD(sp, 0x80, r), v_stat(sp)) {
		WC(vsess, off, ch);
		if (!ch)
			return 0;
		RD(ch, 0xe0, lim), r = r < lim ? r : lim;
	}
	return sh = r > 0, vvis += sh, sh;
}
VIS void
s_mb(void *sp)
{
	void *o;
	if (st_hk && sp && !((unsigned char *)sp)[0xb3] &&
	    (RD(sp, 0x58, o), st_hk->context_ops && !o))
		st_hk->contexts +=
			mak4_menu_context_clear_ops(sp, st_hk->context_ops);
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
        "dh\nfmax d3,d3,d4\nldp d4,d5,[sp],#16\nmov.16b v10,v0\nmov.16b v9,"
        "v1\nmov.16b v8,v2\nldr x8,[x21,#0x458]\nL x16,dr\nbr x16\n");
static U32 *
comp_site(CU32 **ent, CU32 **epi, const char **err)
{
	CU32 *mt = fpat(0, 0, 0, err), *nb, *ep;
	if (!mt)
		return 0;
	nb = mt + 1 + mak4_arm64_sext((mt[1] >> 5) & 0x7ffffu, 19);
	ep = nb >= stxt && nb + 16 <= stxt + scnt ? BT(nb + 4) : 0;
	if (!ep || ep <= nb + 16 || ep >= stxt + scnt)
		return FAIL(err, "SkyLight companion null block invalid"),
		       (U32 *)0;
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
	    memcmp(mt + 9, P + 139, 28))
		return FAIL(err, PE[1]), (U32 *)0;
	rp = mt + 1 + mak4_arm64_sext((mt[1] >> 5) & 0x7ffffu, 19);
	sp = BT(mt + 4), ss = (void **)AL(mt + 7);
	if (rp < stxt || (size_t)(rp - stxt) + 2 > scnt ||
	    memcmp(rp, P + 146, 8) || !sp || !ss)
		return FAIL(err, "SkyLight visibility targets differ"),
		       (U32 *)0;
	return memcpy(vsav, mt, 16), vrep = rp, vsp = sp, vsess = ss,
	                             vtgt = (U32 *)mt;
}
int
mak4_menu_status_hook_owns(CU32 *s)
{
	U32 w[4];
	return JMW(w, s_ms), s && !memcmp(s, w, 16);
}
const char *
mak4_menu_status_hook(U32 *site, CU32 orig[4], struct mak4_menu_status *st,
                      Mak4ServerPatch patch)
{
	U32 w[4];
	const char *err;
	void *page;
	if (!s_mr) {
		if ((err = mak4_code_continuation_err(
			     orig, (uintptr_t)(site + 4), &page, "SkyLight")))
			return err;
		s_mr = (uintptr_t)page;
	}
	return st_hk = st, JMW(w, s_ms), patch(site, w, 4), (const char *)0;
}
static U32 *
assign_site(const char **err)
{
	CU32 *mt = fpat(2, 0, 0, err), *t = mt ? BT(mt + 12) : 0;
	if (!mt)
		return 0;
	return t && t >= stxt && t + 4 <= stxt + scnt &&
	                       (ISJ(t) || !memcmp(t, P + 148, 16)) ?
	               (U32 *)t :
	               (FAIL(err, PE[2]), (U32 *)0);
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
rebuild_all(void)
{
	U32 *site;
	CU32 *rmt;
	Walk walk;
	void (*set_n)(void *, uint64_t), (*reb)(void);
	const char *err = 0;
	__block void **sp = 0;
	__block size_t cnt = 0, cap = 0;
	__block int bad = 0;
	size_t k;
	if (RWALK(&walk, err) || !(site = OS(&err)))
		return err;
	for (k = 10;
	     k < 256 && site - k >= stxt && memcmp(site - k, P + 129, 40); k++)
		;
	if (k == 256 || site - k < stxt)
		return "SkyLight menu-bar rebuild preparer prologue not found";
	if (!(rmt = fpat(6, 0, 0, &err)))
		return err;
	set_n = SFN(site - k), reb = SFN(rmt);
	walk(^(void *s) {
	  void **g;
	  size_t nc;
	  if (!s || bad)
		  return;
	  if (cnt == cap) {
		  nc = cap ? cap * 2 : 8;
		  if (!(g = realloc(sp, nc * sizeof(*sp)))) {
			  bad = 1;
			  return;
		  }
		  sp = g;
		  cap = nc;
	  }
	  sp[cnt++] = s;
	});
	if (bad)
		return free(sp), "Out of memory collecting menu Spaces";
	for (k = 0; k < cnt; k++)
		set_n(sp[k], k + 1 < cnt ? 0xc03u : 0x803u);
	return free(sp), reb(), (const char *)0;
}
static const char *
unhook_hooks(int mask)
{
	U32 *t;
	const char *e = 0, *first = 0;
	if ((mask & 4) &&
	    (st_st.context_ops = 0, PCLR(), (t = assign_site(0)) && ISJ(t)))
		PTCH(t, P + 148, 4), EF(PERR());
	if ((mask & 2) && (PCLR(), ISJ(vis_site(0))))
		(t = vis_site(&e)) ? (PTCH(t, vsav, 4), e = PERR()) : 0, EF(e);
	if (mask & 1) {
		PCLR(), e = 0, cbarh = 0, clear_traces(1);
		if ((t = comp_site(0, 0, 0)) && ISJ(t))
			csav_ok ? (PTCH(t, csav, 4), e = PERR()) :
				  (e = "SkyLight companion has no restore");
		EF(e);
	}
	return PCLR(), first;
}
static const char *
outputs_report(FILE *out)
{
	static const char f1[] =
		"Native menu contexts: %u remaining, %u released.\nPASS: "
		"native menu-bar outputs %s; %u output(s) on menu Spaces; "
		"companions placed by ";
	static const char f2[] =
		"mak4 (%u entries, %u without a Space, %u placements, %u "
		"windows, bar %d pt, %lu reveal wake-ups, %lu refused)";
	static const char f3[] =
		"; status state of %u retired Space rebuild(s) updated (%s); "
		"visibility answered by ";
	Walk walk;
	U32 *gt;
	const char *err = 0;
	int gated = OG(gt, &err);
	if (gated < 0 || RWALK(&walk, err))
		return err;
	fprintf(out, f1, count_ptr(walk, 0xc8), st_st.contexts,
	        gated ? "retired" : "produced", count_ptr(walk, 0x58));
	ISJ(comp_site(0, 0, 0)) ? fprintf(out, f2, cent, cnull, cpl, cmv,
	                                  (int)cbarh, rpost, rfail) :
				  fputs("Apple", out);
	fprintf(out, f3, st_st.updates, st_st.appearance ? "dark" : "light");
	ISJ(vis_site(0)) ?
		fprintf(out, "mak4 (%u answers, %u visible).\n", vans, vvis) :
		fputs("Apple.\n", out);
	return 0;
}
static const char *
outputs_retire(const float bg[3], double bar, FILE *out)
{
	Walk walk;
	CU32 *mt, *ds, *ent, *epi, *in;
	U32 *os, *nb, *as, *cs, *vt, jw[4];
	const char *err = 0;
	uintptr_t qa, da, ss, got;
	size_t win, i;
	unsigned left, ctxs;
	int stg = 0;
	if (RWALK(&walk, err) || !(os = OS(&err)))
		return err;
	if (!INTXT(os))
		return "SkyLight output site is outside __text";
	win = (size_t)(stxt + scnt - os);
	if (!(mt = fpat(9, os, win > 512 ? 512 : win, &err)))
		return err;
	if (qa = AA(mt + 3), da = AA(mt + 5), ds = BT(mt + 10),
	    !qa || !INTXT(da) || !INTXT(ds))
		return "SkyLight menu context targets could not be decoded";
	ctx_ops = (struct mak4_menu_context_ops){ (void *)qa,
	                                          SFN((const void *)da),
	                                          SFN(ds) };
	if (!(nb = comp_site(&ent, &epi, &err)))
		return err;
	if (!(c_h = SFN(BT(ent + 5))) || !(c_b = SFN(BT(ent + 8))) ||
	    !(c_o = SFN(BT(ent + 14))) || !(c_s = SFN(BT(ent + 17))) ||
	    !(ss = AL(nb + 6)))
		return "SkyLight companion helpers do not match";
	for (i = 0; i < 3; i++)
		if ((nb[9 + i * 2] & L) != 0xf9400108u)
			return "SkyLight companion session chain mismatch";
		else
			coff[i] = (size_t)((nb[9 + i * 2] >> 10) & 0xfffu) * 8;
	if (!(mt = fpat(10, nb + 6, (size_t)(epi - (nb + 6)), &err)) ||
	    mt < nb + 18)
		return err ? err : PE[10];
	if (!(c_w = SFN(BT(mt + 2))) || !(in = (CU32 *)AA(mt - 12)) ||
	    !(c_wb = SFN(BT(in + 17))))
		return "SkyLight companion closure helpers mismatch";
	csess = (void **)ss, c_inv = SFN(in);
	if (!ISJ(nb)) {
		if (!(got = AL(nb)) || nb[2] != 0x6d402d08u ||
		    nb[3] != 0x6d412909u)
			return "SkyLight companion null block mismatch";
		memcpy(csav, nb, 16), csav_ok = 1;
		cp_res = (struct Resume){ *(const CGRect **)got,
		                          (uintptr_t)epi };
		cent = cnull = cpl = cmv = 0, rpost = rfail = 0,
		clear_traces(1);
	} else if (!csav_ok)
		return "SkyLight companion placement patched without restore";
	cbarh = bar, PCLR(), JMW(jw, s_cs), PTCH(nb, jw, 4);
	if ((err = PERR()) || (stg = 1, !(vt = vis_site(&err))))
		goto fail;
	v_stat = SFN(vsp), s_vo = (uintptr_t)(vt + 4), s_vr = (uintptr_t)vrep,
	!ISJ(vt) ? (vans = vvis = 0) : 0;
	JMW(jw, s_vs), PTCH(vt, jw, 4);
	if ((err = PERR()) || (stg = 2, !(as = assign_site(&err))))
		goto fail;
	bg ? (st_st.appearance =
	              .2126f * bg[0] + .7152f * bg[1] + .0722f * bg[2] < .5f) :
	     0;
	if (!mak4_menu_status_hook_owns(as) &&
	    (st_st.updates = st_st.contexts = 0, st_st.context_ops = 0,
	     (err = mak4_menu_status_hook(as, P + 148, &st_st, PTCH)) ||
	             (err = PERR())))
		goto fail;
	st_st.context_ops = &ctx_ops, stg = 3;
	if (!(cs = CS(&err)) || (err = PW(cs, 0xd65f03c0u)) ||
	    (stg = 4, (err = PW(os, 0x52800028u))) ||
	    (stg = 5, (err = rebuild_all())))
		goto fail;
	walk(^(void *sp) {
	  st_st.contexts += mak4_menu_context_clear_ops(sp, &ctx_ops);
	});
	if (left = count_ptr(walk, 0x58), ctxs = count_ptr(walk, 0xc8),
	    !left && !ctxs)
		return outputs_report(out);
	snprintf(rmsg, 128,
	         "%u native menu-bar output(s) and %u context(s) remained; "
	         "production restored",
	         left, ctxs),
		err = rmsg;
fail:
	stg >= 5 ? ((void)PW(os, 0x39460108u), (void)rebuild_all()) : (void)0;
	stg >= 4 ? (void)PW(cs, 0xd503237fu) : (void)0;
	return unhook_hooks((stg >= 3) * 4 | (stg >= 2) * 2 | (stg >= 1)), err;
}
static const char *
outputs_restore(FILE *out)
{
	Walk walk;
	U32 *ct, *at, *ot;
	const char *e = 0, *first = 0;
	unsigned outs = 0;
	int gated = OG(ot, &e), hkd;
	if (gated < 0)
		return e;
	ct = CS(0), at = assign_site(0);
	hkd = (ct && *ct == 0xd65f03c0u) || ISJ(at) || ISJ(vis_site(0)) ||
	      ISJ(comp_site(0, 0, 0));
	if (!(ct = CS(&e)) || (e = PW(ct, 0xd503237fu)))
		first = e;
	EF(unhook_hooks(7)), RWALK(&walk, e) ? EF(e) :
					       (outs = count_ptr(walk, 0x58),
					        (const char *)0);
	if (gated && (!(ot = OS(&e)) || (e = PW(ot, 0x39460108u))))
		EF(e);
	if (first)
		return first;
	if ((gated || !outs || hkd) &&
	    ((e = rebuild_all()) ||
	     (outs = count_ptr(walk, 0x58), (const char *)0)))
		return e;
	return outs ? outputs_report(out) :
	              "WindowServer menu-bar outputs did not restore";
}
int
mak4_window_drag_installed(void)
{
	U32 w[4];
	return JMW(w, s_de), dsite && !memcmp(dsite, w, 16);
}
int
mak4_server_cmd(const char *cmd, FILE *out, const char **err)
{
	static const char tf[] =
		"space %p type %u appearance %u context %s output %s\n";
	Walk walk;
	CU32 *af, *wr, *lf;
	U32 w[4], *t;
	uintptr_t ra, ga = 0;
	CGRect r;
	size_t k;
	unsigned i;
	int a[4], g;
	*err = 0;
	if (EQ("retire"))
		return (g = OG(t, err)) < 0 ||
		               (g && (*err = outputs_restore(out))) ||
		               (*err = DREM()),
		       1;
	if (!strncmp(cmd, "outputs-retire ", 15)) {
		if (sscanf(cmd + 15, "%d %d %d %d", a, a + 1, a + 2, a + 3) !=
		            4 ||
		    (a[0] | a[1] | a[2] | a[3]) < 0 || a[0] >= 256 ||
		    a[1] >= 256 || a[2] >= 256 || a[3] > 256)
			ER("outputs-retire takes R G B 0-255 and top strip "
			   "0-256 pt");
		if (!(af = fpat(8, 0, 0, err)))
			return 1;
		if ((size_t)(af - stxt) < 6)
			ER(PE[8]);
		t = (U32 *)(uintptr_t)(af - 4), JMW(w, s_de);
		if (memcmp(t, P + 152, 16) && !ISJ(t))
			ER("SkyLight drag rectangle differs from recovered "
			   "build");
		if (t[-2] != 0xaa1403e0u || (t[-1] & B) != 0x94000000u)
			ER("SkyLight drag rectangle call site differs");
		PCLR(), dsite = t, s_dh = a[3], s_dr = (uintptr_t)(t + 4),
			PTCH(t, w, 4);
		if ((*err = PERR()))
			return 1;
		*err = outputs_retire(
			(float[]){ a[0] / 255.f, a[1] / 255.f, a[2] / 255.f },
			a[3], out);
		return *err ? (void)DREM() : (void)0, 1;
	}
	if (EQ("outputs-restore"))
		return !(*err = outputs_restore(out)) ? (*err = DREM()) : 0, 1;
	if (EQ("outputs-status"))
		return (*err = outputs_report(out)) ?
		               1 :
		               (fprintf(out,
		                        "Window drag exclusion %s, %lu "
		                        "rectangle(s).\n",
		                        mak4_window_drag_installed() ?
		                                "installed" :
		                                "native",
		                        s_dc),
		                1);
	if (EQ("outputs-trace")) {
		if ((*err = outputs_report(out)) || RWALK(&walk, *err))
			return 1;
		walk(^(void *s) {
		  uint8_t *c;
		  void *o;
		  U32 ty;
		  if (s)
			  RD(s, 0xc8, c), RD(s, 0x58, o), RD(s, 8, ty),
				  fprintf(out, tf, s, ty, c ? c[0x18] & 1u : 0,
				          c ? "yes" : "no", o ? "yes" : "no");
		});
		for (i = 0; i < trn; i++)
			fprintf(out, "%s\n", tr[i]);
		return fprintf(out, "(%u trace lines; drained)\n", trn),
		       clear_traces(0), 1;
	}
	if (EQ("track-status")) {
		if (!(wr = fpat(7, 0, 0, err)))
			return 1;
		for (ra = AA(wr + 14), lf = BT(wr + 10), k = 0;
		     lf && k < 16 && !(ga = AA(lf + k)); k++)
			;
		if (!ra || !ga)
			ER("SkyLight tracking rect or guard could not be "
			   "decoded");
		return memcpy(&r, (const void *)ra, sizeof(r)),
		       fprintf(out,
		               "PASS: menu-bar tracking rect guard=%d "
		               "rect={%g,%g,%g,%g}.\n",
		               (int)*(const uint8_t *)ga, R4(r)),
		       1;
	}
	return 0;
}
