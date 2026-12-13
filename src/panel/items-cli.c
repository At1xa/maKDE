#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../dock/frame.h"
#include "../menubar/panel-geometry.h"
#include "../menubar/surface.h"
#include "../objc.h"
#include "dock-items.h"
#include "preview.h"
#include "server-settings.h"

extern id NSGenericException;
extern void NSSetUncaughtExceptionHandler(void (*handler)(id));

enum {
	JSON_READ_MUTABLE = 1UL,
	JSON_WRITE_PRETTY = 1UL,
	JSON_WRITE_SORTED = 2UL,
	POLICY_PROHIBITED = 2L,
	STYLE_BORDERLESS = 0UL,
	BACKING_BUFFERED = 2UL,
	DOCK_ACTION_OPEN = 0UL,
	DOCK_ACTION_REVEAL = 1UL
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
		mak4_raise(NSGenericException, reason);
}

static int
parse_int_range(const char *s, long lo, long hi, long *out)
{
	char *end;
	long v;
	if (!s || !*s || isspace((unsigned char)*s))
		return 0;
	errno = 0, v = strtol(s, &end, 10);
	return !errno && end != s && !*end && v >= lo && v <= hi ?
	               (*out = v, 1) :
	               0;
}
static int
parse_double_range(const char *s, double lo, double hi, int gt_lo, double *out)
{
	char *end;
	double v;
	if (!s || !*s || isspace((unsigned char)*s) ||
	    (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')))
		return 0;
	errno = 0, v = strtod(s, &end);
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
	{ "blur", "blurStrength", "off", 0, SET_INT, 15, 0, 15 },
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
get_setting(const char *root, const char *key)
{
	const struct setting_spec *sp = find_setting(key);
	const char *err;
	id parsed, v;
	if (!sp)
		return 2;
	parsed = mak4_surface_configuration(STR(root), 0);
	if (!mak4_kind(parsed, "NSDictionary"))
		return 1;
	if ((err = mak4_surface_validate(parsed)))
		return fputs(err, stderr), 1;
	v = mak4_get_string(parsed, sp->json);
	if (sp->kind == SET_STR)
		puts(mak4_kind(v, "NSString") ? mak4_utf8(v) : sp->def_s);
	else
		printf("%d\n",
		       sp->kind != SET_INT ? (v ? mak4_flag(v) : sp->def_i) :
		       sp->def_i < 0 ? mak4_surface_config(parsed).thickness :
		       v             ? (int)lround(mak4_double(v)) :
		                       sp->def_i);
	return ferror(stdout) ? 1 : 0;
}
static int
set_setting(const char *root, const char *dest, const char *key, int nval,
            char **vals)
{
	static const char *const ck[3] = { "contrast", "intensity",
	                                   "contrastSaturation" };
	const struct setting_spec *sp = find_setting(key);
	const char *err;
	long iv = 0;
	double cv[3] = { 0 };
	int mode = -1, i;
	id parsed, data;
	if (!sp || (sp->kind != SET_CONTRAST && nval != 1))
		return 2;
	if (sp->kind == SET_INT) {
		if (!(sp->def_s && !strcmp(vals[0], sp->def_s)) &&
		    !parse_int_range(vals[0], sp->lo, sp->hi, &iv))
			return 2;
	} else if (sp->kind == SET_STR) {
		if (!in_choices(sp->choices, vals[0]))
			return 2;
	} else if (sp->kind == SET_BOOL) {
		if (in_choices("1|true", vals[0]))
			iv = 1;
		else if (!in_choices("0|false", vals[0]))
			return 2;
	} else if (nval == 1) {
		mode = in_choices("0|off", vals[0]) ? 0 :
		       in_choices("1|on", vals[0])  ? 1 :
		       !strcmp(vals[0], "reset")    ? 2 :
		                                      -1;
		if (mode < 0)
			return 2;
	} else if (nval == 3) {
		for (i = 0; i < 3; i++)
			if (!parse_double_range(vals[i], 0.0, 10.0, 0, &cv[i]))
				return 2;
		mode = 3;
	} else
		return 2;
	parsed = mak4_surface_configuration(STR(root), JSON_READ_MUTABLE);
	if (!mak4_kind(parsed, "NSMutableDictionary"))
		return 1;
	if (sp->kind != SET_CONTRAST)
		mak4_set(parsed, STR(sp->json),
		         sp->kind == SET_INT ? mak4_integer(iv) :
		         sp->kind == SET_STR ? STR(vals[0]) :
		                               mak4_boolean((int)iv));
	else {
		mak4_put(parsed, "backgroundContrast",
		         mak4_boolean(mode != 0));
		for (i = 0; mode >= 2 && i < 3; i++)
			mode == 2 ? mak4_del(parsed, STR(ck[i])) :
				    mak4_set(parsed, STR(ck[i]),
				             mak4_number(cv[i]));
	}
	if ((err = mak4_surface_validate(parsed)))
		return fputs(err, stderr), 1;
	data = mak4_json_encode(parsed, JSON_WRITE_PRETTY);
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
	MSG1(BOOL, MC("NSApplication", "sharedApplication"),
	     "setActivationPolicy:", long, POLICY_PROHIBITED);
	model = mak4_ar(MID((id)mak4_dock_items_class(), "new"));
	MV(model, "refresh");
	view = mak4_ar(MSG2(id, MID((id)mak4_panel_preview_class(), "alloc"),
	                    "initWithRoot:model:", id, root, id, model));
	MV1(view, "setRenderingScale:", CGFloat, 2.0);
	mak4_setframe(view, CGRectMake(0, 0, 800, height));
	width = (int)ceil(MSG(CGSize, view, "intrinsicContentSize").width);
	render_need(width > 0 && width <= 8192, "Task snapshot is too wide");
	window = mak4_ar(MSG4(
		id, MID(CLS("NSWindow"), "alloc"),
		"initWithContentRect:styleMask:backing:defer:", CGRect,
		CGRectMake(0, 0, width, height), unsigned long,
		STYLE_BORDERLESS, unsigned long, BACKING_BUFFERED, BOOL, YES));
	MV1(window, "setReleasedWhenClosed:", BOOL, NO),
		MV1(window, "setContentView:", id, view),
		MV1(view, "setWantsLayer:", BOOL, YES),
		MV(view, "layoutSubtreeIfNeeded");
	render_need(MB(view, "contentFits"),
	            "Task and clock allocation overflow");
	MV(view, "displayIfNeeded"), MV(CLS("CATransaction"), "flush");
	ctx = mak4_frame_context((size_t)(width * scale),
	                         (size_t)(height * scale));
	render_need(ctx != NULL, "Cannot allocate panel image");
	CGContextScaleCTM(ctx, scale, scale);
	MV1(MID(view, "layer"), "renderInContext:", CGContextRef, ctx);
	img = CGBitmapContextCreateImage(ctx), CGContextRelease(ctx);
	render_need(img != NULL, "Cannot create task snapshot image");
	if (!mak4_frame_save_png(img, mak4_fsrep(output), err, sizeof(err)))
		CGImageRelease(img),
			render_need(0, err[0] ? err : "PNG export failed");
	CGImageRelease(img), MV(window, "close"), mak4_panel_cache_clear();
}
static void
uncaught_handler(id exc)
{
	const char *ns = exc ? mak4_cstr(MID(exc, "name")) : NULL;
	const char *rs = exc ? mak4_cstr(MID(exc, "reason")) : NULL;
	fprintf(stderr, "Panel uncaught exception (%s): %s\n",
	        ns ? ns : "NSException", rs ? rs : "unknown");
}
static void
cli_err(struct cli_context *ctx, const char *msg)
{
	fputs(msg, stderr), ctx->rc = 2;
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

	if (argc == 2 && !strcmp(cmd, "status"))
		return (void)(ctx->rc = panelHostStatus(1, nil));
	if (argc == 3 && !strcmp(cmd, "snapshot"))
		return (void)(ctx->rc = panelHostStatus(2, STR(argv[2])));
	if (argc == 3 && (r = mak4_panel_server_settings(cmd, argv[2])) >= 0)
		return (void)(ctx->rc = r);
	if ((argc == 3 && !strcmp(cmd, "size")) ||
	    (argc == 4 && !strcmp(cmd, "get")))
		return (void)(ctx->rc = get_setting(
				      argv[2], argc == 4 ? argv[3] : "size"));
	if ((argc == 5 && !strcmp(cmd, "configure")) ||
	    (argc >= 6 && !strcmp(cmd, "set")))
		return (void)(ctx->rc = argc == 5 ?
		                                set_setting(argv[2], argv[3],
		                                            "size", 1,
		                                            argv + 4) :
		                                set_setting(argv[2], argv[3],
		                                            argv[4], argc - 5,
		                                            argv + 5));
	if (!strcmp(cmd, "preview") || !strcmp(cmd, "component-preview")) {
		if (argc < 3 || argc > 5)
			return cli_err(ctx, "usage: panel-items preview ROOT "
			                    "[HEIGHT] [SECONDS]\n");
		if (argc >= 4 && !parse_int_range(argv[3], 20, 256, &height))
			return cli_err(ctx, "Invalid height\n");
		if (argc == 5 &&
		    !parse_double_range(argv[4], 0.0, HUGE_VAL, 1, &duration))
			return cli_err(ctx, "Invalid duration\n");
		ctx->rc = cmd[0] == 'c' ?
		                  runPanelPreview(STR(argv[2]), (int)height,
		                                  duration) :
		                  runIntegratedPanel(STR(argv[2]), duration,
		                                     (int)height);
		return;
	}
	if ((argc == 3 || argc == 4) &&
	    (!strcmp(cmd, "panel") || !strcmp(cmd, "menubar"))) {
		if (argc == 4 &&
		    !parse_double_range(argv[3], 0.0, HUGE_VAL, 1, &duration))
			return cli_err(ctx, "Invalid duration\n");
		ctx->rc =
			cmd[0] == 'm' ?
				runMenuBarPanel(STR(argv[2]), duration, 0) :
				runIntegratedPanel(STR(argv[2]), duration, 0);
		return;
	}
	if (!strcmp(cmd, "render")) {
		if (argc < 4 || argc > 5)
			return cli_err(ctx, "usage: panel-items render ROOT "
			                    "OUTPUT [HEIGHT]\n");
		if (argc == 5 && !parse_int_range(argv[4], 20, 256, &height))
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
			"panel ROOT [SECONDS] | menubar ROOT [SECONDS] | "
			"get ROOT KEY | set ROOT DEST KEY VALUE [I S]\n");
	model = mak4_ar(MID((id)mak4_dock_items_class(), "new"));
	output = ^(id items, unsigned long rev) {
	  id dict = mak4_dict(), data;
	  mak4_put(dict, "revision", mak4_num_u(rev)),
		  mak4_put(dict, "items", items);
	  if ((data = mak4_json_encode(dict, JSON_WRITE_SORTED)))
		  fwrite(MSG(const void *, data, "bytes"), 1,
			 mak4_length(data), stdout),
			  fputc('\n', stdout), fflush(stdout);
	};
	if (!strcmp(cmd, "watch"))
		MV1(model, "setChanged:", void (^)(id, unsigned long), output),
			MV(model, "start"),
			MV(MC("NSRunLoop", "mainRunLoop"), "run");
	else if (!strcmp(cmd, "list"))
		MV(model, "refresh"),
			output(MID(model, "items"),
			       MSG(unsigned long, model, "revision"));
	else {
		__block int done = 0, res = 0;
		void (^cb)(id) = ^(id err) {
		  if (err) {
			  const char *d =
				  mak4_cstr(MID(err, "localizedDescription"));
			  fprintf(stderr, "%s\n", d ? d : "error"), res = 1;
		  }
		  done = 1, CFRunLoopStop(CFRunLoopGetMain());
		};
		MV(model, "refresh");
		MSG3(void, model,
		     "performAction:item:completion:", unsigned long,
		     cmd[0] == 'r' ? DOCK_ACTION_REVEAL : DOCK_ACTION_OPEN, id,
		     STR(argv[2]), void (^)(id), cb);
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
	const char *rs = exc ? mak4_cstr(MID(exc, "reason")) : NULL;
	fprintf(stderr, "%s\n", rs ? rs : "Panel error");
	ctx->rc = 1;
}

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	struct cli_context ctx = { argc, argv, 0 };

	NSSetUncaughtExceptionHandler(uncaught_handler);
	mak4_try_catch(run_cli, &ctx, catch_cli);
	objc_autoreleasePoolPop(pool);
	return ctx.rc;
}
