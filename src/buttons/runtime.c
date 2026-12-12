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
#define V0(o, s) MSG(void, o, s)
#define V1(o, s, A, a) MSG1(void, o, s, A, a)
#define I0(o, s) MSG(id, o, s)
#define I1(o, s, A, a) MSG1(id, o, s, A, a)
#define B0(o, s) MSG(BOOL, o, s)
#define SL(s) sel_registerName(s)
#define NBU(v) I1(CLS("NSNumber"), "numberWithUnsignedInt:", unsigned, v)
#define CRM(c, s, i) class_replaceMethod(c, SL(s), i, "v@:@")
struct prov {
	const char *n;
	Class c;
	struct mak4_hook h[5];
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
static id trk_own, ap_dark, ap_nms;
static const char khov, ktrk, kdrw, kknd;
static IMP
porig(id s, SEL c)
{
	int i, j;
	for (i = 0; i < 2; i++)
		if (pv[i].c && MSG1(BOOL, s, "isKindOfClass:", Class, pv[i].c))
			for (j = 0; j < 5; j++)
				if (pv[i].h[j].method &&
				    method_getName(pv[i].h[j].method) == c)
					return pv[i].h[j].original;
	abort();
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
	if (tried[ix] = 1, !assets)
		return 0;
	snprintf(p, sizeof(p), "%s/%s_%s%s@%dx.png", assets, k_n[k], s_n[s],
	         d ? "_dark" : "", r ? 2 : 1);
	return imgs[ix] = mak4_image_load(p);
}
static void
redraw(id b, int n)
{
	id l = I0(b, "layer");
	V1(b, "setNeedsLayout:", BOOL, 1), V1(b, "setNeedsDisplay:", BOOL, 1);
	if (l)
		V0(l, "setNeedsDisplay");
	if (n) {
		V0(b, "layoutSubtreeIfNeeded");
		if (I0(b, "layer") && B0(b, "wantsUpdateLayer"))
			V0(b, "updateLayer");
	}
}
static void
hover_ev(id s, SEL c, id ev)
{
	id u = I0(I0(ev, "trackingArea"), "userInfo");
	id b = I0(I1(u, "objectForKey:", id, STR("button")),
	          "nonretainedObjectValue");
	id h = sel_isEqual(c, SL("mouseEntered:")) ? NBU(1) : nil;
	if ((void)s, b)
		AS(b, &khov, h), redraw(b, use_vp);
}
static int
render_btn(id cl, id v, id vp)
{
	id w, l, dr, c, bt, vl, inf, ta;
	int k = -1, dk, hi;
	unsigned ik, st, ix;
	double sc, cs;
	CGRect b;
	CGImageRef g;
	long j;
	if (!LD(en) || !v || !cl || !(w = I0(v, "window")))
		return 0;
	if ((c = AG(v, &kknd)))
		k = (int)MSG(unsigned, c, "unsignedIntValue");
	else
		for (j = 0; j < 3 && k < 0; j++)
			if (v == I1(w, "standardWindowButton:", long, j))
				AS(v, &kknd, NBU((unsigned)j)), k = (int)j;
	if (k < 0)
		return 0;
	if (!AG(v, &ktrk)) {
		if (!trk_own)
			trk_own = I0(I0((id)trk, "alloc"), "init");
		vl = I1(CLS("NSValue"), "valueWithNonretainedObject:", id, v);
		inf = MSG2(id, CLS("NSDictionary"),
		           "dictionaryWithObject:forKey:", id, vl, id,
		           STR("button"));
		ta = MSG4(id, I0(CLS("NSTrackingArea"), "alloc"),
		          "initWithRect:options:owner:userInfo:", CGRect,
		          CGRectZero, unsigned long, 0x281UL, id, trk_own, id,
		          inf);
		V1(v, "addTrackingArea:", id, ta), AS(v, &ktrk, ta);
		V0(ta, "release");
	}
	hi = AG(v, &khov) != nil;
	st = !B0(v, "isEnabled") || !B0(cl, "isEnabled")   ? 4 :
	     hi && B0(cl, "isHighlighted")                 ? 3 :
	     hi                                            ? 2 :
	     B0(w, "isKeyWindow") || B0(w, "isMainWindow") ? 0 :
	                                                     1;
	sc = MSG(double, w, "backingScaleFactor");
	if (!ap_nms) {
		id aq = (id)CFStringCreateWithCString(
			NULL, "NSAppearanceNameAqua", kCFStringEncodingUTF8);
		ap_dark = (id)CFStringCreateWithCString(
			NULL, "NSAppearanceNameDarkAqua",
			kCFStringEncodingUTF8);
		if (aq && ap_dark) {
			id arr[2] = { aq, ap_dark };
			ap_nms = MSG2(id, I0(CLS("NSArray"), "alloc"),
			              "initWithObjects:count:", id *, arr,
			              unsigned long, 2UL);
		}
		mak4_rel(aq);
		if (!ap_nms)
			mak4_rel(ap_dark), ap_dark = nil;
	}
	bt = ap_nms ? I1(I0(v, "effectiveAppearance"),
	                 "bestMatchFromAppearancesWithNames:", id, ap_nms) :
	              nil;
	dk = st == 1 || !ap_dark ||
	     !MSG1(BOOL, bt, "isEqualToString:", id, ap_dark);
	ik = k == 2 && (MSG(unsigned long, w, "styleMask") & 16384UL) ?
	             3u :
	             (unsigned)k;
	if (!(g = load_img(ik, st, dk, sc > 1.0)))
		return 0;
	if (vp && B0(vp, "hasSubviews"))
		V0(vp, "removeSubviews");
	if (!(l = I0(v, "layer"))) {
		V1(v, "setWantsLayer:", BOOL, 1);
		if (!(l = I0(v, "layer")))
			return 1;
	}
	b = MSG(CGRect, v, "bounds");
	cs = mak4_button_contents_scale((double)CGImageGetWidth(g),
	                                b.size.width, b.size.height, sc);
	ix = IDX(ik, st, dk, sc > 1.0), dr = AG(v, &kdrw);
	if (dr && MSG(unsigned, dr, "unsignedIntValue") == ix &&
	    I0(l, "contents") == (id)g &&
	    fabs(MSG(double, l, "contentsScale") - cs) < 1e-6)
		return 1;
	AS(v, &kdrw, NBU(ix)), V1(l, "setContents:", id, (id)g);
	V1(l, "setContentsScale:", double, cs);
	V1(l, "setContentsGravity:", id, STR("center"));
	return V1(l, "setMasksToBounds:", BOOL, 0), 1;
}
static int
vpr(id s)
{
	id cl = LD(en) && s ? I0(s, "buttonCell") : nil;
	return cl ? render_btn(cl, I0(cl, "controlView"), s) : 0;
}
static void
vp0(id s, SEL c)
{
	if (!vpr(s))
		((void (*)(id, SEL))porig(s, c))(s, c);
}
static void
vp1(id s, SEL c, BOOL a)
{
	if (!vpr(s))
		((void (*)(id, SEL, BOOL))porig(s, c))(s, c, a);
}
static void
btn_upd(id s, SEL c, CGRect f, id v)
{
	id vp = use_vp && MSG1(BOOL, s, "respondsToSelector:", SEL,
	                       SL("_visualProvider")) ?
	                I0(s, "_visualProvider") :
	                nil;
	if (!render_btn(s, v, vp))
		((void (*)(id, SEL, CGRect, id))uh.original)(s, c, f, v);
}
static void
redraw_all(void)
{
	static const void *const ks[4] = { &ktrk, &khov, &kdrw, &kknd };
	id ws = I0(I0(CLS("NSApplication"), "sharedApplication"), "windows");
	id w, b, a, l;
	unsigned long i, n = mak4_count(ws);
	int on = LD(en) != 0, k;
	long j;
	double sc;
	for (i = 0; i < n; i++)
		for (w = mak4_at(ws, i), j = 0; j < 3; j++) {
			if (!(b = I1(w, "standardWindowButton:", long, j)))
				continue;
			if (!on) {
				a = AG(b, &ktrk), l = I0(b, "layer");
				sc = MSG(double, w, "backingScaleFactor");
				if (a)
					V1(b, "removeTrackingArea:", id, a);
				for (k = 0; k < 4; k++)
					AS(b, ks[k], nil);
				if (l) {
					V1(l, "setContents:", id, nil);
					V1(l, "setContentsScale:", double,
					   sc > 0.0 ? sc : 1.0);
					V1(l, "setContentsGravity:", id,
					   STR("resize"));
				}
			}
			redraw(b, 1);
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
	int i, j, ok = mak4_hook_remove(&uh);
	for (i = 0; i < 2; i++)
		for (j = 0; j < 5; j++)
			if (!mak4_hook_remove(&pv[i].h[j]))
				ok = 0;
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
			if (dlclose(o), MI(rm[j]) == p)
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
	use_vp = 0, memset(vm, 0, sizeof(vm));
	for (i = 0; i < 2; i++)
		if (pv[i].c = 0, mak4_buttons_vp_named_contract(pv[i].n, &vp))
			pv[i].c = objc_getClass(pv[i].n),
			memcpy(vm[i], &vp, sizeof(vm[i])), use_vp = 1;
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
	CRM(trk, "mouseEntered:", (IMP)hover_ev);
	CRM(trk, "mouseExited:", (IMP)hover_ev);
	if (!release_prior())
		return 0;
	for (i = 0; i < 2; i++)
		for (j = 0; pv[i].c && j < 5; j++)
			mak4_hook_install(&pv[i].h[j], vm[i][j],
			                  j == 3 ? (IMP)vp1 : (IMP)vp0);
	return um ? mak4_hook_install(&uh, um, (IMP)btn_upd) : (void)0, 1;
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
	                                SL("self")));
	return ig ? (CRM(trk, "mouseEntered:", ig),
	             CRM(trk, "mouseExited:", ig), 1) :
	            0;
}
static void
runtime_release(void)
{
	ST(en, 0);
	if (inst) {
		if (hooks_unhook())
			inst = 0;
	} else
		release_prior();
	redraw_all(), clr_imgs();
	mak4_rel(trk_own), trk_own = nil;
	mak4_rel(ap_nms), mak4_rel(ap_dark), ap_nms = ap_dark = nil;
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
	if (!strcmp(av[0], "restore"))
		return runtime_release(),
		       R(0, "PASS: window buttons are macOS's again.\n");
	if (!strcmp(av[0], "verify"))
		return !LD(en) || !hooks_state(1) ?
		               R(1, "ERROR: Window buttons are macOS's\n") :
		               R(0, "PASS: window buttons are styled (%s).\n",
		                 assets ? assets : "");
	return R(1, "ERROR: Unknown command: %s\n", av[0]);
}
MAK4_PORT_EXPORT_CALL(mak4_buttons_call, "PASS: released window buttons.\n")
