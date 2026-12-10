#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CGGeometry.h>
#include <dlfcn.h>
#include <float.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../objc-hook.h"
#include "../objc.h"
#include "status-model.h"

#define S(x) sel_registerName(x)
#define C(x) objc_getClass(x)
#define K(s) S("mak4SM_" s)
#define PK S("mak4StatusModelPaused")
#define AS(w, k) mak4_assoc((w), K(k))
#define SAS(w, k, v) mak4_setassoc((w), K(k), (v))
#define WN(w) ML((w), "windowNumber")
#define STRIP(p) ptrauth_strip((void *)(p), ptrauth_key_function_pointer)
#define IV(o, c, n) object_getIvar((o), class_getInstanceVariable((c), (n)))
#define AT(d)                                      \
        MV1(MC("NSProcessInfo", "processInfo"),    \
            (d) ? "disableAutomaticTermination:" : \
                  "enableAutomaticTermination:",   \
            id, (id)CFSTR("mak4 custom status models"))
#define KD(o, c) mak4_kind((o), (c))

static struct mak4_hook awh, vsh, lyh;
static int term;
struct snap {
	id v;
	CFArrayRef k;
};

static void
srel(struct snap *s)
{
	if (s->k)
		CFRelease(s->k);
	CFRelease(s->v);
}

static void
ntree(id v, SEL s)
{
	if (!v || !s)
		return;
	{
		struct snap sp
			__attribute__((cleanup(srel))) = { (id)CFRetain(v),
			                                   0 };
		CFArrayRef ks = (CFArrayRef)MID(v, "subviews");
		CFIndex i;
		if (ks && CFArrayGetCount(ks) &&
		    !(sp.k = CFArrayCreateCopy(NULL, ks)))
			abort();
		if (MSG1(BOOL, v, "respondsToSelector:", SEL, s))
			((void (*)(id, SEL))objc_msgSend)(v, s);
		for (i = 0; sp.k && i < CFArrayGetCount(sp.k); i++)
			ntree((id)CFArrayGetValueAtIndex(sp.k, i), s);
	}
}

static Method
admit(Class cls, const char *nm, const char *enc, int meta, const char *sym)
{
	Class app = C("NSApplication");
	const char *p = app ? class_getImageName(app) : NULL;
	Method m;
	const void *cd;
	Dl_info im;
	if (!cls || !p)
		return NULL;
	m = meta ? class_getClassMethod(cls, S(nm)) :
	           class_getInstanceMethod(cls, S(nm));
	if (!m || strcmp(method_getTypeEncoding(m), enc))
		return NULL;
	cd = STRIP(method_getImplementation(m));
	if (!dladdr(cd, &im) || strcmp(im.dli_fname, p) ||
	    (sym && (im.dli_saddr != cd || !im.dli_sname ||
	             strcmp(im.dli_sname, sym))))
		return NULL;
	return m;
}

static id
geto(id o, const char *nm)
{
	SEL s = S(nm);
	Method m = o ? class_getInstanceMethod(object_getClass(o), s) : NULL;
	return m && !strcmp(method_getTypeEncoding(m), "@16@0:8") ?
	               ((id (*)(id, SEL))objc_msgSend)(o, s) :
	               0;
}

static int
dwin(id it, id w)
{
	Method m;
	SEL tm = S("_termWindowIfOwner");
	if (!KD(w, "NSStatusBarWindow") || geto(w, "statusItem") != it ||
	    MB(w, "isVisible"))
		return 0;
	if (WN(w) < 0)
		return 1;
	m = admit(C("NSWindow"), "_termWindowIfOwner", "v16@0:8", 0, NULL);
	if (!m || m != class_getInstanceMethod(object_getClass(w), tm))
		return 0;
	return ((void (*)(id, SEL))objc_msgSend)(w, tm), WN(w) == -1;
}

static int
sweep(id it, id ret, int hold)
{
	CFArrayRef ws = CFArrayCreateCopy(
		NULL, (CFArrayRef)MID(MC("NSApplication", "sharedApplication"),
		                      "windows"));
	CFIndex i;
	id w;
	int r = 1;
	if (!ws)
		return 0;
	CFAutorelease(ws);
	for (i = 0; i < CFArrayGetCount(ws); i++) {
		w = (id)CFArrayGetValueAtIndex(ws, i);
		if (w == ret || geto(w, "statusItem") != it)
			continue;
		if (hold ? (!mak4_status_model_hold(w) || !dwin(it, w)) :
		           (KD(w, "NSStatusBarWindow") && !dwin(it, w)))
			r = 0;
	}
	return r;
}

int
mak4_status_contract(void)
{
	Class cls = C("NSStatusItem");
	Method m =
		admit(cls, "_window", "@16@0:8", 0, "-[NSStatusItem _window]");
	const uint32_t *cd;
	ptrdiff_t off;
	struct mak4_ivar_desc iv[2] = {
		{ 0, "_fWindow", "@\"NSStatusBarWindow\"", 0, NULL, &off },
		{ 0, "_fView", "@\"NSView\"", 0, NULL, NULL },
	};
	if (!m || class_getInstanceVariable(cls, "_cgsItem") ||
	    !mak4_bind_ivars(&cls, iv, 2))
		return 0;
	cd = STRIP(method_getImplementation(m));
	return (cd[0] & 0xffc003ffu) == 0xf9400000u &&
	       (ptrdiff_t)((cd[0] >> 10) & 0xfffu) * 8 == off &&
	       (cd[1] & 0xfc000000u) == 0x14000000u;
}

void *
mak4_status_native_items(void)
{
	Class bar = C("NSStatusBar");
	Ivar iv;
	id ow, its, ls;
	unsigned long i, n;
	if (!pthread_main_np() ||
	    !admit(bar, "systemStatusBar", "@16@0:8", 1, NULL) ||
	    !admit(bar, "_statusItems", "@16@0:8", 0, NULL) ||
	    !(iv = class_getInstanceVariable(bar, "_items")) ||
	    strcmp(ivar_getTypeEncoding(iv), "@\"NSPointerArray\""))
		return NULL;
	ow = MID((id)bar, "systemStatusBar");
	if (!KD(ow, "NSStatusBar") ||
	    !admit(object_getClass(ow), "_statusItems", "@16@0:8", 0, NULL))
		return NULL;
	its = MID(ow, "_statusItems");
	if (!KD(its, "NSPointerArray") || its != object_getIvar(ow, iv) ||
	    !KD((ls = MID(its, "allObjects")), "NSArray"))
		return NULL;
	for (i = 0, n = mak4_count(ls); i < n; i++)
		if (!KD(mak4_at(ls, i), "NSStatusItem"))
			return NULL;
	return ls;
}

int
mak4_status_dispose_backings(void *val, void *ret)
{
	id it = val;
	Class b = C("NSStatusItem");
	int r = 1;
	if (!pthread_main_np() || !KD(it, "NSStatusItem") ||
	    !mak4_status_contract())
		return 0;
	if (!KD(IV(it, b, "_fView"), "NSView"))
		return -1;
	if (IV(it, b, "_fWindow"))
		return 0;
	if (ret && !dwin(it, ret))
		r = 0;
	return sweep(it, ret, 0) ? r : 0;
}

int
mak4_status_window_term(void *it, void *w)
{
	return pthread_main_np() && mak4_status_contract() && dwin(it, w);
}

double
mak4_status_preferred_position(void *it)
{
	static int ad = -1;
	float p;
	if (ad < 0)
		ad = mak4_method(C("NSStatusItem"), "_savedPreferredPosition",
		                 "f16@0:8", 0) &&
		     mak4_status_contract();
	if (!ad || !it)
		return HUGE_VAL;
	p = MSG(float, it, "_savedPreferredPosition");
	return isfinite(p) && p < FLT_MAX ? p : HUGE_VAL;
}

static void
h_ly(id s, SEL c)
{
	if (!mak4_status_model_context(s))
		((void (*)(id, SEL))lyh.original)(s, c);
}

static BOOL
h_vs(id s, SEL c)
{
	id v = AS(s, "ctx");
	return v ? v == (id)kCFBooleanTrue :
	           ((BOOL (*)(id, SEL))vsh.original)(s, c);
}

static void
h_aw(id s, SEL c)
{
	if (mak4_assoc(s, PK) != (id)kCFBooleanTrue)
		((void (*)(id, SEL))awh.original)(s, c);
}

int
mak4_status_model_context(void *w)
{
	return vsh.method && AS(w, "ctx") != nil;
}

void
mak4_status_model_detach(void *w)
{
	id rt, ct;
	CFDataRef sv;
	CGRect f;
	if (!w)
		return;
	rt = AS(w, "root"), ct = AS(w, "cont"), SAS(w, "ctx", nil);
	if (rt)
		MV(rt, "removeFromSuperview");
	if (ct)
		MV(ct, "removeFromSuperview");
	SAS(w, "root", nil), SAS(w, "cont", nil);
	if ((sv = (CFDataRef)AS(w, "frame")))
		CFDataGetBytes(sv, CFRangeMake(0, sizeof(f)), (UInt8 *)&f),
			SAS(w, "frame", nil),
			MV2(w, "setFrame:display:", CGRect, f, BOOL, NO);
}

int
mak4_status_model_attach(void *w, void *v)
{
	static const char *const an[4] = { "widthAnchor", "heightAnchor",
	                                   "centerXAnchor", "centerYAnchor" };
	static const char ls[] =
		"-[NSWindow(NSConstraintBasedLayoutInternal) "
		"_changeWindowFrameFromConstraintsIfNecessary]";
	id cnt, ct, c[4];
	CFArrayRef act;
	CFDataRef sv;
	Method lm;
	CGRect f, nat;
	size_t i;
	if (!w || !v || !pthread_main_np() ||
	    mak4_assoc(w, PK) != (id)kCFBooleanTrue || WN(w) != -1)
		return 0;
	if (!vsh.method && !mak4_hook_admit(&vsh, "NSWindow", "isVisible",
	                                    "B16@0:8", 0, 0, (IMP)h_vs))
		return 0;
	if (lyh.method) {
		if (method_getImplementation(lyh.method) != (IMP)h_ly)
			return 0;
	} else if (!(lm = admit(C("NSWindow"),
	                        "_changeWindowFrameFromConstraintsIfNecessary",
	                        "v16@0:8", 0, ls))) {
		return 0;
	} else {
		mak4_hook_install(&lyh, lm, (IMP)h_ly);
	}
	if (!(cnt = MID(w, "contentView")))
		return 0;
	if (AS(w, "root") == v)
		return MID(v, "window") == w;
	mak4_status_model_detach(w);
	f = mak4_frame(v), f.origin = CGPointZero;
	ct = mak4_ar(
		MSG1(id, MC("NSView", "alloc"), "initWithFrame:", CGRect, f));
	nat = mak4_frame(w);
	if (!ct ||
	    !(sv = CFDataCreate(NULL, (const UInt8 *)&nat, sizeof(nat))))
		return 0;
	SAS(w, "frame", (id)sv), CFRelease(sv), SAS(w, "cont", ct);
	SAS(w, "root", v), SAS(w, "ctx", (id)kCFBooleanTrue);
	MV1(cnt, "addSubview:", id, ct), MV1(ct, "addSubview:", id, v);
	MV1(v, "setTranslatesAutoresizingMaskIntoConstraints:", BOOL, NO);
	for (i = 0; i < 4; i++)
		c[i] = MSG1(id, MID(v, an[i]), "constraintEqualToAnchor:", id,
		            MID(ct, an[i]));
	if (!(act = CFArrayCreate(NULL, (const void **)c, 4,
	                          &kCFTypeArrayCallBacks)))
		return mak4_status_model_detach(w), 0;
	CFAutorelease(act);
	MV1(CLS("NSLayoutConstraint"), "activateConstraints:", id, (id)act);
	if (MID(v, "window") != w || WN(w) != -1)
		return mak4_status_model_detach(w), 0;
	return 1;
}

void
mak4_status_model_place(void *w, double x, double y, double wd, double ht)
{
	id rt, ct, scr, pv, cur;
	CGRect f, t = CGRectMake(x, y, wd, ht);
	double sc;
	if (!mak4_status_model_context(w))
		return;
	rt = AS(w, "root"), ct = AS(w, "cont");
	if (!CGRectEqualToRect(mak4_frame(w), t))
		MV2(w, "setFrame:display:", CGRect, t, BOOL, NO);
	f = mak4_frame(rt);
	f.origin =
		CGPointMake((wd - f.size.width) / 2, (ht - f.size.height) / 2);
	if (!CGRectEqualToRect(f, mak4_frame(ct)))
		mak4_setframe(ct, f);
	if ((scr = mak4_screen_for_rect(t)) &&
	    (sc = MD(scr, "backingScaleFactor")) > 0 &&
	    (!(pv = AS(w, "scale")) || mak4_double(pv) != sc)) {
		SAS(w, "scale", mak4_number(sc));
		if (pv)
			ntree(rt, S("viewDidChangeBackingProperties"));
	}
	if ((cur = MID(w, "effectiveAppearance")) &&
	    (pv = AS(w, "app")) != cur) {
		SAS(w, "app", cur);
		if (pv)
			ntree(rt, S("viewDidChangeEffectiveAppearance"));
	}
}

int
mak4_status_model_input(void *v, double *x, double *y)
{
	id w = MID(v, "window");
	CGPoint p;
	if (!mak4_status_model_context(w))
		return 1;
	if (AS(w, "ctx") != (id)kCFBooleanTrue)
		return 0;
	p = MSG2(CGPoint, v, "convertPoint:toView:", CGPoint,
	         CGPointMake(*x, *y), id, nil);
	return *x = p.x, *y = p.y, 1;
}

void
mak4_status_model_show(void *v, int sh)
{
	id w = MID(v, "window"), fl;
	if (!mak4_status_model_context(w))
		return;
	fl = (id)(sh && mak4_visible(MID(w, "statusItem")) ? kCFBooleanTrue :
	                                                     kCFBooleanFalse);
	if (AS(w, "ctx") != fl)
		SAS(w, "ctx", fl);
}

void *
mak4_status_model_hit(void *v, double x, double y)
{
	id h;
	CGPoint p = CGPointMake(x, y);
	if (mak4_status_model_context(MID(v, "window")))
		p = MSG2(CGPoint, v, "convertPoint:toView:", CGPoint, p, id,
		         MID(v, "superview"));
	return (h = MSG1(id, v, "hitTest:", CGPoint, p)) ? h : v;
}

void
mak4_status_model_align(void *v, double x, double y)
{
	id w = MID(v, "window"), ct;
	CGRect f, nx;
	if (!mak4_status_model_context(w))
		return;
	ct = AS(w, "cont"), f = nx = mak4_frame(ct);
	nx.origin = CGPointMake(x, y);
	if (!CGRectEqualToRect(f, nx))
		mak4_setframe(ct, nx);
}

int
mak4_status_model_hold(void *val)
{
	id w = val;
	Method m, b;
	IMP imp;
	Class cls;
	if (!w || !pthread_main_np() || !mak4_status_contract())
		return 0;
	for (cls = object_getClass(w); cls && cls != C("NSStatusBarWindow");
	     cls = class_getSuperclass(cls))
		;
	if (!cls || !(m = mak4_method(object_getClass(w), "_commonAwake",
	                              "v16@0:8", 0)))
		return 0;
	imp = method_getImplementation(m);
	if (!awh.method) {
		b = admit(C("NSWindow"), "_commonAwake", "v16@0:8", 0,
		          "-[NSWindow _commonAwake]");
		if (!b || method_getImplementation(b) != imp)
			return 0;
		mak4_hook_install(&awh, b, (IMP)h_aw);
	} else if (imp != (IMP)h_aw) {
		return 0;
	}
	if (!term)
		AT(1), term = 1;
	return mak4_status_model_pause(w), 1;
}

void *
mak4_status_model_create(void *it)
{
	id w;
	if (!it || !pthread_main_np() || !mak4_status_contract() ||
	    !(w = MC("NSStatusBarWindow", "alloc")))
		return NULL;
	if (!mak4_status_model_hold(w))
		return MV(w, "release"), NULL;
	if (!(w = mak4_ar(MSG1(id, w, "initForStatusItem:", id, (id)it))))
		return NULL;
	if (WN(w) != -1 && (mak4_status_model_dispose(it, w), WN(w) != -1))
		return mak4_status_model_forget(w), NULL;
	return w;
}

int
mak4_status_model_dispose(void *it, void *ret)
{
	if (!it || !ret || !pthread_main_np() || !mak4_status_contract() ||
	    IV(it, C("NSStatusItem"), "_fWindow") || !dwin(it, ret))
		return 0;
	return sweep(it, ret, 1);
}

void
mak4_status_model_awake(void *w)
{
	if (!w || !mak4_assoc(w, PK))
		return;
	mak4_status_model_detach(w), mak4_setassoc(w, PK, (id)kCFBooleanFalse);
	if (awh.original)
		((void (*)(id, SEL))awh.original)(w, S("_commonAwake"));
	else
		MV(w, "_commonAwake");
}

void
mak4_status_model_pause(void *w)
{
	mak4_setassoc(w, PK, (id)kCFBooleanTrue);
}

void
mak4_status_model_forget(void *w)
{
	mak4_status_model_detach(w), mak4_setassoc(w, PK, nil);
}

void
mak4_status_model_unhook(void)
{
	mak4_hook_remove(&lyh), mak4_hook_remove(&vsh), mak4_hook_remove(&awh);
	if (term)
		AT(0), term = 0;
}

int
mak4_status_model_ready(void)
{
	return !awh.method && !vsh.method && !term;
}

int
mak4_status_view_requires_window(void *val)
{
	static const char *const sn[6] = { "NSView",      "NSControl",
	                                   "NSButton",    "NSStatusBarButton",
	                                   "NSImageView", "NSTextField" };
	static const char *const ss[4] = {
		"viewDidMoveToWindow",
		"viewWillMoveToWindow:", "viewDidChangeBackingProperties",
		"viewDidChangeEffectiveAppearance"
	};
	id v = val;
	Class cls, st[6], bs = C("NSView");
	const char *nm, *im, *ap = bs ? class_getImageName(bs) : NULL;
	Method m;
	SEL s;
	CFArrayRef ks;
	CFIndex j;
	size_t i, k;
	if (!v)
		return 0;
	s = S("mak4WindowlessTrayView");
	m = class_getInstanceMethod(object_getClass(v), s);
	if (m && !strcmp(method_getTypeEncoding(m), "B16@0:8") &&
	    ((BOOL (*)(id, SEL))objc_msgSend)(v, s))
		return 0;
	cls = object_getClass(v);
	nm = cls ? class_getName(cls) : NULL;
	im = cls ? class_getImageName(cls) : NULL;
	if (cls && !(nm && im && ap && !strcmp(im, ap) &&
	             strstr(nm, "_NSCoreHostingView"))) {
		for (k = 0; k < 6; k++)
			if (cls == (st[k] = C(sn[k])))
				goto sub;
		for (i = 0; i < 4; i++) {
			IMP imp = class_getMethodImplementation(cls,
			                                        s = S(ss[i]));
			int kn = !imp;
			for (k = 0; k < 6 && !kn; k++)
				kn = imp ==
				     class_getMethodImplementation(st[k], s);
			if (!kn)
				return 1;
		}
	}
sub:
	for (; cls; cls = class_getSuperclass(cls))
		if (strstr(class_getName(cls), "NSHostingView"))
			return 1;
	ks = (CFArrayRef)MID(v, "subviews");
	for (j = 0; ks && j < CFArrayGetCount(ks); j++)
		if (mak4_status_view_requires_window(
			    (void *)CFArrayGetValueAtIndex(ks, j)))
			return 1;
	return 0;
}
