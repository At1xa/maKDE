#include <ImageIO/ImageIO.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../image.h"
#include "../inject/unload.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "../dock/port.h"
#include "contract.h"
#include "metrics.h"
#define SLOTS 80
#define LD(x) __atomic_load_n(&(x), __ATOMIC_RELAXED)
#define ST(x, v) __atomic_store_n(&(x), (v), __ATOMIC_RELAXED)
#define AG(o, k) objc_getAssociatedObject(o, k)
#define AS(o, k, v) objc_setAssociatedObject(o, k, v, 1)
#define IDX(k, s, d, r) ((((k) * 5 + (s)) * 2 + !!(d)) * 2 + !!(r))
#define MI method_getImplementation
#define HACT(h) ((h)->method && MI((h)->method) == (h)->replacement)
#define R(c, ...) mak4_port_reply(out, (c), __VA_ARGS__)
#define CRM(c, s, i) class_replaceMethod((c), sel_registerName(s), (i), "v@:@")
struct prov {
	const char *n;
	Class c;
	struct mak4_hook h[5];
};
struct btn_st {
	int kind;
	unsigned drawn;
	id last_eff;
	CGSize last_size;
	double last_sc;
	unsigned char has_trk, hover, has_draw, last_dark, has_eff;
};
static int en, use_vp, inst, tried[SLOTS];
static char *assets;
static CGImageRef imgs[SLOTS];
static const char *const k_n[4] = { "close", "minimize", "maximize",
                                    "restore" };
static const char *const s_n[5] = { "active", "inactive", "hover", "pressed",
                                    "disabled" };
static struct prov pv[2] = {
	{ "NSThemeWidgetAquaduckVisualProvider", 0, { { 0 } } },
	{ "NSThemeWidgetAppearanceBasedVisualProvider", 0, { { 0 } } },
};
static struct mak4_hook uh;
static Class trk;
static id trk_own, ap_dark, ap_nms, s_btn, s_ctr;
static const char kst;
static id
mk_cstr(const char *s)
{
	return (id)CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8);
}
static struct btn_st *
get_btn_st(id v, id w, int create)
{
	id d = AG(v, &kst);
	CFMutableDataRef md;
	struct btn_st *bs;
	int k = -1;
	long j;

	if (d)
		return (struct btn_st *)CFDataGetMutableBytePtr(
			(CFMutableDataRef)d);
	if (!create || !w)
		return NULL;
	for (j = 0; j < 3 && k < 0; j++)
		if (v == MSG1(id, w, "standardWindowButton:", long, j))
			k = (int)j;
	if (!(md = CFDataCreateMutable(NULL, (CFIndex)sizeof(*bs))))
		return NULL;
	CFDataSetLength(md, (CFIndex)sizeof(*bs));
	bs = (struct btn_st *)CFDataGetMutableBytePtr(md);
	memset(bs, 0, sizeof(*bs));
	bs->kind = k;
	AS(v, &kst, (id)md);
	CFRelease(md);
	return bs;
}
static void
clr_imgs(void)
{
	int i;

	for (i = 0; i < SLOTS; i++) {
		if (imgs[i])
			CGImageRelease(imgs[i]);
		imgs[i] = 0, tried[i] = 0;
	}
}
static CGImageRef
load_img(unsigned k, unsigned s, int d, int r)
{
	unsigned ix = IDX(k, s, d, r);
	char p[1024];

	if (tried[ix])
		return imgs[ix];
	tried[ix] = 1;
	if (!assets)
		return 0;
	snprintf(p, sizeof(p), "%s/%s_%s%s@%dx.png", assets, k_n[k], s_n[s],
	         d ? "_dark" : "", r ? 2 : 1);
	return imgs[ix] = mak4_image_load(p);
}
static void
redraw(id b)
{
	id l = MID(b, "layer");

	MV1(b, "setNeedsLayout:", BOOL, 1);
	MV1(b, "setNeedsDisplay:", BOOL, 1);
	if (l)
		MV(l, "setNeedsDisplay");
}
static void
hover_ev(id s, SEL c, id ev)
{
	id u, b;
	struct btn_st *bs;

	(void)s;
	if (!LD(en) || !s_btn)
		return;
	u = MID(MID(ev, "trackingArea"), "userInfo");
	b = MID(MSG1(id, u, "objectForKey:", id, s_btn),
	        "nonretainedObjectValue");
	if (!b || !(bs = get_btn_st(b, nil, 0)))
		return;
	bs->hover = (unsigned char)sel_isEqual(
		c, sel_registerName("mouseEntered:"));
	redraw(b);
}
static int
render_btn(id cl, id v, id vp)
{
	id w, l, bt, eff, vl, inf, ta;
	struct btn_st *bs;
	int k, dk, hi;
	unsigned ik, st, ix;
	double sc, cs;
	CGRect b;
	CGImageRef g;

	if (!LD(en) || !v || !cl || !(w = MID(v, "window")))
		return 0;
	bs = get_btn_st(v, w, 1);
	if (!bs || (k = bs->kind) < 0)
		return 0;
	if (!bs->has_trk) {
		if (!trk_own)
			trk_own = MID(MID((id)trk, "alloc"), "init");
		if (!s_btn)
			s_btn = mk_cstr("button");
		vl = MSG1(id, CLS("NSValue"),
		          "valueWithNonretainedObject:", id, v);
		inf = MSG2(id, CLS("NSDictionary"),
		           "dictionaryWithObject:forKey:", id, vl, id, s_btn);
		ta = MSG4(id, MID(CLS("NSTrackingArea"), "alloc"),
		          "initWithRect:options:owner:userInfo:", CGRect,
		          CGRectZero, unsigned long, 0x281UL, id, trk_own, id,
		          inf);
		MV1(v, "addTrackingArea:", id, ta);
		MV(ta, "release");
		bs->has_trk = 1;
	}
	hi = bs->hover != 0;
	st = !MB(v, "isEnabled") || !MB(cl, "isEnabled")   ? 4 :
	     hi && MB(cl, "isHighlighted")                 ? 3 :
	     hi                                            ? 2 :
	     MB(w, "isKeyWindow") || MB(w, "isMainWindow") ? 0 :
	                                                     1;
	sc = MD(w, "backingScaleFactor");
	if (st == 1) {
		dk = 1;
	} else {
		eff = MID(v, "effectiveAppearance");
		if (bs->has_eff && bs->last_eff == eff) {
			dk = bs->last_dark;
		} else {
			if (!ap_nms) {
				id aq = mk_cstr("NSAppearanceNameAqua");

				ap_dark = mk_cstr("NSAppearanceNameDarkAqua");
				if (aq && ap_dark) {
					id arr[2] = { aq, ap_dark };

					ap_nms = MSG2(
						id,
						MID(CLS("NSArray"), "alloc"),
						"initWithObjects:count:", id *,
						arr, unsigned long, 2UL);
				}
				mak4_rel(aq);
				if (!ap_nms)
					mak4_rel(ap_dark), ap_dark = nil;
			}
			bt = ap_nms ?
			             MSG1(id, eff,
			                  "bestMatchFromAppearancesWithNames:",
			                  id, ap_nms) :
			             nil;
			dk = !ap_dark ||
			     !MSG1(BOOL, bt, "isEqualToString:", id, ap_dark);
			bs->last_eff = eff;
			bs->last_dark = (unsigned char)dk;
			bs->has_eff = 1;
		}
	}
	ik = k == 2 && (MSG(unsigned long, w, "styleMask") & 16384UL) ?
	             3u :
	             (unsigned)k;
	if (!(g = load_img(ik, st, dk, sc > 1.0)))
		return 0;
	if (vp && MB(vp, "hasSubviews"))
		MV(vp, "removeSubviews");
	if (!(l = MID(v, "layer"))) {
		MV1(v, "setWantsLayer:", BOOL, 1);
		if (!(l = MID(v, "layer")))
			return 1;
	}
	b = MRECT(v, "bounds");
	ix = IDX(ik, st, dk, sc > 1.0);
	if (bs->has_draw && bs->drawn == ix &&
	    bs->last_size.width == b.size.width &&
	    bs->last_size.height == b.size.height && bs->last_sc == sc &&
	    MID(l, "contents") == (id)g)
		return 1;
	cs = mak4_button_contents_scale((double)CGImageGetWidth(g),
	                                b.size.width, b.size.height, sc);
	if (bs->has_draw && bs->drawn == ix && MID(l, "contents") == (id)g &&
	    fabs(MD(l, "contentsScale") - cs) < 1e-6)
		return bs->last_size = b.size, bs->last_sc = sc, 1;
	if (!s_ctr)
		s_ctr = mk_cstr("center");
	bs->has_draw = 1, bs->drawn = ix, bs->last_size = b.size,
	bs->last_sc = sc;
	MV1(l, "setContents:", id, (id)g);
	MV1(l, "setContentsScale:", double, cs);
	MV1(l, "setContentsGravity:", id, s_ctr);
	MV1(l, "setMasksToBounds:", BOOL, 0);
	return 1;
}
static int
vpr(id s)
{
	id cl = LD(en) && s ? MID(s, "buttonCell") : nil;

	return cl ? render_btn(cl, MID(cl, "controlView"), s) : 0;
}
#define VP0_TRAMP(P, I)                                                 \
        static void vp0_##P##_##I(id s, SEL c)                          \
        {                                                               \
                if (!vpr(s))                                            \
                        ((void (*)(id, SEL))pv[P].h[I].original)(s, c); \
        }
#define VP1_TRAMP(P, I)                                                      \
        static void vp1_##P##_##I(id s, SEL c, BOOL a)                       \
        {                                                                    \
                if (!vpr(s))                                                 \
                        ((void (*)(id, SEL, BOOL))pv[P].h[I].original)(s, c, \
                                                                       a);   \
        }
VP0_TRAMP(0, 0)
VP0_TRAMP(0, 1)
VP0_TRAMP(0, 2)
VP1_TRAMP(0, 3)
VP0_TRAMP(0, 4)
VP0_TRAMP(1, 0)
VP0_TRAMP(1, 1)
VP0_TRAMP(1, 2)
VP1_TRAMP(1, 3)
VP0_TRAMP(1, 4)
static const IMP vp_imps[2][5] = {
	{ (IMP)vp0_0_0, (IMP)vp0_0_1, (IMP)vp0_0_2, (IMP)vp1_0_3,
	  (IMP)vp0_0_4 },
	{ (IMP)vp0_1_0, (IMP)vp0_1_1, (IMP)vp0_1_2, (IMP)vp1_1_3,
	  (IMP)vp0_1_4 },
};
static void
btn_upd(id s, SEL c, CGRect f, id v)
{
	id vp = use_vp && mak4_responds(s, "_visualProvider") ?
	                MID(s, "_visualProvider") :
	                nil;

	if (!render_btn(s, v, vp))
		((void (*)(id, SEL, CGRect, id))uh.original)(s, c, f, v);
}
static void
redraw_all(void)
{
	id ws, w, b, l, tas, ta;
	unsigned long i, n, ti, tn;
	int on = LD(en) != 0;
	long j;
	double sc;

	ws = MID(MC("NSApplication", "sharedApplication"), "windows");
	n = mak4_count(ws);
	for (i = 0; i < n; i++)
		for (w = mak4_at(ws, i), j = 0; j < 3; j++) {
			if (!(b = MSG1(id, w, "standardWindowButton:", long,
			               j)))
				continue;
			if (!on) {
				if (trk_own) {
					tas = MID(b, "trackingAreas");
					tn = mak4_count(tas);
					for (ti = tn; ti-- > 0;) {
						ta = mak4_at(tas, ti);
						if (MID(ta, "owner") ==
						    trk_own)
							MV1(b,
							    "removeTrackingAre"
							    "a:",
							    id, ta);
					}
				}
				AS(b, &kst, nil);
				if ((l = MID(b, "layer"))) {
					sc = MD(w, "backingScaleFactor");
					MV1(l, "setContents:", id, nil);
					MV1(l, "setContentsScale:", double,
					    sc > 0.0 ? sc : 1.0);
					MV1(l, "setContentsGravity:", id,
					    STR("resize"));
				}
			}
			redraw(b);
		}
}
static int
hooks_state(int all)
{
	int i, j;

	if (!all) {
		if (uh.method)
			return 1;
		for (i = 0; i < 2; i++)
			for (j = 0; j < 5; j++)
				if (pv[i].h[j].method)
					return 1;
		return 0;
	}
	if (!inst || (uh.method && !HACT(&uh)))
		return 0;
	for (i = 0; i < 2; i++)
		for (j = 0; pv[i].c && j < 5; j++)
			if (!HACT(&pv[i].h[j]))
				return 0;
	return 1;
}
static int
hooks_unhook(void)
{
	return mak4_hook_remove(&uh) & mak4_hook_table_remove(pv[0].h, 5) &
	       mak4_hook_table_remove(pv[1].h, 5);
}
static int
release_prior(void)
{
	struct mak4_buttons_vp_contract vp;
	Method rm[3];
	int i, j;

	rm[0] = mak4_buttons_update_method();
	for (i = 0; i < 2; i++)
		rm[i + 1] = mak4_buttons_vp_named_contract(pv[i].n, &vp) ?
		                    vp.layout :
		                    0;
	for (j = 0; j < 3; j++)
		for (i = 0; rm[j] && i < 16; i++) {
			IMP p = MI(rm[j]);
			Dl_info di = { 0 };
			const char *b, *(*fn)(const char *, const char *);
			void *o;

			if (!dladdr((void *)p, &di) || !di.dli_fname)
				break;
			b = strrchr(di.dli_fname, '/');
			b = b ? b + 1 : di.dli_fname;
			if (strncmp(b, "window-buttons", 14) &&
			    strncmp(b, "buttons-", 8))
				break;
			if (!(o = dlopen(di.dli_fname,
			                 RTLD_NOW | RTLD_NOLOAD)))
				return 0;
			fn = (const char *(*)(const char *, const char *))
				dlsym(o, "mak4_buttons_call");
			if (fn)
				fn("release", "");
			dlclose(o);
			if (MI(rm[j]) == p)
				return 0;
		}
	return 1;
}
static int
btn_install(void)
{
	static const struct mak4_method_spec trk_ms[1] = {
		{ (IMP)hover_ev, "v@:@|mouseEntered: mouseExited:" },
	};
	char nm[64];
	struct mak4_buttons_vp_contract vp;
	Method um = mak4_buttons_update_method(), vm[2][5];
	int i, j;

	use_vp = 0, memset(vm, 0, sizeof(vm));
	for (i = 0; i < 2; i++) {
		pv[i].c = 0;
		if (mak4_buttons_vp_named_contract(pv[i].n, &vp)) {
			pv[i].c = objc_getClass(pv[i].n);
			memcpy(vm[i], &vp, sizeof(vm[i]));
			use_vp = 1;
		}
	}
	if (!use_vp && !um)
		return 0;
	snprintf(nm, sizeof(nm), "MAK4ButtonTracker_%lx",
	         (unsigned long)(uintptr_t)&btn_install);
	if (!trk && !(trk = mak4_define_class_spec("NSObject", nm, 0, trk_ms,
	                                           1, NULL)))
		return 0;
	CRM(trk, "mouseEntered:", (IMP)hover_ev);
	CRM(trk, "mouseExited:", (IMP)hover_ev);
	if (!release_prior())
		return 0;
	for (i = 0; i < 2; i++)
		for (j = 0; pv[i].c && j < 5; j++)
			mak4_hook_install(&pv[i].h[j], vm[i][j],
			                  vp_imps[i][j]);
	if (um)
		mak4_hook_install(&uh, um, (IMP)btn_upd);
	return 1;
}
static int
ready_to_unload(void)
{
	IMP ig;

	if (LD(en) || !hooks_unhook() || hooks_state(0))
		return 0;
	inst = 0;
	if (!trk)
		return 1;
	ig = MI(class_getInstanceMethod(objc_getClass("NSObject"),
	                                sel_registerName("self")));
	if (!ig)
		return 0;
	CRM(trk, "mouseEntered:", ig);
	CRM(trk, "mouseExited:", ig);
	return 1;
}
static void
runtime_release(void)
{
	ST(en, 0);
	if (inst) {
		if (hooks_unhook())
			inst = 0;
	} else {
		release_prior();
	}
	redraw_all(), clr_imgs();
	mak4_rel(trk_own), mak4_rel(ap_nms), mak4_rel(ap_dark);
	mak4_rel(s_btn), mak4_rel(s_ctr);
	trk_own = ap_nms = ap_dark = s_btn = s_ctr = nil;
	if (!LD(en))
		mak4_port_unload(0, ready_to_unload);
}
static int
runtime_handle(int ac, const char *const *av, struct mak4_port_buf *out)
{
	if (ac < 1)
		return R(1, "ERROR: usage: set ASSETDIR | restore | verify\n");
	if (!strcmp(av[0], "set")) {
		if (ac != 2)
			return R(1, "ERROR: set needs button dir\n");
		if (LD(en) && assets && !strcmp(assets, av[1]) &&
		    hooks_state(1))
			return R(0, "PASS: window buttons are styled "
			            "(already applied).\n");
		clr_imgs(), free(assets), assets = strdup(av[1]);
		if (!load_img(0, 0, 0, 1))
			return R(1, "ERROR: No button images in %s\n",
			         assets ? assets : "");
		if (!inst && !(inst = btn_install()))
			return R(1, "ERROR: Unsupported AppKit signature\n");
		ST(en, 1), redraw_all();
		return R(0, "PASS: window buttons are styled.\n");
	}
	if (!strcmp(av[0], "restore")) {
		runtime_release();
		return R(0, "PASS: window buttons are macOS's again.\n");
	}
	if (!strcmp(av[0], "verify"))
		return !LD(en) || !hooks_state(1) ?
		               R(1, "ERROR: Window buttons are macOS's\n") :
		               R(0, "PASS: window buttons are styled (%s).\n",
		                 assets ? assets : "");
	return R(1, "ERROR: Unknown command: %s\n", av[0]);
}
MAK4_PORT_EXPORT_CALL(mak4_buttons_call, "PASS: released window buttons.\n")
