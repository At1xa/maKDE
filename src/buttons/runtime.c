#include <CommonCrypto/CommonDigest.h>
#include <ImageIO/ImageIO.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../dock/asset-stamp.h"
#include "../image.h"
#include "../inject/calls.h"
#include "../inject/unload.h"
#include "../objc-hook.h"
#include "../objc.h"
static int app_not_running(void);
static int inst;
#define MKD_PORT_ASYNC 1
#define MKD_PORT_SET_OFFMAIN()                                      \
        (!__atomic_load_n(&mkd_port_unloading, __ATOMIC_ACQUIRE) && \
         (!__atomic_load_n(&inst, __ATOMIC_ACQUIRE) || app_not_running()))
#include "../dock/port.h"
#include "contract.h"
#include "metrics.h"
#include "../util.h"
#define SLOTS 80
#define IDX(k, s, d, r) ((((k) * 5 + (s)) * 2 + !!(d)) * 2 + !!(r))
#define HACT(h) mkd_hook_active(h)
#define R(c, ...) mkd_port_reply(out, (c), __VA_ARGS__)
struct prov {
	const char *n;
	Class c;
	struct mkd_hook h[5];
};
struct btn_st {
	int kind;
	unsigned drawn;
	CGSize last_size;
	double last_sc;
	unsigned char inited, has_trk, hover, has_draw, last_dark, has_eff;
};
static int en, use_vp, tried[SLOTS];
static pthread_mutex_t set_mu = PTHREAD_MUTEX_INITIALIZER;
static char *assets;
static struct mkd_asset_stamp asset_stamp;
static CGImageRef imgs[SLOTS];
static const char *const k_n[4] = { "close", "minimize", "maximize",
                                    "restore" };
static const char *const s_n[5] = { "active", "inactive", "hover", "pressed",
                                    "disabled" };
static struct prov pv[2] = {
	{ "NSThemeWidgetAquaduckVisualProvider", 0, { { 0 } } },
	{ "NSThemeWidgetAppearanceBasedVisualProvider", 0, { { 0 } } },
};
static struct mkd_hook uh;
static Class trk;
static id trk_own;
static const char kst, keff;
static struct btn_st *
get_btn_st(id v, id w, int create)
{
	struct btn_st *bs = mkd_assoc_pod(v, &kst, sizeof(*bs), create && w);
	long j;

	if (!bs || bs->inited)
		return bs;
	bs->inited = 1;
	bs->kind = -1;
	for (j = 0; j < 3 && bs->kind < 0; j++)
		if (v == MSG1(id, w, "standardWindowButton:", long, j))
			bs->kind = (int)j;
	return bs;
}
static int
btn_stamp_read(const char *dir, struct mkd_asset_stamp *out)
{
	struct stat lsb, sb;
	mkd_stamp_ctx ctx;
	char p[PATH_MAX], tag[64];
	unsigned k, s;
	int d, r;

	mkd_stamp_init(&ctx, out);
	if (!dir || !*dir || lstat(dir, &lsb) < 0 || stat(dir, &sb) < 0 ||
	    !S_ISDIR(sb.st_mode))
		return -1;
	mkd_stamp_hash_stat(&ctx, &lsb, &sb);
	for (k = 0; k < 4; k++)
		for (s = 0; s < 5; s++)
			for (d = 0; d < 2; d++)
				for (r = 0; r < 2; r++) {
					if (snprintf(tag, sizeof(tag),
					             "%s_%s%s@%dx.png", k_n[k],
					             s_n[s], d ? "_dark" : "",
					             r ? 2 : 1) >=
					            (int)sizeof(tag) ||
					    snprintf(p, sizeof(p), "%s/%s",
					             dir, tag) >=
					            (int)sizeof(p))
						continue;
					(void)mkd_stamp_hash_file(
						&ctx, tag, p,
						MKD_STAMP_IMG_MAX, 0, 0);
				}
	mkd_stamp_final(&ctx, out);
	return 0;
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
	return imgs[ix] = mkd_image_load(p);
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
	dispatch_group_enter(mkd_calls());
	if (!__atomic_load_n(&en, __ATOMIC_ACQUIRE)) {
		dispatch_group_leave(mkd_calls());
		return;
	}
	u = MID(MID(ev, "trackingArea"), "userInfo");
	b = MID(mkd_get(u, "button"), "nonretainedObjectValue");
	if (b && (bs = get_btn_st(b, nil, 0))) {
		bs->hover =
			(unsigned char)sel_isEqual(c, MKD_SEL("mouseEntered:"));
		redraw(b);
	}
	dispatch_group_leave(mkd_calls());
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

	if (!__atomic_load_n(&en, __ATOMIC_ACQUIRE) || !v || !cl ||
	    !(w = MID(v, "window")) || !(bs = get_btn_st(v, w, 1)) ||
	    (k = bs->kind) < 0)
		return 0;
	if (!bs->has_trk) {
		if (!trk_own)
			trk_own = MID(MID((id)trk, "alloc"), "init");
		vl = MSG1(id, CLS("NSValue"),
		          "valueWithNonretainedObject:", id, v);
		inf = MSG2(id, CLS("NSDictionary"),
		           "dictionaryWithObject:forKey:", id, vl, id,
		           STR("button"));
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
	eff = MID(v, "effectiveAppearance");
	if (bs->has_eff && mkd_assoc(v, &keff) == eff) {
		dk = bs->last_dark;
	} else {
		id arr[2] = { STR("NSAppearanceNameAqua"),
		              STR("NSAppearanceNameDarkAqua") };
		id nms = MSG2(id, CLS("NSArray"),
		              "arrayWithObjects:count:", id *, arr,
		              unsigned long, 2UL);
		bt = MSG1(id, eff, "bestMatchFromAppearancesWithNames:", id,
		          nms);
		dk = MSG1(BOOL, bt, "isEqualToString:", id, arr[1]) != 0;
		mkd_setassoc(v, &keff, eff);
		bs->last_dark = (unsigned char)dk;
		bs->has_eff = 1;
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
	b = mkd_bounds(v);
	ix = IDX(ik, st, dk, sc > 1.0);
	if (bs->has_draw && bs->drawn == ix && MID(l, "contents") == (id)g) {
		if (bs->last_size.width == b.size.width &&
		    bs->last_size.height == b.size.height && bs->last_sc == sc)
			return 1;
		cs = mkd_button_contents_scale((double)CGImageGetWidth(g),
		                                b.size.width, b.size.height,
		                                sc);
		if (fabs(MD(l, "contentsScale") - cs) < 1e-6) {
			bs->last_size = b.size;
			bs->last_sc = sc;
			return 1;
		}
	} else {
		cs = mkd_button_contents_scale((double)CGImageGetWidth(g),
		                                b.size.width, b.size.height,
		                                sc);
	}
	bs->has_draw = 1;
	bs->drawn = ix;
	bs->last_size = b.size;
	bs->last_sc = sc;
	MV1(l, "setContents:", id, (id)g);
	MV1(l, "setContentsScale:", double, cs);
	MV1(l, "setContentsGravity:", id, (id)CFSTR("center"));
	MV1(l, "setMasksToBounds:", BOOL, 0);
	return 1;
}
static int
vpr(id s)
{
	id cl = __atomic_load_n(&en, __ATOMIC_ACQUIRE) && s ?
	                MID(s, "buttonCell") :
	                nil;

	return cl ? render_btn(cl, MID(cl, "controlView"), s) : 0;
}
#define VP0(P, I)                                                       \
        static void vp0_##P##_##I(id s, SEL c)                          \
        {                                                               \
                dispatch_group_enter(mkd_calls());                      \
                if (!vpr(s))                                            \
                        ((void (*)(id, SEL))pv[P].h[I].original)(s, c); \
                dispatch_group_leave(mkd_calls());                      \
        }
#define VP1(P, I)                                                            \
        static void vp1_##P##_##I(id s, SEL c, BOOL a)                       \
        {                                                                    \
                dispatch_group_enter(mkd_calls());                           \
                if (!vpr(s))                                                 \
                        ((void (*)(id, SEL, BOOL))pv[P].h[I].original)(s, c, \
                                                                       a);   \
                dispatch_group_leave(mkd_calls());                           \
        }
#define VPG(P) VP0(P, 0) VP0(P, 1) VP0(P, 2) VP1(P, 3) VP0(P, 4)
VPG(0)
VPG(1)
static const IMP vp_imps[2][5] = {
	{ (IMP)vp0_0_0, (IMP)vp0_0_1, (IMP)vp0_0_2, (IMP)vp1_0_3,
	  (IMP)vp0_0_4 },
	{ (IMP)vp0_1_0, (IMP)vp0_1_1, (IMP)vp0_1_2, (IMP)vp1_1_3,
	  (IMP)vp0_1_4 },
};
static void
btn_upd(id s, SEL c, CGRect f, id v)
{
	id vp;

	dispatch_group_enter(mkd_calls());
	vp = use_vp && mkd_responds(s, "_visualProvider") ?
	             MID(s, "_visualProvider") :
	             nil;
	if (!render_btn(s, v, vp))
		((void (*)(id, SEL, CGRect, id))uh.original)(s, c, f, v);
	dispatch_group_leave(mkd_calls());
}
static void
redraw_all(void)
{
	id ws, w, b, l, tas, ta;
	unsigned long i, n, ti, tn;
	int on = __atomic_load_n(&en, __ATOMIC_RELAXED) != 0;
	long j;
	double sc;

	ws = MID(MC("NSApplication", "sharedApplication"), "windows");
	n = mkd_count(ws);
	for (i = 0; i < n; i++)
		for (w = mkd_at(ws, i), j = 0; j < 3; j++) {
			if (!(b = MSG1(id, w, "standardWindowButton:", long,
			               j)))
				continue;
			if (!on) {
				if (trk_own) {
					tas = MID(b, "trackingAreas");
					tn = mkd_count(tas);
					for (ti = tn; ti-- > 0;) {
						ta = mkd_at(tas, ti);
						if (MID(ta, "owner") ==
						    trk_own)
							MV1(b,
							    "removeTrackingAre"
							    "a:",
							    id, ta);
					}
				}
				mkd_setassoc(b, &kst, nil);
				mkd_setassoc(b, &keff, nil);
				if ((l = MID(b, "layer"))) {
					sc = MD(w, "backingScaleFactor");
					MV1(l, "setContents:", id, nil);
					MV1(l, "setContentsScale:", double,
					    sc > 0.0 ? sc : 1.0);
					MV1(l, "setContentsGravity:", id,
					    (id)CFSTR("resize"));
				}
			}
			redraw(b);
		}
}
static int
hooks_state(int all)
{
	int i, j;

	if (all && (!inst || (uh.method && !HACT(&uh))))
		return 0;
	if (!all && uh.method)
		return 1;
	for (i = 0; i < 2; i++)
		for (j = 0; j < 5; j++) {
			if (!all && pv[i].h[j].method)
				return 1;
			if (all && pv[i].c && !HACT(&pv[i].h[j]))
				return 0;
		}
	return all;
}
static int
hooks_unhook(void)
{
	return mkd_hook_remove(&uh) & mkd_hook_table_remove(pv[0].h, 5) &
	       mkd_hook_table_remove(pv[1].h, 5);
}
static int
release_prior(void)
{
	struct mkd_buttons_vp_contract vp;
	Method rm[3];
	int i, j;

	rm[0] = mkd_buttons_update_method();
	for (i = 0; i < 2; i++)
		rm[i + 1] = mkd_buttons_vp_named_contract(pv[i].n, &vp) ?
		                    vp.layout :
		                    0;
	for (j = 0; j < 3; j++)
		for (i = 0; rm[j] && i < 16; i++) {
			IMP p = method_getImplementation(rm[j]);
			Dl_info di = { 0 };
			const char *b, *(*fn)(const char *, const char *);
			void *o;

			if (!dladdr((void *)p, &di) || !di.dli_fname)
				break;
			b = strrchr(di.dli_fname, '/');
			b = b ? b + 1 : di.dli_fname;
			if (strncmp(b, "window-buttons", 14))
				break;
			if (!(o = dlopen(di.dli_fname,
			                 RTLD_NOW | RTLD_NOLOAD)))
				return 0;
			fn = (const char *(*)(const char *, const char *))
				dlsym(o, "mkd_buttons_call");
			if (fn)
				fn("release", "");
			dlclose(o);
			if (method_getImplementation(rm[j]) == p)
				return 0;
		}
	return 1;
}
static int
btn_install(void)
{
	static const struct mkd_method_desc trk_ms[] = {
		{ "mouseEntered:", (IMP)hover_ev, "v@:@" },
		{ "mouseExited:", (IMP)hover_ev, "v@:@" },
	};
	char nm[64];
	struct mkd_buttons_vp_contract vp;
	Method um = mkd_buttons_update_method(), vm[2][5];
	int i, j;

	use_vp = 0;
	memset(vm, 0, sizeof(vm));
	for (i = 0; i < 2; i++) {
		pv[i].c = 0;
		if (mkd_buttons_vp_named_contract(pv[i].n, &vp)) {
			pv[i].c = objc_getClass(pv[i].n);
			memcpy(vm[i], &vp, sizeof(vm[i]));
			use_vp = 1;
		}
	}
	if (!use_vp && !um)
		return 0;
	snprintf(nm, sizeof(nm), "MKDButtonTracker_%lx",
	         (unsigned long)(uintptr_t)&btn_install);
	if (!trk && !(trk = mkd_define_class("NSObject", nm, 0, trk_ms,
	                                      LEN(trk_ms), NULL)))
		return 0;
	class_replaceMethod(trk, MKD_SEL("mouseEntered:"), ((IMP)hover_ev),
	                    "v@:@");
	class_replaceMethod(trk, MKD_SEL("mouseExited:"), ((IMP)hover_ev),
	                    "v@:@");
	if (!release_prior())
		return 0;
	for (i = 0; i < 2; i++)
		for (j = 0; pv[i].c && j < 5; j++)
			mkd_hook_install(&pv[i].h[j], vm[i][j],
			                  vp_imps[i][j]);
	if (um)
		mkd_hook_install(&uh, um, (IMP)btn_upd);
	return 1;
}
static int
ready_to_unload(void)
{
	IMP ig;

	if (__atomic_load_n(&en, __ATOMIC_RELAXED) || !hooks_unhook() ||
	    hooks_state(0))
		return 0;
	__atomic_store_n(&inst, 0, __ATOMIC_RELEASE);
	if (!trk)
		return 1;
	ig = method_getImplementation(class_getInstanceMethod(
		(Class)CLS("NSObject"), MKD_SEL("self")));
	if (!ig)
		return 0;
	class_replaceMethod(trk, MKD_SEL("mouseEntered:"), ig, "v@:@");
	class_replaceMethod(trk, MKD_SEL("mouseExited:"), ig, "v@:@");
	return 1;
}
static void
runtime_release(void)
{
	pthread_mutex_lock(&set_mu);
	__atomic_store_n(&en, 0, __ATOMIC_RELAXED);
	if (__atomic_load_n(&inst, __ATOMIC_ACQUIRE)) {
		if (hooks_unhook())
			__atomic_store_n(&inst, 0, __ATOMIC_RELEASE);
	} else {
		release_prior();
	}
	redraw_all();
	clr_imgs();
	free(assets);
	assets = 0;
	memset(&asset_stamp, 0, sizeof(asset_stamp));
	pthread_mutex_unlock(&set_mu);
	if (!__atomic_load_n(&en, __ATOMIC_RELAXED))
		mkd_port_unload(mkd_calls(), ready_to_unload);
}
static int
app_not_running(void)
{
	id *ap = (id *)dlsym(RTLD_DEFAULT, "NSApp");
	id app = ap ? *ap : nil;

	return !app || !MSG(BOOL, app, "isRunning");
}
static void
redraw_all_async(void *ctx)
{
	void *pl = objc_autoreleasePoolPush();

	(void)ctx;
	redraw_all();
	objc_autoreleasePoolPop(pl);
}
struct set_main_ctx {
	const char *dir;
	struct mkd_port_buf *out;
	int rc;
};
static int
runtime_set_locked(const char *dir, const struct mkd_asset_stamp *st,
                   int have_st, struct mkd_port_buf *out)
{
	char *na;

	if (__atomic_load_n(&en, __ATOMIC_ACQUIRE) && assets &&
	    !strcmp(assets, dir) && have_st &&
	    mkd_stamp_eq(&asset_stamp, st) && hooks_state(1))
		return R(0, "PASS: window buttons are styled "
		            "(already applied).\n");
	__atomic_store_n(&en, 0, __ATOMIC_RELEASE);
	clr_imgs();
	free(assets);
	assets = 0;
	memset(&asset_stamp, 0, sizeof(asset_stamp));
	if (!(na = strdup(dir)))
		return R(1, "ERROR: Out of memory\n");
	assets = na;
	if (!load_img(0, 0, 0, 1)) {
		free(assets);
		assets = 0;
		return R(1, "ERROR: No button images in %s\n", dir ? dir : "");
	}
	if (!__atomic_load_n(&inst, __ATOMIC_ACQUIRE)) {
		if (!btn_install()) {
			clr_imgs();
			free(assets);
			assets = 0;
			return R(1, "ERROR: Unsupported AppKit signature\n");
		}
		__atomic_store_n(&inst, 1, __ATOMIC_RELEASE);
	}
	if (have_st)
		asset_stamp = *st;
	__atomic_store_n(&en, 1, __ATOMIC_RELEASE);
	return R(0, "PASS: window buttons are styled.\n");
}
static void
runtime_set_on_main(void *raw)
{
	struct set_main_ctx *c = raw;
	struct mkd_asset_stamp st;
	int have_st = !btn_stamp_read(c->dir, &st);
	void *pl = objc_autoreleasePoolPush();

	pthread_mutex_lock(&set_mu);
	c->rc = runtime_set_locked(c->dir, &st, have_st, c->out);
	pthread_mutex_unlock(&set_mu);
	if (!c->rc)
		redraw_all();
	objc_autoreleasePoolPop(pl);
}
static int
runtime_handle(int ac, const char *const *av, struct mkd_port_buf *out)
{
	if (ac < 1)
		return R(1, "ERROR: usage: set ASSETDIR | restore | verify\n");
	if (!strcmp(av[0], "set")) {
		struct mkd_asset_stamp st;
		int rc, have_st;
		if (ac != 2)
			return R(1, "ERROR: set needs button dir\n");
		have_st = !btn_stamp_read(av[1], &st);
		pthread_mutex_lock(&set_mu);
		if (__atomic_load_n(&en, __ATOMIC_ACQUIRE) && assets &&
		    !strcmp(assets, av[1]) && have_st &&
		    mkd_stamp_eq(&asset_stamp, &st) && hooks_state(1)) {
			pthread_mutex_unlock(&set_mu);
			return R(0, "PASS: window buttons are styled "
			            "(already applied).\n");
		}
		if (!pthread_main_np() &&
		    __atomic_load_n(&inst, __ATOMIC_ACQUIRE)) {
			struct set_main_ctx mc = { av[1], out, 1 };
			pthread_mutex_unlock(&set_mu);
			dispatch_sync_f(dispatch_get_main_queue(), &mc,
			                runtime_set_on_main);
			return mc.rc;
		}
		rc = runtime_set_locked(av[1], &st, have_st, out);
		pthread_mutex_unlock(&set_mu);
		if (!rc) {
			if (pthread_main_np())
				redraw_all();
			else
				dispatch_async_f(dispatch_get_main_queue(),
				                 NULL, redraw_all_async);
		}
		return rc;
	}
	if (!strcmp(av[0], "restore")) {
		runtime_release();
		return R(0, "PASS: window buttons are macOS's again.\n");
	}
	if (!strcmp(av[0], "verify")) {
		int rc;
		pthread_mutex_lock(&set_mu);
		rc = !__atomic_load_n(&en, __ATOMIC_RELAXED) ||
		                     !hooks_state(1) ?
		             R(1, "ERROR: Window buttons are macOS's\n") :
		             R(0, "PASS: window buttons are styled (%s).\n",
		               assets ? assets : "");
		pthread_mutex_unlock(&set_mu);
		return rc;
	}
	return R(1, "ERROR: Unknown command: %s\n", av[0]);
}
MKD_PORT_EXPORT_CALL(mkd_buttons_call, "PASS: released window buttons.\n")
