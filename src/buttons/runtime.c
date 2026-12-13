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
#define MS0(R, o, k) ((R (*)(id, SEL))objc_msgSend)((id)(o), sel[k])
#define MS1(R, o, k, T, a) \
        ((R (*)(id, SEL, T))objc_msgSend)((id)(o), sel[k], (a))
#define CRM(c, s, i) class_replaceMethod((c), (s), (i), "v@:@")
enum {
	S_WIN,
	S_STDBTN,
	S_ENABLED,
	S_HILITE,
	S_KEY,
	S_MAIN,
	S_SCALE,
	S_EFFAPP,
	S_BESTMATCH,
	S_EQSTR,
	S_STYLE,
	S_HASSUB,
	S_RMSUB,
	S_LAYER,
	S_WANTSLAYER,
	S_BOUNDS,
	S_CONTENTS,
	S_CSCALE,
	S_SETCONTENTS,
	S_SETCSCALE,
	S_SETCGRAV,
	S_SETMASKS,
	S_BTNCELL,
	S_CTRLVIEW,
	S_RESPONDS,
	S_VISPROV,
	S_NEEDSLAYOUT,
	S_NEEDSDISPLAY,
	S_LNEEDSDISPLAY,
	S_ENTER,
	S_EXIT,
	S_TRKAREA,
	S_USERINFO,
	S_OBJKEY,
	S_NONRET,
	S_TRKAREAS,
	S_OWNER,
	S_RMTRK,
	S_ADDTRK,
	S_COUNT
};
static const char *const sel_names[S_COUNT] = {
	"window",
	"standardWindowButton:",
	"isEnabled",
	"isHighlighted",
	"isKeyWindow",
	"isMainWindow",
	"backingScaleFactor",
	"effectiveAppearance",
	"bestMatchFromAppearancesWithNames:",
	"isEqualToString:",
	"styleMask",
	"hasSubviews",
	"removeSubviews",
	"layer",
	"setWantsLayer:",
	"bounds",
	"contents",
	"contentsScale",
	"setContents:",
	"setContentsScale:",
	"setContentsGravity:",
	"setMasksToBounds:",
	"buttonCell",
	"controlView",
	"respondsToSelector:",
	"_visualProvider",
	"setNeedsLayout:",
	"setNeedsDisplay:",
	"setNeedsDisplay",
	"mouseEntered:",
	"mouseExited:",
	"trackingArea",
	"userInfo",
	"objectForKey:",
	"nonretainedObjectValue",
	"trackingAreas",
	"owner",
	"removeTrackingArea:",
	"addTrackingArea:"
};
struct prov {
	const char *n;
	Class c;
	struct mak4_hook h[5];
};
struct btn_st {
	int kind;
	unsigned drawn;
	unsigned char has_trk, hover, has_draw;
};
static dispatch_once_t sel_once;
static SEL sel[S_COUNT];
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
static void
init_sels_cb(void *ctx)
{
	int i;

	(void)ctx;
	for (i = 0; i < S_COUNT; i++)
		sel[i] = sel_registerName(sel_names[i]);
}
static void
init_sels(void)
{
	dispatch_once_f(&sel_once, NULL, init_sels_cb);
}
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
		if (v == MS1(id, w, S_STDBTN, long, j))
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
		imgs[i] = 0;
		tried[i] = 0;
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
	id l = MS0(id, b, S_LAYER);

	MS1(void, b, S_NEEDSLAYOUT, BOOL, 1);
	MS1(void, b, S_NEEDSDISPLAY, BOOL, 1);
	if (l)
		MS0(void, l, S_LNEEDSDISPLAY);
}
static void
hover_ev(id s, SEL c, id ev)
{
	id u, b;
	struct btn_st *bs;

	(void)s;
	if (!LD(en) || !s_btn)
		return;
	u = MS0(id, MS0(id, ev, S_TRKAREA), S_USERINFO);
	b = MS0(id, MS1(id, u, S_OBJKEY, id, s_btn), S_NONRET);
	if (!b || !(bs = get_btn_st(b, nil, 0)))
		return;
	bs->hover = (unsigned char)sel_isEqual(c, sel[S_ENTER]);
	redraw(b);
}
static int
render_btn(id cl, id v, id vp)
{
	id w, l, bt, vl, inf, ta;
	struct btn_st *bs;
	int k, dk, hi;
	unsigned ik, st, ix;
	double sc, cs;
	CGRect b;
	CGImageRef g;

	if (!LD(en) || !v || !cl || !(w = MS0(id, v, S_WIN)))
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
		MS1(void, v, S_ADDTRK, id, ta);
		MV(ta, "release");
		bs->has_trk = 1;
	}
	hi = bs->hover != 0;
	st = !MS0(BOOL, v, S_ENABLED) || !MS0(BOOL, cl, S_ENABLED) ? 4 :
	     hi && MS0(BOOL, cl, S_HILITE)                         ? 3 :
	     hi                                                    ? 2 :
	     MS0(BOOL, w, S_KEY) || MS0(BOOL, w, S_MAIN)           ? 0 :
	                                                             1;
	sc = MS0(double, w, S_SCALE);
	if (st == 1) {
		dk = 1;
	} else {
		if (!ap_nms) {
			id aq = mk_cstr("NSAppearanceNameAqua");

			ap_dark = mk_cstr("NSAppearanceNameDarkAqua");
			if (aq && ap_dark) {
				id arr[2] = { aq, ap_dark };

				ap_nms = MSG2(id, MID(CLS("NSArray"), "alloc"),
				              "initWithObjects:count:", id *,
				              arr, unsigned long, 2UL);
			}
			mak4_rel(aq);
			if (!ap_nms) {
				mak4_rel(ap_dark);
				ap_dark = nil;
			}
		}
		bt = ap_nms ? MS1(id, MS0(id, v, S_EFFAPP), S_BESTMATCH, id,
		                  ap_nms) :
		              nil;
		dk = !ap_dark || !MS1(BOOL, bt, S_EQSTR, id, ap_dark);
	}
	ik = k == 2 && (MS0(unsigned long, w, S_STYLE) & 16384UL) ?
	             3u :
	             (unsigned)k;
	if (!(g = load_img(ik, st, dk, sc > 1.0)))
		return 0;
	if (vp && MS0(BOOL, vp, S_HASSUB))
		MS0(void, vp, S_RMSUB);
	if (!(l = MS0(id, v, S_LAYER))) {
		MS1(void, v, S_WANTSLAYER, BOOL, 1);
		if (!(l = MS0(id, v, S_LAYER)))
			return 1;
	}
	b = MS0(CGRect, v, S_BOUNDS);
	cs = mak4_button_contents_scale((double)CGImageGetWidth(g),
	                                b.size.width, b.size.height, sc);
	ix = IDX(ik, st, dk, sc > 1.0);
	if (bs->has_draw && bs->drawn == ix &&
	    MS0(id, l, S_CONTENTS) == (id)g &&
	    fabs(MS0(double, l, S_CSCALE) - cs) < 1e-6)
		return 1;
	if (!s_ctr)
		s_ctr = mk_cstr("center");
	bs->has_draw = 1;
	bs->drawn = ix;
	MS1(void, l, S_SETCONTENTS, id, (id)g);
	MS1(void, l, S_SETCSCALE, double, cs);
	MS1(void, l, S_SETCGRAV, id, s_ctr);
	MS1(void, l, S_SETMASKS, BOOL, 0);
	return 1;
}
static int
vpr(id s)
{
	id cl = LD(en) && s ? MS0(id, s, S_BTNCELL) : nil;

	return cl ? render_btn(cl, MS0(id, cl, S_CTRLVIEW), s) : 0;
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
	id vp = use_vp && MS1(BOOL, s, S_RESPONDS, SEL, sel[S_VISPROV]) ?
	                MS0(id, s, S_VISPROV) :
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

	init_sels();
	ws = MID(MC("NSApplication", "sharedApplication"), "windows");
	n = mak4_count(ws);
	for (i = 0; i < n; i++)
		for (w = mak4_at(ws, i), j = 0; j < 3; j++) {
			if (!(b = MS1(id, w, S_STDBTN, long, j)))
				continue;
			if (!on) {
				if (trk_own) {
					tas = MS0(id, b, S_TRKAREAS);
					tn = mak4_count(tas);
					for (ti = tn; ti-- > 0;) {
						ta = mak4_at(tas, ti);
						if (MS0(id, ta, S_OWNER) ==
						    trk_own)
							MS1(void, b, S_RMTRK,
							    id, ta);
					}
				}
				AS(b, &kst, nil);
				if ((l = MS0(id, b, S_LAYER))) {
					sc = MS0(double, w, S_SCALE);
					MS1(void, l, S_SETCONTENTS, id, nil);
					MS1(void, l, S_SETCSCALE, double,
					    sc > 0.0 ? sc : 1.0);
					MS1(void, l, S_SETCGRAV, id,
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
	int ok = mak4_hook_remove(&uh);

	ok &= mak4_hook_table_remove(pv[0].h, 5);
	ok &= mak4_hook_table_remove(pv[1].h, 5);
	return ok;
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
	char nm[64];
	struct mak4_buttons_vp_contract vp;
	Method um = mak4_buttons_update_method(), vm[2][5];
	int i, j;

	init_sels();
	use_vp = 0;
	memset(vm, 0, sizeof(vm));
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
	if (!trk && !(trk = objc_lookUpClass(nm))) {
		if (!(trk = objc_allocateClassPair(objc_getClass("NSObject"),
		                                   nm, 0)))
			return 0;
		objc_registerClassPair(trk);
	}
	CRM(trk, sel[S_ENTER], (IMP)hover_ev);
	CRM(trk, sel[S_EXIT], (IMP)hover_ev);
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
	CRM(trk, sel[S_ENTER], ig);
	CRM(trk, sel[S_EXIT], ig);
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
	redraw_all();
	clr_imgs();
	mak4_rel(trk_own);
	mak4_rel(ap_nms);
	mak4_rel(ap_dark);
	mak4_rel(s_btn);
	mak4_rel(s_ctr);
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
		clr_imgs();
		free(assets);
		assets = strdup(av[1]);
		if (!load_img(0, 0, 0, 1))
			return R(1, "ERROR: No button images in %s\n",
			         assets ? assets : "");
		if (!inst && !(inst = btn_install()))
			return R(1, "ERROR: Unsupported AppKit signature\n");
		ST(en, 1);
		redraw_all();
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
