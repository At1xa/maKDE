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
	errno = 0;
	v = strtol(s, &end, 10);
	if (errno || end == s || *end || v < lo || v > hi)
		return 0;
	*out = v;
	return 1;
}

static int
parse_double_range(const char *s, double lo, double hi, double *out)
{
	char *end;
	double v;

	if (!s || !*s || isspace((unsigned char)*s))
		return 0;
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
		return 0;
	errno = 0;
	v = strtod(s, &end);
	if (errno || end == s || *end || !isfinite(v) || v < lo || v > hi)
		return 0;
	*out = v;
	return 1;
}

static int
parse_duration(const char *s, double *out)
{
	char *end = NULL;
	double d;

	if (!s || !*s)
		return 0;
	d = strtod(s, &end);
	if (*end || !isfinite(d) || d <= 0)
		return 0;
	*out = d;
	return 1;
}

static int
get_setting(const char *root, const char *key)
{
	const char *err;
	id parsed, v;

	if (strcmp(key, "size") && strcmp(key, "opacity") &&
	    strcmp(key, "blur") && strcmp(key, "noise") &&
	    strcmp(key, "contrast") && strcmp(key, "floating") &&
	    strcmp(key, "location"))
		return 2;
	parsed = mak4_surface_configuration(STR(root), 0);
	if (!mak4_kind(parsed, "NSDictionary"))
		return 1;
	if ((err = mak4_surface_validate(parsed))) {
		fputs(err, stderr);
		return 1;
	}
	if (!strcmp(key, "size")) {
		printf("%d\n", mak4_surface_config(parsed).thickness);
	} else if (!strcmp(key, "opacity")) {
		v = mak4_get(parsed, "opacityMode");
		puts(mak4_kind(v, "NSString") ?
		             MSG(const char *, v, "UTF8String") :
		             "adaptive");
	} else if (!strcmp(key, "blur")) {
		v = mak4_get(parsed, "blurStrength");
		printf("%d\n", v ? (int)lround(mak4_double(v)) : 15);
	} else if (!strcmp(key, "noise")) {
		v = mak4_get(parsed, "noiseStrength");
		printf("%d\n", v ? (int)lround(mak4_double(v)) : 5);
	} else if (!strcmp(key, "floating")) {
		v = mak4_get(parsed, "floating");
		printf("%d\n", v ? mak4_flag(v) : 1);
	} else if (!strcmp(key, "location")) {
		v = mak4_get(parsed, "location");
		puts(mak4_kind(v, "NSString") ?
		             MSG(const char *, v, "UTF8String") :
		             "top");
	} else {
		v = mak4_get(parsed, "backgroundContrast");
		printf("%d\n", v ? mak4_flag(v) : 1);
	}
	return ferror(stdout) ? 1 : 0;
}

static int
set_setting(const char *root, const char *dest, const char *key, int nval,
            char **vals)
{
	const char *err;
	long iv = 0;
	double c = 0, inten = 0, sat = 0;
	int mode = -1;
	id parsed, data;

	if (!strcmp(key, "size")) {
		if (nval != 1 || !parse_int_range(vals[0], 20, 256, &iv))
			return 2;
	} else if (!strcmp(key, "opacity")) {
		if (nval != 1 || (strcmp(vals[0], "adaptive") &&
		                  strcmp(vals[0], "translucent") &&
		                  strcmp(vals[0], "opaque")))
			return 2;
	} else if (!strcmp(key, "blur")) {
		if (nval != 1)
			return 2;
		if (!strcmp(vals[0], "off"))
			iv = 0;
		else if (!parse_int_range(vals[0], 0, 15, &iv))
			return 2;
	} else if (!strcmp(key, "noise")) {
		if (nval != 1 || !parse_int_range(vals[0], 0, 14, &iv))
			return 2;
	} else if (!strcmp(key, "contrast")) {
		if (nval == 1) {
			if (!strcmp(vals[0], "0") || !strcmp(vals[0], "off"))
				mode = 0;
			else if (!strcmp(vals[0], "1") ||
			         !strcmp(vals[0], "on"))
				mode = 1;
			else if (!strcmp(vals[0], "reset"))
				mode = 2;
			else
				return 2;
		} else if (nval == 3) {
			if (!parse_double_range(vals[0], 0.0, 10.0, &c) ||
			    !parse_double_range(vals[1], 0.0, 10.0, &inten) ||
			    !parse_double_range(vals[2], 0.0, 10.0, &sat))
				return 2;
			mode = 3;
		} else {
			return 2;
		}
	} else if (!strcmp(key, "floating")) {
		if (nval != 1)
			return 2;
		if (!strcmp(vals[0], "1") || !strcmp(vals[0], "true"))
			iv = 1;
		else if (!strcmp(vals[0], "0") || !strcmp(vals[0], "false"))
			iv = 0;
		else
			return 2;
	} else if (!strcmp(key, "location")) {
		if (nval != 1 ||
		    (strcmp(vals[0], "top") && strcmp(vals[0], "bottom")))
			return 2;
	} else {
		return 2;
	}
	parsed = mak4_surface_configuration(STR(root), JSON_READ_MUTABLE);
	if (!mak4_kind(parsed, "NSMutableDictionary"))
		return 1;
	if (!strcmp(key, "size")) {
		mak4_put(parsed, "thickness", mak4_integer(iv));
	} else if (!strcmp(key, "opacity")) {
		mak4_put(parsed, "opacityMode", STR(vals[0]));
	} else if (!strcmp(key, "blur")) {
		mak4_put(parsed, "blurStrength", mak4_integer(iv));
	} else if (!strcmp(key, "noise")) {
		mak4_put(parsed, "noiseStrength", mak4_integer(iv));
	} else if (!strcmp(key, "floating")) {
		mak4_put(parsed, "floating", mak4_boolean((int)iv));
	} else if (!strcmp(key, "location")) {
		mak4_put(parsed, "location", STR(vals[0]));
	} else if (mode == 0) {
		mak4_put(parsed, "backgroundContrast", mak4_boolean(0));
	} else if (mode == 1) {
		mak4_put(parsed, "backgroundContrast", mak4_boolean(1));
	} else if (mode == 2) {
		mak4_put(parsed, "backgroundContrast", mak4_boolean(1));
		MSG1(void, parsed, "removeObjectForKey:", id, STR("contrast"));
		MSG1(void, parsed, "removeObjectForKey:", id,
		     STR("intensity"));
		MSG1(void, parsed, "removeObjectForKey:", id,
		     STR("contrastSaturation"));
	} else {
		mak4_put(parsed, "backgroundContrast", mak4_boolean(1));
		mak4_put(parsed, "contrast", mak4_number(c));
		mak4_put(parsed, "intensity", mak4_number(inten));
		mak4_put(parsed, "contrastSaturation", mak4_number(sat));
	}
	if ((err = mak4_surface_validate(parsed))) {
		fputs(err, stderr);
		return 1;
	}
	data = MSG3(id, CLS("NSJSONSerialization"),
	            "dataWithJSONObject:options:error:", id, parsed,
	            unsigned long, JSON_WRITE_PRETTY, id *, NULL);
	return data && MSG2(BOOL, data, "writeToFile:atomically:", id,
	                    STR(dest), BOOL, YES) ?
	               0 :
	               1;
}

static void
render_task_applet(id root, id output, int height)
{
	id app, model, view, window, layer;
	int width, scale = 2;
	CGSize intrinsic;
	CGContextRef ctx;
	CGImageRef img;
	char err[256] = "";

	render_need(height >= 20 && height <= 256,
	            "Task render height must be 20..256 points");
	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(BOOL, app, "setActivationPolicy:", long, POLICY_PROHIBITED);
	model = MSG(id, MSG(id, (id)mak4_dock_items_class(), "new"),
	            "autorelease");
	MSG(void, model, "refresh");
	view = MSG2(id, MSG(id, (id)mak4_panel_preview_class(), "alloc"),
	            "initWithRoot:model:", id, root, id, model);
	view = MSG(id, view, "autorelease");
	MSG1(void, view, "setRenderingScale:", CGFloat, 2.0);
	MSG1(void, view, "setFrame:", CGRect, CGRectMake(0, 0, 800, height));
	intrinsic = MSG(CGSize, view, "intrinsicContentSize");
	width = (int)ceil(intrinsic.width);
	render_need(width > 0 && width <= 8192, "Task snapshot is too wide");
	window = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	              "initWithContentRect:styleMask:backing:defer:", CGRect,
	              CGRectMake(0, 0, width, height), unsigned long,
	              STYLE_BORDERLESS, unsigned long, BACKING_BUFFERED, BOOL,
	              YES);
	window = MSG(id, window, "autorelease");
	MSG1(void, window, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, window, "setContentView:", id, view);
	MSG1(void, view, "setWantsLayer:", BOOL, YES);
	MSG(void, view, "layoutSubtreeIfNeeded");
	render_need(MSG(BOOL, view, "contentFits"),
	            "Task and clock allocation overflow");
	MSG(void, view, "displayIfNeeded");
	MSG(void, CLS("CATransaction"), "flush");
	ctx = mak4_frame_context((size_t)(width * scale),
	                         (size_t)(height * scale));
	render_need(ctx != NULL, "Cannot allocate panel image");
	CGContextScaleCTM(ctx, scale, scale);
	layer = MSG(id, view, "layer");
	MSG1(void, layer, "renderInContext:", CGContextRef, ctx);
	img = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	render_need(img != NULL, "Cannot create task snapshot image");
	if (!mak4_frame_save_png(
		    img, MSG(const char *, output, "fileSystemRepresentation"),
		    err, sizeof(err))) {
		CGImageRelease(img);
		render_need(0, err[0] ? err : "PNG export failed");
	}
	CGImageRelease(img);
	MSG(void, window, "close");
	mak4_panel_cache_clear();
}

static void
uncaught_handler(id exception)
{
	id name = exception ? MSG(id, exception, "name") : nil;
	id reason = exception ? MSG(id, exception, "reason") : nil;
	const char *ns = name ? MSG(const char *, name, "UTF8String") : NULL;
	const char *rs =
		reason ? MSG(const char *, reason, "UTF8String") : NULL;

	fprintf(stderr, "Panel uncaught exception (%s): %s\n",
	        ns ? ns : "NSException", rs ? rs : "unknown");
}

static void
run_cli(void *arg)
{
	struct cli_context *ctx = arg;
	int argc = ctx->argc;
	char **argv = ctx->argv;
	int action;
	id model;
	void (^output)(id, unsigned long);

	if (argc == 2 && !strcmp(argv[1], "status")) {
		ctx->rc = panelHostStatus(1, nil);
		return;
	}
	if (argc == 3 && !strcmp(argv[1], "snapshot")) {
		ctx->rc = panelHostStatus(2, STR(argv[2]));
		return;
	}
	if (argc == 3) {
		int r = mak4_panel_server_settings(argv[1], argv[2]);

		if (r >= 0) {
			ctx->rc = r;
			return;
		}
	}
	if (argc == 3 && !strcmp(argv[1], "size")) {
		ctx->rc = get_setting(argv[2], "size");
		return;
	}
	if (argc == 4 && !strcmp(argv[1], "get")) {
		ctx->rc = get_setting(argv[2], argv[3]);
		return;
	}
	if (argc == 5 && !strcmp(argv[1], "configure")) {
		ctx->rc = set_setting(argv[2], argv[3], "size", 1, argv + 4);
		return;
	}
	if (argc >= 6 && !strcmp(argv[1], "set")) {
		ctx->rc = set_setting(argv[2], argv[3], argv[4], argc - 5,
		                      argv + 5);
		return;
	}
	if (argc >= 2 && (!strcmp(argv[1], "preview") ||
	                  !strcmp(argv[1], "component-preview"))) {
		long height = 24;
		double duration = 0;

		if (argc < 3 || argc > 5) {
			fputs("usage: panel-items preview ROOT [HEIGHT] "
			      "[SECONDS]\n",
			      stderr);
			ctx->rc = 2;
			return;
		}
		if (argc >= 4 && !parse_int_range(argv[3], 20, 256, &height)) {
			fputs("Invalid height\n", stderr);
			ctx->rc = 2;
			return;
		}
		if (argc == 5 && !parse_duration(argv[4], &duration)) {
			fputs("Invalid duration\n", stderr);
			ctx->rc = 2;
			return;
		}
		ctx->rc = !strcmp(argv[1], "component-preview") ?
		                  runPanelPreview(STR(argv[2]), (int)height,
		                                  duration) :
		                  runIntegratedPanel(STR(argv[2]), duration,
		                                     (int)height);
		return;
	}
	if ((argc == 3 || argc == 4) &&
	    (!strcmp(argv[1], "panel") || !strcmp(argv[1], "menubar"))) {
		double duration = 0;

		if (argc == 4 && !parse_duration(argv[3], &duration)) {
			fputs("Invalid duration\n", stderr);
			ctx->rc = 2;
			return;
		}
		ctx->rc =
			!strcmp(argv[1], "menubar") ?
				runMenuBarPanel(STR(argv[2]), duration, 0) :
				runIntegratedPanel(STR(argv[2]), duration, 0);
		return;
	}
	if (argc >= 2 && !strcmp(argv[1], "render")) {
		long height = 24;

		if (argc < 4 || argc > 5) {
			fputs("usage: panel-items render ROOT OUTPUT "
			      "[HEIGHT]\n",
			      stderr);
			ctx->rc = 2;
			return;
		}
		if (argc == 5 && !parse_int_range(argv[4], 20, 256, &height)) {
			fputs("Invalid height\n", stderr);
			ctx->rc = 2;
			return;
		}
		render_task_applet(STR(argv[2]), STR(argv[3]), (int)height);
		ctx->rc = 0;
		return;
	}
	action = argc >= 2 &&
	         (!strcmp(argv[1], "open") || !strcmp(argv[1], "reveal"));
	if (argc < 2 || argc > 3 ||
	    (strcmp(argv[1], "list") && strcmp(argv[1], "watch") && !action) ||
	    (action ? argc != 3 : argc != 2)) {
		fputs("usage: panel-items list | watch | open ITEM_ID | "
		      "reveal ITEM_ID | render ROOT OUTPUT [HEIGHT] | "
		      "preview ROOT [HEIGHT] [SECONDS] | "
		      "panel ROOT [SECONDS] | menubar ROOT [SECONDS] | "
		      "get ROOT KEY | set ROOT DEST KEY VALUE [I S]\n",
		      stderr);
		ctx->rc = 2;
		return;
	}
	model = MSG(id, MSG(id, (id)mak4_dock_items_class(), "new"),
	            "autorelease");
	output = ^(id items, unsigned long rev) {
	  id dict = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	  id data;

	  mak4_put(dict, "revision",
		   MSG1(id, CLS("NSNumber"),
		        "numberWithUnsignedLong:", unsigned long, rev));
	  mak4_put(dict, "items", items);
	  data = MSG3(id, CLS("NSJSONSerialization"),
		      "dataWithJSONObject:options:error:", id, dict,
		      unsigned long, JSON_WRITE_SORTED, id *, NULL);
	  if (data) {
		  fwrite(MSG(const void *, data, "bytes"), 1,
			 MSG(unsigned long, data, "length"), stdout);
		  fputc('\n', stdout);
		  fflush(stdout);
	  }
	};
	if (!strcmp(argv[1], "watch")) {
		MSG1(void, model, "setChanged:", void (^)(id, unsigned long),
		     output);
		MSG(void, model, "start");
		MSG(void, MSG(id, CLS("NSRunLoop"), "mainRunLoop"), "run");
	} else {
		MSG(void, model, "refresh");
		if (!strcmp(argv[1], "list")) {
			output(MSG(id, model, "items"),
			       MSG(unsigned long, model, "revision"));
		} else {
			__block int done = 0;
			__block int res = 0;
			id loop = MSG(id, CLS("NSRunLoop"), "mainRunLoop");

			MSG3(void, model,
			     "performAction:item:completion:", unsigned long,
			     !strcmp(argv[1], "reveal") ? DOCK_ACTION_REVEAL :
			                                  DOCK_ACTION_OPEN,
			     id, STR(argv[2]), void (^)(id), ^(id err) {
			       if (err) {
				       id d = MSG(id, err,
					          "localizedDescription");
				       fprintf(stderr, "%s\n",
					       d ? MSG(const char *, d,
					               "UTF8String") :
					           "error");
				       res = 1;
			       }
			       done = 1;
			     });
			while (!done)
				MSG1(void, loop, "runUntilDate:", id,
				     MSG1(id, CLS("NSDate"),
				          "dateWithTimeIntervalSinceNow:",
				          double, 0.1));
			ctx->rc = res;
			return;
		}
	}
	MSG(void, model, "stop");
	ctx->rc = 0;
}

static void
catch_cli(id exc, void *arg)
{
	struct cli_context *ctx = arg;
	id reason = exc ? MSG(id, exc, "reason") : nil;
	const char *rs =
		reason ? MSG(const char *, reason, "UTF8String") : NULL;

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
