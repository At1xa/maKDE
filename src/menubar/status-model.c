#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CGGeometry.h>
#include <dispatch/dispatch.h>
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
		0, "mkd custom status models", kCFStringEncodingUTF8);
	if (r) {
		MSG1_SEL(void, MC("NSProcessInfo", "processInfo"),
		         d ? MKD_SEL("disableAutomaticTermination:") :
		             MKD_SEL("enableAutomaticTermination:"),
		         id, (id)r);
		CFRelease(r);
	}
}

static struct mkd_hook awh, vsh, lyh;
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
			return;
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
	method = mkd_method(cls, name, encoding, 0);
	if (!method)
		return NULL;
	/* Check the current implementation even after a previous lookup. */
	implementation = method_getImplementation(method);
	if (!mkd_appkit_implementation(implementation))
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
geto(id o, SEL s)
{
	Method m = o ? class_getInstanceMethod(object_getClass(o), s) : NULL;
	return m && !strcmp(method_getTypeEncoding(m), "@16@0:8") ?
	               ((id (*)(id, SEL))objc_msgSend)(o, s) :
	               0;
}

static int
dwin(id it, id w)
{
	Method m;
	SEL tm = MKD_SEL("_termWindowIfOwner");
	if (!mkd_kind(w, "NSStatusBarWindow") ||
	    geto(w, MKD_SEL("statusItem")) != it || MB(w, "isVisible"))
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
		if (w == ret || geto(w, MKD_SEL("statusItem")) != it)
			continue;
		if (hold ? (!mkd_status_model_hold(w) || !dwin(it, w)) :
		           (mkd_kind(w, "NSStatusBarWindow") && !dwin(it, w)))
			r = 0;
	}
	return r;
}

static int contract_ok;
static dispatch_once_t contract_once;

static void
contract_init(void *ctx)
{
	Class cls = objc_getClass("NSStatusItem");
	Method m =
		admit(cls, "_window", "@16@0:8", 0, "-[NSStatusItem _window]");
	const uint32_t *cd;
	ptrdiff_t off;
	struct mkd_ivar_desc iv[2] = {
		{ 0, "_fWindow", "@\"NSStatusBarWindow\"", 0, NULL, &off },
		{ 0, "_fView", "@\"NSView\"", 0, NULL, NULL },
	};
	(void)ctx;
	if (!m || class_getInstanceVariable(cls, "_cgsItem") ||
	    !mkd_bind_ivars(&cls, iv, 2))
		return;
	cd = ptrauth_strip((void *)method_getImplementation(m),
	                   ptrauth_key_function_pointer);
	contract_ok = (cd[0] & 0xffc003ffu) == 0xf9400000u &&
	              (ptrdiff_t)((cd[0] >> 10) & 0xfffu) * 8 == off &&
	              (cd[1] & 0xfc000000u) == 0x14000000u;
}

int
mkd_status_contract(void)
{
	dispatch_once_f(&contract_once, NULL, contract_init);
	return contract_ok;
}

void *
mkd_status_native_items(void)
{
	static struct {
		Class bar, ow_cls;
		Ivar iv;
		Method m_sys, m_items, m_ow;
		IMP imp_sys, imp_items, imp_ow;
	} ni;
	id ow, its, ls;
	Class bar, oc;
	unsigned long i, n;
	if (!pthread_main_np())
		return NULL;
	bar = ni.bar ? ni.bar : (ni.bar = (Class)CLS("NSStatusBar"));
	if (!bar)
		return NULL;
	if (!ni.m_sys || method_getImplementation(ni.m_sys) != ni.imp_sys) {
		Method m = admit(bar, "systemStatusBar", "@16@0:8", 1, NULL);
		if (!m)
			return NULL;
		ni.m_sys = m;
		ni.imp_sys = method_getImplementation(m);
	}
	if (!ni.m_items ||
	    method_getImplementation(ni.m_items) != ni.imp_items) {
		Method m = admit(bar, "_statusItems", "@16@0:8", 0, NULL);
		if (!m)
			return NULL;
		ni.m_items = m;
		ni.imp_items = method_getImplementation(m);
	}
	if (!ni.iv) {
		Ivar v = class_getInstanceVariable(bar, "_items");
		if (!v ||
		    strcmp(ivar_getTypeEncoding(v), "@\"NSPointerArray\""))
			return NULL;
		ni.iv = v;
	}
	ow = MID((id)bar, "systemStatusBar");
	if (!mkd_kind(ow, "NSStatusBar"))
		return NULL;
	oc = object_getClass(ow);
	if (oc != bar && (oc != ni.ow_cls || !ni.m_ow ||
	                  method_getImplementation(ni.m_ow) != ni.imp_ow)) {
		Method m = admit(oc, "_statusItems", "@16@0:8", 0, NULL);
		if (!m)
			return NULL;
		ni.ow_cls = oc;
		ni.m_ow = m;
		ni.imp_ow = method_getImplementation(m);
	}
	its = MID(ow, "_statusItems");
	if (!mkd_kind(its, "NSPointerArray") ||
	    its != object_getIvar(ow, ni.iv) ||
	    !mkd_kind(((ls = MID(its, "allObjects"))), "NSArray"))
		return NULL;
	for (i = 0, n = mkd_count(ls); i < n; i++)
		if (!mkd_kind(mkd_at(ls, i), "NSStatusItem"))
			return NULL;
	return ls;
}

int
mkd_status_dispose_backings(void *val, void *ret)
{
	static Ivar iv_view, iv_win;
	id it = val;
	int r = 1;
	if (!pthread_main_np() || !mkd_kind(it, "NSStatusItem") ||
	    !mkd_status_contract())
		return 0;
	if (!iv_view) {
		Class b = (Class)CLS("NSStatusItem");
		iv_view = class_getInstanceVariable(b, "_fView");
		iv_win = class_getInstanceVariable(b, "_fWindow");
	}
	if (!mkd_kind(object_getIvar(it, iv_view), "NSView"))
		return -1;
	if (object_getIvar(it, iv_win))
		return 0;
	if (ret && !dwin(it, ret))
		r = 0;
	return sweep(it, ret, 0) ? r : 0;
}

int
mkd_status_window_term(void *it, void *w)
{
	return pthread_main_np() && mkd_status_contract() && dwin(it, w);
}

double
mkd_status_preferred_position(void *it)
{
	static int ad = -1;
	float p;
	if (ad < 0)
		ad = mkd_method(objc_getClass("NSStatusItem"),
		                 "_savedPreferredPosition", "f16@0:8", 0) &&
		     mkd_status_contract();
	if (!ad || !it)
		return HUGE_VAL;
	p = MSG(float, it, "_savedPreferredPosition");
	return isfinite(p) && p < FLT_MAX ? p : HUGE_VAL;
}

static void *ctx_wins[64];
static size_t ctx_win_n;
static unsigned ctx_win_ovf;
static void *paused_wins[64];
static size_t paused_win_n;
static unsigned paused_win_ovf;

static void
win_set_add(void **arr, size_t *n, unsigned *ovf, void *w)
{
	size_t i;

	for (i = 0; i < *n; i++)
		if (arr[i] == w)
			return;
	if (*n < 64)
		arr[(*n)++] = w;
	else
		(*ovf)++;
}

static void
win_set_del(void **arr, size_t *n, unsigned *ovf, void *w)
{
	size_t i;

	for (i = 0; i < *n; i++) {
		if (arr[i] == w) {
			arr[i] = arr[--(*n)];
			return;
		}
	}
	if (*ovf)
		(*ovf)--;
}

static int
win_set_has(void *const *arr, size_t n, void *w)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (arr[i] == w)
			return 1;
	return 0;
}

static void
h_ly(id s, SEL c)
{
	if (!mkd_status_model_context(s))
		((void (*)(id, SEL))lyh.original)(s, c);
}

static BOOL
h_vs(id s, SEL c)
{
	if (mkd_status_model_context(s)) {
		id v = mkd_assoc(s, MKD_SEL("mkdSM_ctx"));
		if (v)
			return v == (id)kCFBooleanTrue;
	}
	return ((BOOL (*)(id, SEL))vsh.original)(s, c);
}

static void
h_aw(id s, SEL c)
{
	if ((win_set_has(paused_wins, paused_win_n, s) || paused_win_ovf) &&
	    mkd_assoc(s, MKD_SEL("mkdStatusModelPaused")) ==
	            (id)kCFBooleanTrue)
		return;
	((void (*)(id, SEL))awh.original)(s, c);
}

static void
ctx_win_add(void *w)
{
	win_set_add(ctx_wins, &ctx_win_n, &ctx_win_ovf, w);
}

static void
ctx_win_del(void *w)
{
	win_set_del(ctx_wins, &ctx_win_n, &ctx_win_ovf, w);
}

int
mkd_status_model_context(void *w)
{
	if (!vsh.method || !w)
		return 0;
	if (win_set_has(ctx_wins, ctx_win_n, w))
		return 1;
	return ctx_win_ovf && mkd_assoc(w, MKD_SEL("mkdSM_ctx")) != nil;
}

void *
mkd_status_view_custom_responder(void *view)
{
	id v = view, r;

	if (!v || !(r = MID(v, "nextResponder")) || r == MID(v, "superview") ||
	    mkd_kind(r, "NSView") || mkd_kind(r, "NSWindow"))
		return NULL;
	return (void *)CFRetain(r);
}

void
mkd_status_view_restore_responder(void *view, void *responder)
{
	id v = view, r = responder;

	if (!r)
		return;
	if (v && MID(v, "nextResponder") != r)
		MV1(v, "setNextResponder:", id, r);
	CFRelease(r);
}

void
mkd_status_model_detach(void *w)
{
	id rt, ct;
	void *nr;
	CGRect *sv, f;
	int had_ctx;
	if (!w)
		return;
	rt = mkd_assoc(w, MKD_SEL("mkdSM_root"));
	ct = mkd_assoc(w, MKD_SEL("mkdSM_cont"));
	had_ctx = mkd_assoc(w, MKD_SEL("mkdSM_ctx")) != nil;
	mkd_setassoc(w, MKD_SEL("mkdSM_ctx"), nil);
	if (had_ctx)
		ctx_win_del(w);
	if (rt) {
		nr = mkd_status_view_custom_responder(rt);
		MV(rt, "removeFromSuperview");
		mkd_status_view_restore_responder(rt, nr);
	}
	if (ct)
		MV(ct, "removeFromSuperview");
	mkd_setassoc(w, MKD_SEL("mkdSM_root"), nil);
	mkd_setassoc(w, MKD_SEL("mkdSM_cont"), nil);
	if ((sv = mkd_assoc_pod(w, MKD_SEL("mkdSM_frame"), sizeof(*sv), 0))) {
		f = *sv;
		mkd_setassoc(w, MKD_SEL("mkdSM_frame"), nil);
		MV2(w, "setFrame:display:", CGRect, f, BOOL, NO);
	}
}

int
mkd_status_model_attach(void *w, void *v)
{
	static const char ls[] =
		"-[NSWindow(NSConstraintBasedLayoutInternal) "
		"_changeWindowFrameFromConstraintsIfNecessary]";
	SEL as[4];
	id cnt, ct, c[4];
	CFArrayRef act;
	Method lm;
	CGRect f, *sv;
	size_t i;
	if (!w || !v || !pthread_main_np() ||
	    mkd_assoc(w, MKD_SEL("mkdStatusModelPaused")) !=
	            (id)kCFBooleanTrue ||
	    ML(w, "windowNumber") != -1)
		return 0;
	if (!vsh.method && !mkd_hook_admit(&vsh, "NSWindow", "isVisible",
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
		mkd_hook_install(&lyh, lm, (IMP)h_ly);
	}
	if (!(cnt = MID(w, "contentView")))
		return 0;
	if (mkd_assoc(w, MKD_SEL("mkdSM_root")) == v)
		return MID(v, "window") == w;
	mkd_status_model_detach(w);
	f = mkd_frame(v);
	f.origin = CGPointZero;
	ct = mkd_ar(
		MSG1(id, MC("NSView", "alloc"), "initWithFrame:", CGRect, f));
	if (!ct ||
	    !(sv = mkd_assoc_pod(w, MKD_SEL("mkdSM_frame"), sizeof(*sv), 1)))
		return 0;
	*sv = mkd_frame(w);
	mkd_setassoc(w, MKD_SEL("mkdSM_cont"), ct);
	mkd_setassoc(w, MKD_SEL("mkdSM_root"), v);
	mkd_setassoc(w, MKD_SEL("mkdSM_ctx"), ((id)kCFBooleanTrue));
	ctx_win_add(w);
	MV1(cnt, "addSubview:", id, ct);
	{
		void *nr = mkd_status_view_custom_responder(v);
		MV1(ct, "addSubview:", id, v);
		mkd_status_view_restore_responder(v, nr);
	}
	MV1(v, "setTranslatesAutoresizingMaskIntoConstraints:", BOOL, NO);
	as[0] = MKD_SEL("widthAnchor");
	as[1] = MKD_SEL("heightAnchor");
	as[2] = MKD_SEL("centerXAnchor");
	as[3] = MKD_SEL("centerYAnchor");
	for (i = 0; i < 4; i++)
		c[i] = MSG1(id, MSG_SEL(id, v, as[i]),
		            "constraintEqualToAnchor:", id,
		            MSG_SEL(id, ct, as[i]));
	if (!(act = CFArrayCreate(NULL, (const void **)c, 4,
	                          &kCFTypeArrayCallBacks))) {
		mkd_status_model_detach(w);
		return 0;
	}
	CFAutorelease(act);
	MV1(CLS("NSLayoutConstraint"), "activateConstraints:", id, (id)act);
	return MID(v, "window") == w && ML(w, "windowNumber") == -1 ?
	               1 :
	               (mkd_status_model_detach(w), 0);
}

void
mkd_status_model_place(void *w, double x, double y, double wd, double ht)
{
	id rt, ct, scr, pv, cur;
	CGRect f, t = CGRectMake(x, y, wd, ht);
	double sc;
	if (!mkd_status_model_context(w))
		return;
	rt = mkd_assoc(w, MKD_SEL("mkdSM_root"));
	ct = mkd_assoc(w, MKD_SEL("mkdSM_cont"));
	if (!CGRectEqualToRect(mkd_frame(w), t))
		MV2(w, "setFrame:display:", CGRect, t, BOOL, NO);
	f = mkd_frame(rt);
	f.origin =
		CGPointMake((wd - f.size.width) / 2, (ht - f.size.height) / 2);
	mkd_set_frame_if(ct, f);
	if ((scr = mkd_screen_for_rect(t)) &&
	    (sc = MD(scr, "backingScaleFactor")) > 0 &&
	    (!(pv = mkd_assoc(w, MKD_SEL("mkdSM_scale"))) ||
	     mkd_double(pv) != sc)) {
		mkd_setassoc(w, MKD_SEL("mkdSM_scale"), mkd_number(sc));
		if (pv)
			ntree(rt, MKD_SEL("viewDidChangeBackingProperties"));
	}
	if ((cur = MID(w, "effectiveAppearance")) &&
	    (pv = mkd_assoc(w, MKD_SEL("mkdSM_app"))) != cur) {
		mkd_setassoc(w, MKD_SEL("mkdSM_app"), cur);
		if (pv)
			ntree(rt, MKD_SEL("viewDidChangeEffectiveAppearance"));
	}
}

int
mkd_status_model_input(void *v, double *x, double *y)
{
	id w = MID(v, "window");
	CGPoint p;
	if (!mkd_status_model_context(w))
		return 1;
	if (mkd_assoc(w, MKD_SEL("mkdSM_ctx")) != (id)kCFBooleanTrue)
		return 0;
	p = MSG2(CGPoint, v, "convertPoint:toView:", CGPoint,
	         CGPointMake(*x, *y), id, nil);
	*x = p.x;
	*y = p.y;
	return 1;
}

void
mkd_status_model_show(void *v, int sh)
{
	id w = MID(v, "window"), fl;
	if (!mkd_status_model_context(w))
		return;
	fl = (id)(sh && mkd_visible(MID(w, "statusItem")) ? kCFBooleanTrue :
	                                                    kCFBooleanFalse);
	if (mkd_assoc(w, MKD_SEL("mkdSM_ctx")) != fl)
		mkd_setassoc(w, MKD_SEL("mkdSM_ctx"), fl);
}

void *
mkd_status_model_hit(void *v, double x, double y)
{
	id h;
	CGPoint p = CGPointMake(x, y);
	if (mkd_status_model_context(MID(v, "window")))
		p = MSG2(CGPoint, v, "convertPoint:toView:", CGPoint, p, id,
		         MID(v, "superview"));
	return (h = MSG1(id, v, "hitTest:", CGPoint, p)) ? h : v;
}

void
mkd_status_model_align(void *v, double x, double y)
{
	id w = MID(v, "window"), ct;
	CGRect nx;
	if (!mkd_status_model_context(w))
		return;
	ct = mkd_assoc(w, MKD_SEL("mkdSM_cont"));
	nx = mkd_frame(ct);
	nx.origin = CGPointMake(x, y);
	mkd_set_frame_if(ct, nx);
}

void
mkd_status_model_resize(void *v, double wd, double ht)
{
	id w, ct;
	CGRect wf, nx;
	if (!v || !isfinite(wd) || !isfinite(ht) || wd < 0 || ht < 0 ||
	    !(w = MID(v, "window")) || !mkd_status_model_context(w) ||
	    mkd_assoc(w, MKD_SEL("mkdSM_root")) != v)
		return;
	ct = mkd_assoc(w, MKD_SEL("mkdSM_cont"));
	if (!ct)
		return;
	nx = mkd_frame(ct);
	if (fabs(nx.size.width - wd) < 1e-6 &&
	    fabs(nx.size.height - ht) < 1e-6)
		return;
	nx.size = CGSizeMake(wd, ht);
	wf = mkd_frame(w);
	if (wf.size.width > 0 && wf.size.height > 0)
		nx.origin = CGPointMake((wf.size.width - wd) / 2,
		                        (wf.size.height - ht) / 2);
	mkd_set_frame_if(ct, nx);
}

int
mkd_status_model_hold(void *val)
{
	id w = val;
	Method m, b;
	IMP imp;
	if (!w || !pthread_main_np() || !mkd_status_contract() ||
	    !mkd_kind(w, "NSStatusBarWindow") ||
	    !(m = mkd_method(object_getClass(w), "_commonAwake", "v16@0:8",
	                      0)))
		return 0;
	imp = method_getImplementation(m);
	if (!awh.method) {
		b = admit(objc_getClass("NSWindow"), "_commonAwake", "v16@0:8",
		          0, "-[NSWindow _commonAwake]");
		if (!b || method_getImplementation(b) != imp)
			return 0;
		mkd_hook_install(&awh, b, (IMP)h_aw);
	} else if (imp != (IMP)h_aw) {
		return 0;
	}
	if (!term) {
		at_term(1);
		term = 1;
	}
	mkd_status_model_pause(w);
	return 1;
}

void *
mkd_status_model_create(void *it)
{
	id w;
	if (!it || !pthread_main_np() || !mkd_status_contract() ||
	    !(w = MC("NSStatusBarWindow", "alloc")))
		return NULL;
	if (!mkd_status_model_hold(w)) {
		MV(w, "release");
		return NULL;
	}
	if (!(w = mkd_ar(MSG1(id, w, "initForStatusItem:", id, (id)it))))
		return NULL;
	if (ML(w, "windowNumber") != -1 &&
	    (mkd_status_model_dispose(it, w), ML(w, "windowNumber") != -1)) {
		mkd_status_model_forget(w);
		return NULL;
	}
	return w;
}

int
mkd_status_model_dispose(void *it, void *ret)
{
	if (!it || !ret || !pthread_main_np() || !mkd_status_contract() ||
	    object_getIvar(
		    it, class_getInstanceVariable(
				objc_getClass("NSStatusItem"), "_fWindow")) ||
	    !dwin(it, ret))
		return 0;
	return sweep(it, ret, 1);
}

void
mkd_status_model_awake(void *w)
{
	int had_paused;
	if (!w || !mkd_assoc(w, MKD_SEL("mkdStatusModelPaused")))
		return;
	had_paused = mkd_assoc(w, MKD_SEL("mkdStatusModelPaused")) ==
	             (id)kCFBooleanTrue;
	mkd_status_model_detach(w);
	mkd_setassoc(w, MKD_SEL("mkdStatusModelPaused"), (id)kCFBooleanFalse);
	if (had_paused)
		win_set_del(paused_wins, &paused_win_n, &paused_win_ovf, w);
	if (awh.original)
		((void (*)(id, SEL))awh.original)(w, MKD_SEL("_commonAwake"));
	else
		MV(w, "_commonAwake");
}

void
mkd_status_model_pause(void *w)
{
	int had_paused = w && mkd_assoc(w, MKD_SEL("mkdStatusModelPaused")) ==
	                              (id)kCFBooleanTrue;
	mkd_setassoc(w, MKD_SEL("mkdStatusModelPaused"), (id)kCFBooleanTrue);
	if (!had_paused)
		win_set_add(paused_wins, &paused_win_n, &paused_win_ovf, w);
}

void
mkd_status_model_forget(void *w)
{
	int had_paused = w && mkd_assoc(w, MKD_SEL("mkdStatusModelPaused")) ==
	                              (id)kCFBooleanTrue;
	mkd_status_model_detach(w);
	mkd_setassoc(w, MKD_SEL("mkdStatusModelPaused"), nil);
	if (had_paused)
		win_set_del(paused_wins, &paused_win_n, &paused_win_ovf, w);
}

void
mkd_status_model_unhook(void)
{
	mkd_hook_remove(&lyh);
	mkd_hook_remove(&vsh);
	mkd_hook_remove(&awh);
	ctx_win_n = 0;
	ctx_win_ovf = 0;
	paused_win_n = 0;
	paused_win_ovf = 0;
	if (term) {
		at_term(0);
		term = 0;
	}
}

int
mkd_status_model_ready(void)
{
	return !awh.method && !vsh.method && !lyh.method && !term;
}

static struct {
	Class st[6];
	const char *ap;
	SEL wl, ss[4];
	IMP imps[4][6];
} vrw_c;
static dispatch_once_t vrw_once;

static void
vrw_init(void *ctx)
{
	static const char *const sn[6] = { "NSView",      "NSControl",
	                                   "NSButton",    "NSStatusBarButton",
	                                   "NSImageView", "NSTextField" };
	static const char *const ssn[4] = {
		"viewDidMoveToWindow",
		"viewWillMoveToWindow:", "viewDidChangeBackingProperties",
		"viewDidChangeEffectiveAppearance"
	};
	size_t i, k;
	(void)ctx;
	vrw_c.wl = sel_registerName("mkdWindowlessTrayView");
	for (k = 0; k < 6; k++)
		vrw_c.st[k] = objc_getClass(sn[k]);
	vrw_c.ap = vrw_c.st[0] ? class_getImageName(vrw_c.st[0]) : NULL;
	for (i = 0; i < 4; i++) {
		vrw_c.ss[i] = sel_registerName(ssn[i]);
		for (k = 0; k < 6; k++)
			vrw_c.imps[i][k] =
				vrw_c.st[k] ?
					class_getMethodImplementation(
						vrw_c.st[k], vrw_c.ss[i]) :
					NULL;
	}
}

int
mkd_status_view_requires_window(void *val)
{
	id v = val;
	Class cls;
	const char *nm, *im;
	Method m;
	CFArrayRef ks;
	CFIndex j;
	size_t i, k;
	if (!v)
		return 0;
	dispatch_once_f(&vrw_once, NULL, vrw_init);
	m = class_getInstanceMethod(object_getClass(v), vrw_c.wl);
	if (m && !strcmp(method_getTypeEncoding(m), "B16@0:8") &&
	    ((BOOL (*)(id, SEL))objc_msgSend)(v, vrw_c.wl))
		return 0;
	cls = object_getClass(v);
	nm = cls ? class_getName(cls) : NULL;
	im = cls ? class_getImageName(cls) : NULL;
	if (cls && !(nm && im && vrw_c.ap && !strcmp(im, vrw_c.ap) &&
	             strstr(nm, "_NSCoreHostingView"))) {
		for (k = 0; k < 6; k++)
			if (cls == vrw_c.st[k])
				goto sub;
		for (i = 0; i < 4; i++) {
			IMP imp = class_getMethodImplementation(cls,
			                                        vrw_c.ss[i]);
			int kn = !imp;
			for (k = 0; k < 6 && !kn; k++)
				kn = imp == vrw_c.imps[i][k];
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
		if (mkd_status_view_requires_window(
			    (void *)CFArrayGetValueAtIndex(ks, j)))
			return 1;
	return 0;
}
