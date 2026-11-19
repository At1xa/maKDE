#define _DARWIN_C_SOURCE
#include <CommonCrypto/CommonDigest.h>
#include <ImageIO/ImageIO.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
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
#include "../image.h"
#include "../inject/calls.h"
#include "../inject/unload.h"
#include "../objc-hook.h"
#include "../objc.h"
#define MKD_STAMP_IMAGE
#include "asset-stamp.h"
#include "dock-objc.h"
#include "port.h"
#define EF(...) mkd_port_reply(out, 1, "ERROR: " __VA_ARGS__)
#define OK(...) mkd_port_reply(out, 0, "PASS: " __VA_ARGS__)
#define RSEL "setReplacementAppImage:usesIconServices:glassCompositingFilter:"
#define ISF(t)                              \
        (mkd_kind(t, "DOCKDesktopTile") && \
         ceq(MID(t, "bundleIdentifier"), "com.apple.finder"))
static CGImageRef f_exp, t_img[2];
static id f_tile, t_tile;
static CGRect f_ref;
static char *f_path, *t_path, t_err[256];
static struct mkd_asset_stamp f_stamp, t_stamp[2];
static int f_ours, t_ours;
static unsigned long f_reapp;
static struct mkd_hook thooks[4], thook;
static pthread_mutex_t tlk;
static pthread_once_t tlk_once = PTHREAD_ONCE_INIT;
static void
tlk_init(void)
{
	pthread_mutexattr_t attr;
	pthread_mutexattr_init(&attr);
	pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(&tlk, &attr);
	pthread_mutexattr_destroy(&attr);
}
static void
tlk_lock(void)
{
	pthread_once(&tlk_once, tlk_init);
	pthread_mutex_lock(&tlk);
}
static void
tlk_unlock(void)
{
	pthread_mutex_unlock(&tlk);
}
static void
finder_clear(void)
{
	Z(f_exp, CGImageRelease(f_exp));
	f_exp = 0;
	mkd_assign(&f_tile, nil);
	free(f_path);
	f_path = 0;
	memset(&f_stamp, 0, sizeof(f_stamp));
}
static int trash_full(id t, BOOL *v, struct mkd_port_buf *out);
static int trash_apply(struct mkd_port_buf *out);
static int
ceq(id o, const char *lit)
{
	return mkd_eq_cstr(o, lit);
}
static id
tile_of(const char *ty, id rcls, struct mkd_port_buf *out)
{
	id tx = MC("DOCKInstallTransaction", "new"), rows, res = nil;
	unsigned long i, n;
	if (!tx || !RESP(tx, "dockContents") ||
	    !RESP(tx, "tileForIdentifer:")) {
		MR(tx);
		EF("Unsupported Dock tx\n");
		return nil;
	}
	for (rows = MID(tx, "dockContents"), i = 0, n = mkd_count(rows);
	     i < n; i++) {
		id r = mkd_at(rows, i);
		if (!ceq(mkd_get(r, "type"), ty))
			continue;
		if (res) {
			MR(tx);
			EF("Multiple %s tiles\n", ty);
			return nil;
		}
		res = MSG1(id, tx, "tileForIdentifer:", int,
		           MSG(int, mkd_get(r, "id"), "intValue"));
	}
	if (MR(tx),
	    !res || (rcls && !MSG1(BOOL, res, "isKindOfClass:", id, rcls))) {
		EF("%s tile unavailable\n", ty);
		return nil;
	}
	return res;
}
static CGImageRef
cur_img(id t, struct mkd_port_buf *out)
{
	id ly = mkd_ivar_obj(t, "_layer"), im;
	if (!ly || !RESP(ly, "imageLayer") ||
	    !(im = MID(MID(ly, "imageLayer"), "contents")) ||
	    CFGetTypeID(im) != CGImageGetTypeID()) {
		EF("Dock tile has no CGImage\n");
		return (CGImageRef)0;
	}
	return (CGImageRef)im;
}
static CGImageRef
saved_orig(id t, struct mkd_port_buf *out)
{
	id ly = mkd_ivar_obj(t, "_layer"), sv;
	Ivar iv = ly ? GIV(object_getClass(ly), "_savedImageInfo") : 0;
	if (!iv) {
		EF("Missing saved-image slot\n");
		return (CGImageRef)0;
	}
	sv = mkd_ivar_obj(object_getIvar(ly, iv), "_image");
	return sv && CFGetTypeID(sv) == CGImageGetTypeID() ? (CGImageRef)sv :
	                                                     cur_img(t, out);
}
static CGRect
body_of(CGImageRef im)
{
	size_t w = 0, h = 0;
	unsigned char *px = mkd_image_pixels(im, &w, &h);
	CGRect b = px ? mkd_image_alpha_bounds(px, (int)w, (int)h, 128) :
	                CGRectNull;
	free(px);
	return b;
}
static CGImageRef
fit_img(const char *p, CGImageRef ref, const char *ms,
        struct mkd_port_buf *out, struct mkd_asset_stamp *st)
{
	CGImageRef src = mkd_stamp_load_image(p, st), fit;
	const char *er = 0;
	if (!src) {
		EF("%s\n", ms);
		return (CGImageRef)0;
	}
	fit = mkd_image_fitted(src, ref, &er);
	CGImageRelease(src);
	Z(!fit, EF("%s\n", er ? er : "Cannot fit image"));
	return fit;
}
static void
apply_img(id t, CGImageRef im, int *ours)
{
	*ours = 1;
	MSG3(void, t, RSEL, id, (id)im, BOOL, NO, id, nil);
	*ours = 0;
	MV(CLS("CATransaction"), "flush");
}
static int
rest_px(id t, int *ours, struct mkd_port_buf *out)
{
	CGImageRef orig = saved_orig(t, out), cur;
	int same;
	if (!orig)
		return 0;
	CGImageRetain(orig);
	*ours = 1;
	MV(t, "removeReplacementAppImage");
	*ours = 0;
	MV(CLS("CATransaction"), "flush");
	cur = cur_img(t, out);
	same = cur && mkd_image_equal(cur, orig);
	CGImageRelease(orig);
	return same;
}
static void
sync_tile(id s, int frc)
{
	tlk_lock();
	if (!f_ours && f_exp && ISF(s))
		Z(frc || s != f_tile || !mkd_image_equal(cur_img(s, 0), f_exp),
		  (apply_img(s, f_exp, &f_ours), mkd_assign(&f_tile, s),
		   f_reapp++));
	if (!t_ours && t_tile && s == t_tile) {
		BOOL fl = NO;
		Z((frc || (!trash_full(s, &fl, 0) &&
		           !mkd_image_equal(cur_img(s, 0), t_img[fl != 0]))) &&
		          trash_apply(0),
		  snprintf(t_err, 256, "Trash re-apply failed"));
	}
	tlk_unlock();
}
static void
th_rm(id s, SEL c)
{
	ENT;
	((void (*)(id, SEL))thooks[0].original)(s, c);
	sync_tile(s, 1);
	LV;
}
static void
th_set(id s, SEL c, uintptr_t a, uintptr_t b, uintptr_t d, uintptr_t e)
{
	IMP o = dock_hook_orig(thooks + 1, 3, c);
	ENT;
	Z(o, ((void (*)(id, SEL, uintptr_t, uintptr_t, uintptr_t,
	                uintptr_t))o)(s, c, a, b, d, e));
	sync_tile(s, 0);
	LV;
}
static const struct dock_method_hook th_specs[4] = {
	{ "removeReplacementAppImage", EV, (IMP)th_rm },
	{ "setImage:preferredGlassBackgroundStyle:", "v32@0:8@16q24",
	  (IMP)th_set },
	{ "setImage:preferredGlassBackgroundStyle:glassCompositingFilter:",
	  "v40@0:8@16q24@32", (IMP)th_set },
	{ "setImage:preferredGlassBackgroundStyle:glassCompositingFilter:"
	  "sdfElementContents:",
	  "v48@0:8@16q24@32@40", (IMP)th_set }
};
static int
th_inst(id t, struct mkd_port_buf *out)
{
	Method ms[4];
	const char *msel;
	if (dock_hooks_state(thooks, 4, 1))
		return 0;
	if ((msel = dock_methods(object_getClass(t), th_specs, 4, ms)))
		return EF("Missing %s\n", msel);
	dock_hooks_set(thooks, ms, th_specs, 4, 1);
	return 0;
}
static int
th_rm_last(int rf, int rt, struct mkd_port_buf *out)
{
	size_t i;
	if ((f_exp && !rf) || (t_tile && !rt))
		return 0;
	for (i = 0; i < 4; i++)
		if (thooks[i].method && !dock_hook_active(&thooks[i]))
			return EF("Another plug-in changed tile handling\n");
	mkd_hook_table_remove(thooks, 4);
	return 0;
}
static int
finder_chk(id t, struct mkd_port_buf *out)
{
	CGImageRef c;
	if (!f_exp || f_tile != t)
		return EF("No active Finder tile theme\n");
	if (!(c = cur_img(t, out)) || !mkd_image_equal(c, f_exp))
		return EF("Finder Dock layer diverged\n");
	return dock_hooks_state(thooks, 4, 1) ?
	               0 :
	               EF("Finder tile hook inactive\n");
}
static int
finder_exec(const char *cmd, const char *path, struct mkd_port_buf *out)
{
	id t = tile_of("finder", nil, out);
	if (!t || (!ISF(t) && EF("Finder identity mismatch\n")))
		return 1;
	if (!strcmp(cmd, "set")) {
		CGImageRef ref, rep, cur;
		CGRect rb;
		struct mkd_asset_stamp st;
		if (f_exp && f_path && !strcmp(f_path, path) &&
		    !mkd_stamp_file(path, MKD_STAMP_IMG_MAX, 0, 0, &st) &&
		    mkd_stamp_eq(&f_stamp, &st) && !finder_chk(t, 0))
			return OK("Finder Dock layer already matches.\n");
		if (!(ref = saved_orig(t, out)) ||
		    !(rep = fit_img(path, ref, "Cannot read image", out, &st)))
			return 1;
		if (!RESP(t, RSEL) || th_inst(t, out))
			return CGImageRelease(rep),
			       RESP(t, RSEL) ? 1 : EF("Unsupported setter\n");
		Z(f_exp, CGImageRelease(f_exp));
		f_exp = rep;
		free(f_path);
		f_path = strdup(path);
		f_stamp = st;
		f_ref = body_of(ref);
		apply_img(t, f_exp, &f_ours);
		mkd_assign(&f_tile, t);
		if (!(cur = cur_img(t, out)) || !mkd_image_equal(cur, rep)) {
			th_rm_last(1, 0, 0);
			rest_px(t, &f_ours, 0);
			finder_clear();
			return EF("Live layer differs from replacement\n");
		}
		rb = body_of(cur);
		return OK("Finder Dock layer matches replacement pixels.\n"
		          "Rendered %gx%g at (%g,%g); original %gx%g at "
		          "(%g,%g).\n",
		          rb.size.width, rb.size.height, rb.origin.x,
		          rb.origin.y, f_ref.size.width, f_ref.size.height,
		          f_ref.origin.x, f_ref.origin.y);
	}
	if (!strcmp(cmd, "verify"))
		return finder_chk(t, out) ?
		               1 :
		               OK("Finder Dock layer matches; %lu resets.\n",
		                  f_reapp);
	if (!strcmp(cmd, "restore")) {
		int ok;
		if (!f_exp)
			return OK("Finder Dock layer was not themed.\n");
		if (th_rm_last(1, 0, out))
			return 1;
		ok = rest_px(t, &f_ours, out);
		finder_clear();
		return ok ? OK("Finder Dock layer restored.\n") :
		            EF("Restore verification failed\n");
	}
	return EF("Unknown command: %s\n", cmd);
}
static int
trash_full(id t, BOOL *val, struct mkd_port_buf *out)
{
	return rd_iv(t, "_trashFull", val, sizeof(*val), "!B") ?
	               EF("Unsupported Trash state field\n") :
	               0;
}
static int
trash_apply(struct mkd_port_buf *out)
{
	BOOL fl = NO;
	if (!t_tile || !t_img[0] || !t_img[1])
		return EF("No Trash theme\n");
	return trash_full(t_tile, &fl, out) ?
	               1 :
	               (apply_img(t_tile, t_img[fl != 0], &t_ours), 0);
}
static void
trash_chg(id s, SEL c, BOOL v)
{
	ENT;
	((void (*)(id, SEL, BOOL))thook.original)(s, c, v);
	tlk_lock();
	Z(s == t_tile && trash_apply(0),
	  snprintf(t_err, 256, "Trash state apply failed"));
	tlk_unlock();
	LV;
}
static int
trash_verify(struct mkd_port_buf *out)
{
	BOOL fl = NO;
	CGImageRef c;
	if (t_err[0])
		return EF("%s\n", t_err);
	if (!t_tile || t_tile != tile_of("trash", CLS("DOCKTrashTile"), out))
		return EF("No active Trash theme\n");
	if (trash_full(t_tile, &fl, out))
		return 1;
	if (!(c = cur_img(t_tile, out)) ||
	    !mkd_image_equal(c, t_img[fl != 0]))
		return EF("Trash pixels diverged\n");
	return dock_hook_active(&thook) && dock_hooks_state(thooks, 4, 1) ?
	               0 :
	               EF("Trash state hook inactive\n");
}
static int
trash_restore(struct mkd_port_buf *out)
{
	int i, rc = 0;
	if (thook.method && !dock_hook_active(&thook))
		return EF("Another plug-in changed Trash\n");
	if (th_rm_last(0, 1, out))
		return 1;
	mkd_hook_remove(&thook);
	if (t_tile) {
		int same = rest_px(t_tile, &t_ours, out);
		MR(t_tile);
		t_tile = nil;
		Z(!same, rc = EF("Original Trash pixels not restored\n"));
	}
	for (i = 0; i < 2; i++) {
		Z(t_img[i], CGImageRelease(t_img[i]));
		t_img[i] = 0;
	}
	memset(t_stamp, 0, sizeof(t_stamp));
	t_err[0] = 0;
	free(t_path);
	t_path = 0;
	return rc;
}
static int
trash_exec(const char *cmd, const char *path, struct mkd_port_buf *out)
{
	BOOL fl = NO;
	if (!strcmp(cmd, "set") && t_tile && t_path && !strcmp(t_path, path) &&
	    !trash_verify(0)) {
		char src0[1024], src1[1024];
		struct mkd_asset_stamp st0, st1;
		snprintf(src0, sizeof(src0), "%s/user-trash/256.png", path);
		snprintf(src1, sizeof(src1), "%s/user-trash-full/256.png",
		         path);
		if (!mkd_stamp_file(src0, MKD_STAMP_IMG_MAX, 0, 0, &st0) &&
		    !mkd_stamp_file(src1, MKD_STAMP_IMG_MAX, 0, 0, &st1) &&
		    mkd_stamp_eq(&t_stamp[0], &st0) &&
		    mkd_stamp_eq(&t_stamp[1], &st1))
			cmd = "verify";
	}
	if (!strcmp(cmd, "set")) {
		id t = tile_of("trash", CLS("DOCKTrashTile"), out);
		Method m;
		char *arg;
		CGImageRef pr[2] = { 0, 0 };
		struct mkd_asset_stamp st[2];
		int i;
		if (!t)
			return 1;
		m = class_getInstanceMethod(object_getClass(t),
		                            SR("changeState:"));
		arg = m ? method_copyArgumentType(m, 2) : 0;
		if (!m || !arg || strcmp(arg, "B")) {
			free(arg);
			return EF("Unsupported Trash method\n");
		}
		free(arg);
		for (i = 0; i < 2; i++) {
			char src[1024], rp[256];
			CGImageRef ref;
			snprintf(src, 1024, "%s/%s/256.png", path,
			         i ? "user-trash-full" : "user-trash");
			snprintf(rp, 256,
			         "/System/Library/CoreServices/Dock.app/"
			         "Contents/Resources/trash%s@2x.png",
			         i ? "full" : "empty");
			ref = mkd_image_load(rp);
			pr[i] = ref ? fit_img(src, ref, "Cannot read Trash",
			                      out, &st[i]) :
			              0;
			ref ? CGImageRelease(ref) :
			      (void)EF("Cannot read Trash image\n");
			if (!pr[i]) {
				Z(pr[0], CGImageRelease(pr[0]));
				return 1;
			}
		}
		if (t_tile == t && dock_hook_active(&thook) &&
		    dock_hooks_state(thooks, 4, 1)) {
			Z(t_img[0], CGImageRelease(t_img[0]));
			Z(t_img[1], CGImageRelease(t_img[1]));
			t_img[0] = pr[0];
			t_img[1] = pr[1];
			free(t_path);
			t_path = strdup(path);
			t_stamp[0] = st[0];
			t_stamp[1] = st[1];
			t_err[0] = 0;
		} else {
			if ((t_tile && trash_restore(out)) ||
			    th_inst(t, out)) {
				CGImageRelease(pr[0]);
				CGImageRelease(pr[1]);
				return 1;
			}
			t_tile = MT(t);
			t_img[0] = pr[0];
			t_img[1] = pr[1];
			t_path = strdup(path);
			t_stamp[0] = st[0];
			t_stamp[1] = st[1];
			mkd_hook_install(&thook, m, (IMP)trash_chg);
		}
		if (trash_apply(out) || trash_verify(out)) {
			trash_restore(0);
			return 1;
		}
	} else if (!strcmp(cmd, "verify")) {
		if (trash_verify(out))
			return 1;
	} else if (!strcmp(cmd, "restore"))
		return !t_tile ? OK("Dock Trash was not themed.\n") :
		       trash_restore(out) ? 1 :
		                            OK("stock Trash restored.\n");
	else
		return EF("Unknown command: %s\n", cmd);
	return trash_full(t_tile, &fl, out) ?
	               1 :
	               OK("Dock Trash themed (%s).\n", fl ? "full" : "empty");
}
static int
ready_to_unload(void)
{
	return !dock_hooks_state(thooks, 4, 0) && !thook.method;
}
static void
runtime_release(void)
{
	struct mkd_port_buf ign = { 0, 0, 0 };
	tlk_lock();
	Z(f_exp, finder_exec("restore", "", &ign));
	finder_clear();
	Z(t_tile, trash_restore(0));
	th_rm_last(1, 1, 0);
	tlk_unlock();
	free(ign.data);
	Z(ready_to_unload(), mkd_port_unload(mkd_calls(), ready_to_unload));
}
static int
runtime_handle(int ac, const char *const *av, struct mkd_port_buf *out)
{
	int rc;
	tlk_lock();
	rc = ac != 3                  ? EF("usage: KIND COMMAND PATH\n") :
	     !strcmp(av[0], "finder") ? finder_exec(av[1], av[2], out) :
	     !strcmp(av[0], "trash")  ? trash_exec(av[1], av[2], out) :
	                                EF("Unknown tile kind: %s\n", av[0]);
	tlk_unlock();
	return rc;
}
