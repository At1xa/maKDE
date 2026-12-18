#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#include "../dock/frame.h"
#include "../menubar/panel-geometry.h"
#include "../menubar/surface.h"
#include "../objc.h"
#include "../util.h"
#include "dock-items.h"
#include "dock-recent.h"
#include "preview.h"
#include "server-settings.h"

extern id NSGenericException;
extern void NSSetUncaughtExceptionHandler(void (*handler)(id));
extern int mkd_config_save_path(const char *path, CFDictionaryRef cfg);

enum {
	JSON_READ_MUTABLE = 1UL,
	JSON_WRITE_PRETTY = 1UL,
	JSON_WRITE_SORTED = 2UL,
	POLICY_PROHIBITED = 2L,
	STYLE_BORDERLESS = 0UL,
	BACKING_BUFFERED = 2UL
};

struct cli_context {
	int argc;
	char **argv;
	int rc;
};

static void
render_need(int cond, const char *reason)
{
	if (!cond)
		mkd_raise(NSGenericException, reason);
}

int
mkd_panel_parse_int_range(const char *s, long lo, long hi, long *out)
{
	char *end;
	long v;
	if (!s || !*s || isspace((unsigned char)*s))
		return 0;
	errno = 0;
	v = strtol(s, &end, 10);
	return !errno && end != s && !*end && v >= lo && v <= hi ?
	               (*out = v, 1) :
	               0;
}

int
mkd_panel_parse_double_range(const char *s, double lo, double hi, int gt_lo,
                             double *out)
{
	char *end;
	double v;
	if (!s || !*s || isspace((unsigned char)*s) ||
	    (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')))
		return 0;
	errno = 0;
	v = strtod(s, &end);
	return !errno && end != s && !*end && isfinite(v) &&
	                       (gt_lo ? v > lo : v >= lo) && v <= hi ?
	               (*out = v, 1) :
	               0;
}
enum {
	SET_INT,
	SET_STR,
	SET_BOOL,
	SET_CONTRAST
};
struct setting_spec {
	const char *key, *json, *def_s, *choices;
	int kind, def_i;
	long lo, hi;
};
static const struct setting_spec specs[] = {
	{ "size", "thickness", 0, 0, SET_INT, -1, 20, 256 },
	{ "opacity", "opacityMode", "adaptive", "adaptive|translucent|opaque",
	  SET_STR, 0, 0, 0 },
	{ "blur", "blurStrength", 0, 0, SET_INT, 15, 0, 15 },
	{ "noise", "noiseStrength", 0, 0, SET_INT, 5, 0, 14 },
	{ "floating", "floating", 0, 0, SET_BOOL, 1, 0, 1 },
	{ "location", "location", "top", "top|bottom", SET_STR, 0, 0, 0 },
	{ "contrast", "backgroundContrast", 0, 0, SET_CONTRAST, 1, 0, 1 }
};
static const struct setting_spec *
find_setting(const char *key)
{
	size_t i;
	for (i = 0; i < sizeof(specs) / sizeof(*specs); i++)
		if (!strcmp(specs[i].key, key))
			return &specs[i];
	return NULL;
}
static int
in_choices(const char *cs, const char *v)
{
	size_t n = strlen(v);
	const char *p, *q;
	for (p = cs; p && *p; p = q ? q + 1 : NULL)
		if ((size_t)((q = strchr(p, '|')) ?
		                     q - p :
		                     (ptrdiff_t)strlen(p)) == n &&
		    !memcmp(p, v, n))
			return 1;
	return 0;
}
static int
format_setting_val(id parsed, const struct setting_spec *sp, int with_key,
                   char *buf, size_t cap)
{
	static const char *const ck[3] = { "contrast", "intensity",
	                                   "contrastSaturation" };
	id v = mkd_get_string(parsed, sp->json), cv[3];
	const char *pfx = with_key ? sp->key : "";
	const char *sep = with_key ? " " : "";
	int on, n;

	if (sp->kind == SET_STR)
		n = snprintf(buf, cap, "%s%s%s\n", pfx, sep,
		             mkd_kind(v, "NSString") ? mkd_utf8(v) :
		                                       sp->def_s);
	else if (sp->kind == SET_CONTRAST) {
		on = v ? mkd_flag(v) : sp->def_i;
		cv[0] = mkd_get_string(parsed, ck[0]);
		cv[1] = mkd_get_string(parsed, ck[1]);
		cv[2] = mkd_get_string(parsed, ck[2]);
		if (on && mkd_kind(cv[0], "NSNumber") &&
		    mkd_kind(cv[1], "NSNumber") && mkd_kind(cv[2], "NSNumber"))
			n = snprintf(buf, cap, "%s%s%.6g %.6g %.6g\n", pfx,
			             sep, mkd_double(cv[0]), mkd_double(cv[1]),
			             mkd_double(cv[2]));
		else
			n = snprintf(buf, cap, "%s%s%d\n", pfx, sep, on);
	} else
		n = snprintf(
			buf, cap, "%s%s%d\n", pfx, sep,
			sp->kind != SET_INT ? (v ? mkd_flag(v) : sp->def_i) :
			sp->def_i < 0 ? mkd_surface_config(parsed).thickness :
			v             ? (int)lround(mkd_double(v)) :
					sp->def_i);
	return n >= 0 && (size_t)n < cap ? n : -1;
}

int
mkd_panel_format_setting(id parsed, const char *key, char *buf, size_t cap)
{
	const struct setting_spec *sp;
	size_t i, used = 0;
	int n;

	if (!parsed || !key || !buf || !cap)
		return 1;
	if (!strcmp(key, "all")) {
		for (i = 0; i < sizeof(specs) / sizeof(*specs); i++) {
			n = format_setting_val(parsed, &specs[i], 1,
			                       buf + used, cap - used);
			if (n < 0)
				return 1;
			used += (size_t)n;
		}
		return 0;
	}
	sp = find_setting(key);
	if (!sp)
		return 2;
	return format_setting_val(parsed, sp, 0, buf, cap) < 0 ? 1 : 0;
}

static int
get_setting(const char *root, const char *key)
{
	const char *err;
	char buf[512];
	id parsed;
	int rc;

	parsed = mkd_surface_configuration(STR(root), 0);
	if (!mkd_kind(parsed, "NSDictionary"))
		return 1;
	if ((err = mkd_surface_validate(parsed))) {
		fputs(err, stderr);
		return 1;
	}
	if ((rc = mkd_panel_format_setting(parsed, key, buf, sizeof(buf))))
		return rc;
	fputs(buf, stdout);
	return ferror(stdout) ? 1 : 0;
}

static int
apply_one_setting(id parsed, const char *key, int nval,
                  const char *const *vals)
{
	static const char *const ck[3] = { "contrast", "intensity",
	                                   "contrastSaturation" };
	const struct setting_spec *sp = find_setting(key);
	long iv = 0;
	double cv[3] = { 0 };
	int mode = -1, b = 0, i;

	if (!sp || (sp->kind != SET_CONTRAST && nval != 1))
		return 2;
	if (sp->kind == SET_INT) {
		if (!mkd_panel_parse_int_range(vals[0], sp->lo, sp->hi, &iv))
			return 2;
	} else if (sp->kind == SET_STR) {
		if (!in_choices(sp->choices, vals[0]))
			return 2;
	} else if (sp->kind == SET_BOOL) {
		if (!mkd_parse_toggle(vals[0], &b))
			return 2;
		iv = b;
	} else if (nval == 1) {
		if (!mkd_parse_toggle(vals[0], &mode)) {
			if (!strcmp(vals[0], "reset"))
				mode = 2;
			else
				return 2;
		}
	} else if (nval == 3) {
		for (i = 0; i < 3; i++)
			if (!mkd_panel_parse_double_range(vals[i], 0.0, 10.0,
			                                  0, &cv[i]))
				return 2;
		mode = 3;
	} else
		return 2;
	if (sp->kind != SET_CONTRAST)
		mkd_set(parsed, STR(sp->json),
		        sp->kind == SET_INT ? mkd_integer(iv) :
		        sp->kind == SET_STR ? STR(vals[0]) :
		                              mkd_boolean((int)iv));
	else {
		mkd_put(parsed, "backgroundContrast", mkd_boolean(mode != 0));
		for (i = 0; mode >= 2 && i < 3; i++)
			mode == 2 ?
				mkd_del(parsed, STR(ck[i])) :
				mkd_set(parsed, STR(ck[i]), mkd_number(cv[i]));
	}
	return 0;
}

int
mkd_panel_apply_settings(id target, int argc, const char *const *argv)
{
	int i = 0, rc;

	if (!target || argc < 2 || !argv)
		return 2;
	while (i < argc) {
		const char *key = argv[i++];
		const struct setting_spec *sp = find_setting(key);
		int nval = 1;
		double tmp;

		if (!sp || i >= argc)
			return 2;
		if (sp->kind == SET_CONTRAST && i + 2 < argc &&
		    !find_setting(argv[i]) && !find_setting(argv[i + 1]) &&
		    !find_setting(argv[i + 2]) &&
		    mkd_panel_parse_double_range(argv[i], 0.0, 10.0, 0,
		                                 &tmp) &&
		    mkd_panel_parse_double_range(argv[i + 1], 0.0, 10.0, 0,
		                                 &tmp) &&
		    mkd_panel_parse_double_range(argv[i + 2], 0.0, 10.0, 0,
		                                 &tmp))
			nval = 3;
		if ((rc = apply_one_setting(target, key, nval, argv + i)))
			return rc;
		i += nval;
	}
	return 0;
}

static int
set_settings(const char *root, const char *dest, int argc,
             const char *const *argv)
{
	const char *err;
	id parsed, root_doc = nil, data, existing;
	size_t dlen = dest ? strlen(dest) : 0;
	int wrap = dlen >= 12 && !strcmp(dest + dlen - 12, "/config.json");
	int rc;

	if (argc < 2)
		return 2;
	parsed = mkd_surface_configuration(STR(root), JSON_READ_MUTABLE);
	if (!mkd_kind(parsed, "NSMutableDictionary"))
		return 1;
	if ((rc = mkd_panel_apply_settings(parsed, argc, argv)))
		return rc;
	if ((err = mkd_surface_validate(parsed))) {
		fputs(err, stderr);
		return 1;
	}
	if (wrap) {
		id cur_panel, out_panel;

		existing = mkd_json_decode(MSG1(id, CLS("NSData"),
		                                "dataWithContentsOfFile:", id,
		                                STR(dest)),
		                           JSON_READ_MUTABLE);
		root_doc = mkd_kind(existing, "NSMutableDictionary") ?
		                   existing :
		                   mkd_dict();
		cur_panel = mkd_get(root_doc, "panel");
		out_panel = mkd_kind(cur_panel, "NSMutableDictionary") ?
		                    cur_panel :
		                    mkd_dict();
		mkd_panel_apply_settings(out_panel, argc, argv);
		mkd_put(root_doc, "panel", out_panel);
		return mkd_config_save_path(dest, (CFDictionaryRef)root_doc) ==
		                       0 ?
		               0 :
		               1;
	}
	data = mkd_json_encode(parsed, JSON_WRITE_PRETTY | JSON_WRITE_SORTED);
	{
		char dir[PATH_MAX];
		if (dest &&
		    snprintf(dir, sizeof(dir), "%s", dest) <
		            (int)sizeof(dir) &&
		    mkd_parent_dir(dir))
			(void)mkd_mkdir_p(dir);
	}
	return data && MSG2(BOOL, data, "writeToFile:atomically:", id,
	                    STR(dest), BOOL, YES) ?
	               0 :
	               1;
}
static void
render_task_applet(id root, id output, int height)
{
	id model, view, window;
	int width, scale = 2;
	CGContextRef ctx;
	CGImageRef img;
	char err[256] = "";
	render_need(height >= 20 && height <= 256,
	            "Task render height must be 20..256 points");
	MSG1(BOOL, mkd_panel_app_shared(), "setActivationPolicy:", long,
	     POLICY_PROHIBITED);
	model = mkd_ar(MID((id)mkd_dock_items_class(), "new"));
	MV(model, "refresh");
	view = mkd_ar(MSG2(id, MID((id)mkd_panel_preview_class(), "alloc"),
	                    "initWithRoot:model:", id, root, id, model));
	MV1(view, "setRenderingScale:", CGFloat, 2.0);
	mkd_setframe(view, CGRectMake(0, 0, 800, height));
	width = (int)ceil(MSG(CGSize, view, "intrinsicContentSize").width);
	render_need(width > 0 && width <= 8192, "Task snapshot is too wide");
	window = mkd_ar(MSG4(
		id, MID(CLS("NSWindow"), "alloc"),
		"initWithContentRect:styleMask:backing:defer:", CGRect,
		CGRectMake(0, 0, width, height), unsigned long,
		STYLE_BORDERLESS, unsigned long, BACKING_BUFFERED, BOOL, YES));
	MV1(window, "setReleasedWhenClosed:", BOOL, NO);
	MV1(window, "setContentView:", id, view);
	MV1(view, "setWantsLayer:", BOOL, YES);
	MV(view, "layoutSubtreeIfNeeded");
	render_need(MB(view, "contentFits"),
	            "Task and clock allocation overflow");
	MV(view, "displayIfNeeded");
	MV(CLS("CATransaction"), "flush");
	ctx = mkd_frame_context((size_t)(width * scale),
	                         (size_t)(height * scale));
	render_need(ctx != NULL, "Cannot allocate panel image");
	CGContextScaleCTM(ctx, scale, scale);
	MV1(MID(view, "layer"), "renderInContext:", CGContextRef, ctx);
	img = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	render_need(img != NULL, "Cannot create task snapshot image");
	if (!mkd_frame_save_png(img, mkd_fsrep(output), err, sizeof(err))) {
		CGImageRelease(img);
		render_need(0, err[0] ? err : "PNG export failed");
	}
	CGImageRelease(img);
	MV(window, "close");
	mkd_panel_cache_clear();
}
static void
uncaught_handler(id exc)
{
	const char *ns = exc ? mkd_cstr(MID(exc, "name")) : NULL;
	const char *rs = exc ? mkd_cstr(MID(exc, "reason")) : NULL;
	fprintf(stderr, "Panel uncaught exception (%s): %s\n",
	        ns ? ns : "NSException", rs ? rs : "unknown");
}
static void
cli_err(struct cli_context *ctx, const char *msg)
{
	fputs(msg, stderr);
	ctx->rc = 2;
}
static void
run_cli(void *arg)
{
	struct cli_context *ctx = arg;
	int argc = ctx->argc, action, r;
	char **argv = ctx->argv;
	const char *cmd = argc >= 2 ? argv[1] : "";
	long height = 24;
	double duration = 0;
	id model;
	void (^output)(id, unsigned long);

	if (argc == 2 && !strcmp(cmd, "status")) {
		ctx->rc = panelHostStatus(1, nil);
		return;
	}
	if (argc == 3 && !strcmp(cmd, "dock-plugin")) {
		ctx->rc = mkd_dock_plugin_helper_main(argv[2]);
		return;
	}
	if (argc == 3 && !strcmp(cmd, "snapshot")) {
		ctx->rc = panelHostStatus(2, STR(argv[2]));
		return;
	}
	if (argc == 3 && (r = mkd_panel_server_settings(cmd, argv[2])) >= 0) {
		ctx->rc = r;
		return;
	}
	if ((argc == 3 && !strcmp(cmd, "size")) ||
	    (argc == 4 && !strcmp(cmd, "get"))) {
		ctx->rc = get_setting(argv[2], argc == 4 ? argv[3] : "size");
		return;
	}
	if ((argc == 5 && !strcmp(cmd, "configure")) ||
	    (argc >= 6 && !strcmp(cmd, "set"))) {
		if (argc == 5) {
			const char *kv[2] = { "size", argv[4] };
			ctx->rc = set_settings(argv[2], argv[3], 2, kv);
		} else {
			ctx->rc =
				set_settings(argv[2], argv[3], argc - 4,
				             (const char *const *)(argv + 4));
		}
		return;
	}
	if (!strcmp(cmd, "preview") || !strcmp(cmd, "component-preview")) {
		if (argc < 3 || argc > 5)
			return cli_err(ctx, "usage: panel-items preview ROOT "
			                    "[HEIGHT] [SECONDS]\n");
		if (argc >= 4 &&
		    !mkd_panel_parse_int_range(argv[3], 20, 256, &height))
			return cli_err(ctx, "Invalid height\n");
		if (argc == 5 && !mkd_panel_parse_double_range(
					 argv[4], 0.0, HUGE_VAL, 1, &duration))
			return cli_err(ctx, "Invalid duration\n");
		ctx->rc = cmd[0] == 'c' ?
		                  runPanelPreview(STR(argv[2]), (int)height,
		                                  duration) :
		                  runIntegratedPanel(STR(argv[2]), duration,
		                                     (int)height);
		return;
	}
	if ((argc == 3 || argc == 4) && !strcmp(cmd, "panel")) {
		if (argc == 4 && !mkd_panel_parse_double_range(
					 argv[3], 0.0, HUGE_VAL, 1, &duration))
			return cli_err(ctx, "Invalid duration\n");
		ctx->rc = runIntegratedPanel(STR(argv[2]), duration, 0);
		return;
	}
	if (!strcmp(cmd, "render")) {
		if (argc < 4 || argc > 5)
			return cli_err(ctx, "usage: panel-items render ROOT "
			                    "OUTPUT [HEIGHT]\n");
		if (argc == 5 &&
		    !mkd_panel_parse_int_range(argv[4], 20, 256, &height))
			return cli_err(ctx, "Invalid height\n");
		return render_task_applet(STR(argv[2]), STR(argv[3]),
		                          (int)height);
	}
	action = !strcmp(cmd, "open") || !strcmp(cmd, "reveal");
	if (argc < 2 || argc > 3 ||
	    (strcmp(cmd, "list") && strcmp(cmd, "watch") && !action) ||
	    (action ? argc != 3 : argc != 2))
		return cli_err(
			ctx,
			"usage: panel-items list | watch | open ITEM_ID | "
			"reveal ITEM_ID | render ROOT OUTPUT [HEIGHT] | "
			"preview ROOT [HEIGHT] [SECONDS] | "
			"panel ROOT [SECONDS] | "
			"get ROOT KEY | set ROOT DEST KEY VALUE [I S]\n");
	model = mkd_ar(MID((id)mkd_dock_items_class(), "new"));
	output = ^(id items, unsigned long rev) {
	  id dict = mkd_dict(), data;
	  mkd_put(dict, "revision", mkd_num_u(rev)),
		  mkd_put(dict, "items", items);
	  if ((data = mkd_json_encode(dict, JSON_WRITE_SORTED)))
		  fwrite(MSG(const void *, data, "bytes"), 1,
			 mkd_length(data), stdout),
			  fputc('\n', stdout), fflush(stdout);
	};
	if (!strcmp(cmd, "watch")) {
		MV1(model, "setChanged:", void (^)(id, unsigned long), output);
		MV(model, "start");
		MV(MC("NSRunLoop", "mainRunLoop"), "run");
	} else if (!strcmp(cmd, "list")) {
		MV(model, "refresh");
		output(MID(model, "items"),
		       MSG(unsigned long, model, "revision"));
	} else {
		__block int done = 0, res = 0;
		void (^cb)(id) = ^(id err) {
		  if (err) {
			  const char *d =
				  mkd_cstr(MID(err, "localizedDescription"));
			  fprintf(stderr, "%s\n", d ? d : "error");
			  res = 1;
		  }
		  done = 1;
		  CFRunLoopStop(CFRunLoopGetMain());
		};
		MV(model, "refresh");
		MSG3(void, model,
		     "performAction:item:completion:", unsigned long,
		     cmd[0] == 'r' ? MKDDockActionReveal : MKDDockActionOpen,
		     id, STR(argv[2]), void (^)(id), cb);
		while (!done)
			CFRunLoopRun();
		ctx->rc = res;
		return;
	}
	MV(model, "stop");
}

static void
catch_cli(id exc, void *arg)
{
	struct cli_context *ctx = arg;
	const char *rs = exc ? mkd_cstr(MID(exc, "reason")) : NULL;
	fprintf(stderr, "%s\n", rs ? rs : "Panel error");
	ctx->rc = 1;
}

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	struct cli_context ctx = { argc, argv, 0 };

	NSSetUncaughtExceptionHandler(uncaught_handler);
	mkd_try_catch(run_cli, &ctx, catch_cli);
	objc_autoreleasePoolPop(pool);
	return ctx.rc;
}
