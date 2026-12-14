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
#include "image-uuid.h"
#include "status-model.h"

static void
at_term(int d)
{
	CFStringRef r = CFStringCreateWithCString(
		0, "mak4 custom status models", kCFStringEncodingUTF8);
	if (r) {
		MSG1_SEL(void, MC("NSProcessInfo", "processInfo"),
		         d ? MAK4_SEL("disableAutomaticTermination:") :
		             MAK4_SEL("enableAutomaticTermination:"),
		         id, (id)r);
		CFRelease(r);
	}
}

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
admit(Class cls, const char *name, const char *encoding, int meta,
      const char *symbol)
{
	Method method;
	IMP implementation;
	const void *address;
	Dl_info image;

	if (meta)
		cls = object_getClass((id)cls);
	method = mak4_method(cls, name, encoding, 0);
	if (!method)
		return NULL;
	/* Check the current implementation even after a previous lookup. */
	implementation = method_getImplementation(method);
	if (!mak4_appkit_implementation(implementation))
		return NULL;
	if (!symbol)
		return method;
	address = ptrauth_strip((void *)implementation,
	                        ptrauth_key_function_pointer);
	if (!dladdr(address, &image) || image.dli_saddr != address ||
	    !image.dli_sname || strcmp(image.dli_sname, symbol))
		return NULL;
	return method;
}

static id
geto(id o, const char *nm)
{
	SEL s = sel_registerName(nm);
	Method m = o ? class_getInstanceMethod(object_getClass(o), s) : NULL;
	return m && !strcmp(method_getTypeEncoding(m), "@16@0:8") ?
	               ((id (*)(id, SEL))objc_msgSend)(o, s) :
	               0;
}

static int
dwin(id it, id w)
{
	Method m;
	SEL tm = sel_registerName("_termWindowIfOwner");
	if (!mak4_kind(w, "NSStatusBarWindow") ||
	    geto(w, "statusItem") != it || MB(w, "isVisible"))
		return 0;
	if (ML(w, "windowNumber") < 0)
		return 1;
	m = admit(objc_getClass("NSWindow"), "_termWindowIfOwner", "v16@0:8",
	          0, NULL);
	if (!m || m != class_getInstanceMethod(object_getClass(w), tm))
		return 0;
	((void (*)(id, SEL))objc_msgSend)(w, tm);
	return ML(w, "windowNumber") == -1;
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
		           (mak4_kind(w, "NSStatusBarWindow") && !dwin(it, w)))
			r = 0;
	}
	return r;
}

int
mak4_status_contract(void)
{
	Class cls = objc_getClass("NSStatusItem");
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
	cd = ptrauth_strip((void *)method_getImplementation(m),
	                   ptrauth_key_function_pointer);
	return (cd[0] & 0xffc003ffu) == 0xf9400000u &&
	       (ptrdiff_t)((cd[0] >> 10) & 0xfffu) * 8 == off &&
	       (cd[1] & 0xfc000000u) == 0x14000000u;
}

void *
mak4_status_native_items(void)
{
	Class bar = objc_getClass("NSStatusBar");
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
	if (!mak4_kind(ow, "NSStatusBar") ||
	    !admit(object_getClass(ow), "_statusItems", "@16@0:8", 0, NULL))
		return NULL;
	its = MID(ow, "_statusItems");
	if (!mak4_kind(its, "NSPointerArray") ||
	    its != object_getIvar(ow, iv) ||
	    !mak4_kind(((ls = MID(its, "allObjects"))), "NSArray"))
		return NULL;
	for (i = 0, n = mak4_count(ls); i < n; i++)
		if (!mak4_kind(mak4_at(ls, i), "NSStatusItem"))
			return NULL;
	return ls;
}

int
mak4_status_dispose_backings(void *val, void *ret)
{
	id it = val;
	Class b = objc_getClass("NSStatusItem");
	int r = 1;
	if (!pthread_main_np() || !mak4_kind(it, "NSStatusItem") ||
	    !mak4_status_contract())
		return 0;
	if (!mak4_kind(
		    object_getIvar(it, class_getInstanceVariable(b, "_fView")),
		    "NSView"))
		return -1;
	if (object_getIvar(it, class_getInstanceVariable(b, "_fWindow")))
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
		ad = mak4_method(objc_getClass("NSStatusItem"),
		                 "_savedPreferredPosition", "f16@0:8", 0) &&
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
	id v = mak4_assoc(s, sel_registerName("mak4SM_"
	                                      "ctx"));
	return v ? v == (id)kCFBooleanTrue :
	           ((BOOL (*)(id, SEL))vsh.original)(s, c);
}

static void
h_aw(id s, SEL c)
{
	if (mak4_assoc(s, sel_registerName("mak4StatusModelPaused")) !=
	    (id)kCFBooleanTrue)
		((void (*)(id, SEL))awh.original)(s, c);
}

static void *ctx_wins[64];
static size_t ctx_win_n;
static unsigned ctx_win_ovf;

static void
ctx_win_add(void *w)
{
	size_t i;

	for (i = 0; i < ctx_win_n; i++)
		if (ctx_wins[i] == w)
			return;
	if (ctx_win_n < 64)
		ctx_wins[ctx_win_n++] = w;
	else
		ctx_win_ovf++;
}

static void
ctx_win_del(void *w)
{
	size_t i;

	for (i = 0; i < ctx_win_n; i++) {
		if (ctx_wins[i] == w) {
			ctx_wins[i] = ctx_wins[--ctx_win_n];
			return;
		}
	}
	if (ctx_win_ovf)
		ctx_win_ovf--;
}

int
mak4_status_model_context(void *w)
{
	size_t i;

	if (!vsh.method || !w)
		return 0;
	for (i = 0; i < ctx_win_n; i++)
		if (ctx_wins[i] == w)
			return 1;
	return ctx_win_ovf && mak4_assoc(w, MAK4_SEL("mak4SM_ctx")) != nil;
}

void
mak4_status_model_detach(void *w)
{
	id rt, ct;
	CGRect *sv, f;
	if (!w)
		return;
	rt = mak4_assoc(w, sel_registerName("mak4SM_"
	                                    "root"));
	ct = mak4_assoc(w, sel_registerName("mak4SM_"
	                                    "cont"));
	mak4_setassoc(w, MAK4_SEL("mak4SM_ctx"), nil);
	ctx_win_del(w);
	if (rt)
		MV(rt, "removeFromSuperview");
	if (ct)
		MV(ct, "removeFromSuperview");
	mak4_setassoc(w,
	              sel_registerName("mak4SM_"
	                               "root"),
	              nil);
	mak4_setassoc(w,
	              sel_registerName("mak4SM_"
	                               "cont"),
	              nil);
	if ((sv = mak4_assoc_pod(w,
	                         sel_registerName("mak4SM_"
	                                          "frame"),
	                         sizeof(*sv), 0))) {
		f = *sv;
		mak4_setassoc(w,
		              sel_registerName("mak4SM_"
		                               "frame"),
		              nil);
		MV2(w, "setFrame:display:", CGRect, f, BOOL, NO);
	}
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
	Method lm;
	CGRect f, *sv;
	size_t i;
	if (!w || !v || !pthread_main_np() ||
	    mak4_assoc(w, sel_registerName("mak4StatusModelPaused")) !=
	            (id)kCFBooleanTrue ||
	    ML(w, "windowNumber") != -1)
		return 0;
	if (!vsh.method && !mak4_hook_admit(&vsh, "NSWindow", "isVisible",
	                                    "B16@0:8", 0, 0, (IMP)h_vs))
		return 0;
	if (lyh.method) {
		if (method_getImplementation(lyh.method) != (IMP)h_ly)
			return 0;
	} else if (!(lm = admit(objc_getClass("NSWindow"),
	                        "_changeWindowFrameFromConstraintsIfNecessary",
	                        "v16@0:8", 0, ls))) {
		return 0;
	} else {
		mak4_hook_install(&lyh, lm, (IMP)h_ly);
	}
	if (!(cnt = MID(w, "contentView")))
		return 0;
	if (mak4_assoc(w, sel_registerName("mak4SM_"
	                                   "root")) == v)
		return MID(v, "window") == w;
	mak4_status_model_detach(w);
	f = mak4_frame(v);
	f.origin = CGPointZero;
	ct = mak4_ar(
		MSG1(id, MC("NSView", "alloc"), "initWithFrame:", CGRect, f));
	if (!ct || !(sv = mak4_assoc_pod(w,
	                                 sel_registerName("mak4SM_"
	                                                  "frame"),
	                                 sizeof(*sv), 1)))
		return 0;
	*sv = mak4_frame(w);
	mak4_setassoc(w,
	              sel_registerName("mak4SM_"
	                               "cont"),
	              ct);
	mak4_setassoc(w,
	              sel_registerName("mak4SM_"
	                               "root"),
	              v);
	mak4_setassoc(w, MAK4_SEL("mak4SM_ctx"), ((id)kCFBooleanTrue));
	ctx_win_add(w);
	MV1(cnt, "addSubview:", id, ct);
	MV1(ct, "addSubview:", id, v);
	MV1(v, "setTranslatesAutoresizingMaskIntoConstraints:", BOOL, NO);
	for (i = 0; i < 4; i++)
		c[i] = MSG1(id, MSG_SEL(id, v, sel_registerName(an[i])),
		            "constraintEqualToAnchor:", id,
		            MSG_SEL(id, ct, sel_registerName(an[i])));
	if (!(act = CFArrayCreate(NULL, (const void **)c, 4,
	                          &kCFTypeArrayCallBacks))) {
		mak4_status_model_detach(w);
		return 0;
	}
	CFAutorelease(act);
	MV1(CLS("NSLayoutConstraint"), "activateConstraints:", id, (id)act);
	return MID(v, "window") == w && ML(w, "windowNumber") == -1 ?
	               1 :
	               (mak4_status_model_detach(w), 0);
}

void
mak4_status_model_place(void *w, double x, double y, double wd, double ht)
{
	id rt, ct, scr, pv, cur;
	CGRect f, t = CGRectMake(x, y, wd, ht);
	double sc;
	if (!mak4_status_model_context(w))
		return;
	rt = mak4_assoc(w, sel_registerName("mak4SM_"
	                                    "root"));
	ct = mak4_assoc(w, sel_registerName("mak4SM_"
	                                    "cont"));
	if (!CGRectEqualToRect(mak4_frame(w), t))
		MV2(w, "setFrame:display:", CGRect, t, BOOL, NO);
	f = mak4_frame(rt);
	f.origin =
		CGPointMake((wd - f.size.width) / 2, (ht - f.size.height) / 2);
	mak4_set_frame_if(ct, f);
	if ((scr = mak4_screen_for_rect(t)) &&
	    (sc = MD(scr, "backingScaleFactor")) > 0 &&
	    (!(pv = mak4_assoc(w, sel_registerName("mak4SM_"
	                                           "scale"))) ||
	     mak4_double(pv) != sc)) {
		mak4_setassoc(w,
		              sel_registerName("mak4SM_"
		                               "scale"),
		              mak4_number(sc));
		if (pv)
			ntree(rt, sel_registerName(
					  "viewDidChangeBackingProperties"));
	}
	if ((cur = MID(w, "effectiveAppearance")) &&
	    (pv = mak4_assoc(w, sel_registerName("mak4SM_"
	                                         "app"))) != cur) {
		mak4_setassoc(w,
		              sel_registerName("mak4SM_"
		                               "app"),
		              cur);
		if (pv)
			ntree(rt, sel_registerName(
					  "viewDidChangeEffectiveAppearance"));
	}
}

int
mak4_status_model_input(void *v, double *x, double *y)
{
	id w = MID(v, "window");
	CGPoint p;
	if (!mak4_status_model_context(w))
		return 1;
	if (mak4_assoc(w, sel_registerName("mak4SM_"
	                                   "ctx")) != (id)kCFBooleanTrue)
		return 0;
	p = MSG2(CGPoint, v, "convertPoint:toView:", CGPoint,
	         CGPointMake(*x, *y), id, nil);
	*x = p.x;
	*y = p.y;
	return 1;
}

void
mak4_status_model_show(void *v, int sh)
{
	id w = MID(v, "window"), fl;
	if (!mak4_status_model_context(w))
		return;
	fl = (id)(sh && mak4_visible(MID(w, "statusItem")) ? kCFBooleanTrue :
	                                                     kCFBooleanFalse);
	if (mak4_assoc(w, sel_registerName("mak4SM_"
	                                   "ctx")) != fl)
		mak4_setassoc(w,
		              sel_registerName("mak4SM_"
		                               "ctx"),
		              fl);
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
	CGRect nx;
	if (!mak4_status_model_context(w))
		return;
	ct = mak4_assoc(w, sel_registerName("mak4SM_"
	                                    "cont"));
	nx = mak4_frame(ct);
	nx.origin = CGPointMake(x, y);
	mak4_set_frame_if(ct, nx);
}

int
mak4_status_model_hold(void *val)
{
	id w = val;
	Method m, b;
	IMP imp;
	if (!w || !pthread_main_np() || !mak4_status_contract() ||
	    !mak4_kind(w, "NSStatusBarWindow") ||
	    !(m = mak4_method(object_getClass(w), "_commonAwake", "v16@0:8",
	                      0)))
		return 0;
	imp = method_getImplementation(m);
	if (!awh.method) {
		b = admit(objc_getClass("NSWindow"), "_commonAwake", "v16@0:8",
		          0, "-[NSWindow _commonAwake]");
		if (!b || method_getImplementation(b) != imp)
			return 0;
		mak4_hook_install(&awh, b, (IMP)h_aw);
	} else if (imp != (IMP)h_aw) {
		return 0;
	}
	if (!term) {
		at_term(1);
		term = 1;
	}
	mak4_status_model_pause(w);
	return 1;
}

void *
mak4_status_model_create(void *it)
{
	id w;
	if (!it || !pthread_main_np() || !mak4_status_contract() ||
	    !(w = MC("NSStatusBarWindow", "alloc")))
		return NULL;
	if (!mak4_status_model_hold(w)) {
		MV(w, "release");
		return NULL;
	}
	if (!(w = mak4_ar(MSG1(id, w, "initForStatusItem:", id, (id)it))))
		return NULL;
	if (ML(w, "windowNumber") != -1 &&
	    (mak4_status_model_dispose(it, w), ML(w, "windowNumber") != -1)) {
		mak4_status_model_forget(w);
		return NULL;
	}
	return w;
}

int
mak4_status_model_dispose(void *it, void *ret)
{
	if (!it || !ret || !pthread_main_np() || !mak4_status_contract() ||
	    object_getIvar(
		    it, class_getInstanceVariable(
				objc_getClass("NSStatusItem"), "_fWindow")) ||
	    !dwin(it, ret))
		return 0;
	return sweep(it, ret, 1);
}

void
mak4_status_model_awake(void *w)
{
	if (!w || !mak4_assoc(w, sel_registerName("mak4StatusModelPaused")))
		return;
	mak4_status_model_detach(w);
	mak4_setassoc(w, sel_registerName("mak4StatusModelPaused"),
	              (id)kCFBooleanFalse);
	if (awh.original)
		((void (*)(id, SEL))awh.original)(
			w, sel_registerName("_commonAwake"));
	else
		MV(w, "_commonAwake");
}

void
mak4_status_model_pause(void *w)
{
	mak4_setassoc(w, sel_registerName("mak4StatusModelPaused"),
	              (id)kCFBooleanTrue);
}

void
mak4_status_model_forget(void *w)
{
	mak4_status_model_detach(w);
	mak4_setassoc(w, sel_registerName("mak4StatusModelPaused"), nil);
}

void
mak4_status_model_unhook(void)
{
	mak4_hook_remove(&lyh);
	mak4_hook_remove(&vsh);
	mak4_hook_remove(&awh);
	if (term) {
		at_term(0);
		term = 0;
	}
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
	Class cls, st[6], bs = objc_getClass("NSView");
	const char *nm, *im, *ap = bs ? class_getImageName(bs) : NULL;
	Method m;
	SEL s;
	CFArrayRef ks;
	CFIndex j;
	size_t i, k;
	if (!v)
		return 0;
	s = sel_registerName("mak4WindowlessTrayView");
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
			if (cls == (st[k] = objc_getClass(sn[k])))
				goto sub;
		for (i = 0; i < 4; i++) {
			IMP imp = class_getMethodImplementation(
				cls, s = sel_registerName(ss[i]));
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
