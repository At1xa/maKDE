/* Themes Dock tiles (finder / trash) in the live Dock via private ObjC API. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../image.h"
#include "../inject/calls.h"
#include "../inject/unload.h"
#include "../objc.h"
#include "port.h"

static int
out_err(struct mak4_port_buf *out, const char *fmt, ...)
{
	if (out) {
		char *s = NULL;
		va_list ap;

		va_start(ap, fmt);
		if (vasprintf(&s, fmt, ap) > 0 && s)
			mak4_port_buf_append(out, s, strlen(s));
		va_end(ap);
		free(s);
	}
	return 1;
}

static int
cfstring_eq(id obj, const char *lit)
{
	char buf[256];

	return obj && CFGetTypeID((CFTypeRef)obj) == CFStringGetTypeID() &&
	       CFStringGetCString((CFStringRef)obj, buf, sizeof(buf),
	                          kCFStringEncodingUTF8) &&
	       !strcmp(buf, lit);
}

static id
tile_of_type(const char *type, id required_class, struct mak4_port_buf *out)
{
	id tx = MSG(id, CLS("DOCKInstallTransaction"), "new"), rows,
	   result = nil;
	unsigned long i, count;

	if (!tx ||
	    !MSG1(BOOL, tx, "respondsToSelector:", SEL,
	          sel_registerName("dockContents")) ||
	    !MSG1(BOOL, tx, "respondsToSelector:", SEL,
	          sel_registerName("tileForIdentifer:"))) {
		if (tx)
			MSG(void, tx, "release");
		return out_err(out,
		               "ERROR: Unsupported Dock transaction API\n"),
		       nil;
	}
	rows = MSG(id, tx, "dockContents");
	count = MSG(unsigned long, rows, "count");
	for (i = 0; i < count; ++i) {
		id row = MSG1(id, rows, "objectAtIndex:", unsigned long, i);
		id tile;

		if (!cfstring_eq(
			    MSG1(id, row, "objectForKey:", id, STR("type")),
			    type))
			continue;
		tile = MSG1(id, tx, "tileForIdentifer:", int,
		            MSG(int,
		                MSG1(id, row, "objectForKey:", id, STR("id")),
		                "intValue"));
		if (result) {
			MSG(void, tx, "release");
			return out_err(out, "ERROR: Multiple %s tiles\n",
			               type),
			       nil;
		}
		result = tile;
	}
	MSG(void, tx, "release");
	if (!result)
		return out_err(out, "ERROR: %s tile unavailable\n", type), nil;
	if (required_class &&
	    !MSG1(BOOL, result, "isKindOfClass:", id, required_class))
		return out_err(out, "ERROR: %s tile has an unexpected class\n",
		               type),
		       nil;
	return result;
}

static id
tile_layer(id tile)
{
	Ivar iv = tile ? class_getInstanceVariable(object_getClass(tile),
	                                           "_layer") :
	                 NULL;

	return iv ? object_getIvar(tile, iv) : nil;
}

static CGImageRef
current_image(id tile, struct mak4_port_buf *out)
{
	id layer = tile_layer(tile), image;

	if (!layer || !MSG1(BOOL, layer, "respondsToSelector:", SEL,
	                    sel_registerName("imageLayer")))
		return out_err(out, "ERROR: Unsupported Dock tile layer\n"),
		       NULL;
	image = MSG(id, MSG(id, layer, "imageLayer"), "contents");
	if (!image || CFGetTypeID((CFTypeRef)image) != CGImageGetTypeID())
		return out_err(out, "ERROR: Dock tile has no CGImage contents;"
		                    " reveal the Dock and retry\n"),
		       NULL;
	return (CGImageRef)image;
}

static CGImageRef
saved_original(id tile, struct mak4_port_buf *out)
{
	id layer = tile_layer(tile), saved;
	Ivar iv = layer ? class_getInstanceVariable(object_getClass(layer),
	                                            "_savedImageInfo") :
	                  NULL;

	if (!iv)
		return out_err(out, "ERROR: Unsupported Dock: missing "
		                    "saved-image slot\n"),
		       NULL;
	if ((saved = object_getIvar(layer, iv))) {
		iv = class_getInstanceVariable(object_getClass(saved),
		                               "_image");
		saved = iv ? object_getIvar(saved, iv) : nil;
	}
	return (saved && CFGetTypeID((CFTypeRef)saved) == CGImageGetTypeID()) ?
	               (CGImageRef)saved :
	               current_image(tile, out);
}

static CGRect
body_of(CGImageRef image)
{
	size_t w = 0, h = 0;
	unsigned char *px = mak4_image_pixels(image, &w, &h);
	CGRect b = px ? mak4_image_alpha_bounds(px, (int)w, (int)h, 128) :
	                CGRectNull;

	free(px);
	return b;
}

static CGImageRef
fit_image(const char *path, CGImageRef reference, const char *missing_err,
          struct mak4_port_buf *out)
{
	CGImageRef src = mak4_image_load(path), fitted;
	const char *err = NULL;

	if (!src)
		return out_err(out, "ERROR: %s\n", missing_err), NULL;
	fitted = mak4_image_fitted(src, reference, &err);
	CGImageRelease(src);
	if (!fitted)
		out_err(out, "ERROR: %s\n", err ? err : "Cannot fit image");
	return fitted;
}

static void
apply_replacement(id tile, CGImageRef image, int *ours_flag)
{
	*ours_flag = 1;
	MSG3(void, tile,
	     "setReplacementAppImage:usesIconServices:glassCompositingFilter:",
	     id, (id)image, BOOL, NO, id, nil);
	*ours_flag = 0;
	MSG(void, CLS("CATransaction"), "flush");
}

static int
restore_tile_pixels(id tile, int *ours_flag, struct mak4_port_buf *out)
{
	CGImageRef original = saved_original(tile, out), cur;
	int same;

	if (!original)
		return 0;
	CGImageRetain(original);
	*ours_flag = 1;
	MSG(void, tile, "removeReplacementAppImage");
	*ours_flag = 0;
	MSG(void, CLS("CATransaction"), "flush");
	cur = current_image(tile, out);
	same = cur && mak4_image_equal(cur, original);
	CGImageRelease(original);
	return same;
}

static CGImageRef finder_expected, trash_replacements[2];
static id finder_target_tile, trash_target;
static CGRect finder_ref_bounds;
static char *finder_image_path, *trash_image_path, trash_error[256];
static int finder_ours, trash_ours;
static unsigned long finder_reapplied;
static Method trash_change_method;
static IMP trash_orig_change;

enum {
	TILE_HOOK_REMOVE = 0,
	TILE_HOOK_SET2,
	TILE_HOOK_SET3,
	TILE_HOOK_SET4,
	TILE_HOOK_COUNT
};
static struct tile_hook {
	const char *selector, *encoding;
	IMP replacement;
	Method method;
	IMP original;
} tile_hooks[TILE_HOOK_COUNT];

static int trash_full(id tile, BOOL *out_val, struct mak4_port_buf *out);
static int trash_apply(struct mak4_port_buf *out);

static int
is_finder(id tile)
{
	return MSG1(BOOL, tile, "isKindOfClass:", id,
	            CLS("DOCKDesktopTile")) &&
	       cfstring_eq(MSG(id, tile, "bundleIdentifier"),
	                   "com.apple.finder");
}

static void
sync_tile(id self, int force)
{
	if (!finder_ours && finder_expected && is_finder(self)) {
		CGImageRef cur = force ? NULL : current_image(self, NULL);

		if (force || self != finder_target_tile ||
		    !mak4_image_equal(cur, finder_expected)) {
			apply_replacement(self, finder_expected, &finder_ours);
			finder_target_tile = self;
			finder_reapplied++;
		}
	}
	if (!trash_ours && trash_target && self == trash_target) {
		BOOL is_full = NO;
		CGImageRef cur;

		if ((force ||
		     (trash_full(self, &is_full, NULL) == 0 &&
		      (!(cur = current_image(self, NULL)) ||
		       !mak4_image_equal(
			       cur, trash_replacements[is_full ? 1 : 0])))) &&
		    trash_apply(NULL) != 0)
			snprintf(trash_error, sizeof(trash_error),
			         "Trash re-apply failed");
	}
}

#define TILE_SET_HOOK(fn, idx, force_val, params, call) \
        static void fn params                           \
        {                                               \
                dispatch_group_enter(mak4_calls());     \
                call;                                   \
                sync_tile(self, force_val);             \
                dispatch_group_leave(mak4_calls());     \
        }
TILE_SET_HOOK(tile_removed, TILE_HOOK_REMOVE, 1, (id self, SEL cmd),
              ((void (*)(id, SEL))tile_hooks[TILE_HOOK_REMOVE].original)(self,
                                                                         cmd))
TILE_SET_HOOK(tile_image_set2, TILE_HOOK_SET2, 0,
              (id self, SEL cmd, id image, long style),
              ((void (*)(id, SEL, id, long))tile_hooks[TILE_HOOK_SET2]
                       .original)(self, cmd, image, style))
TILE_SET_HOOK(tile_image_set3, TILE_HOOK_SET3, 0,
              (id self, SEL cmd, id image, long style, id filter),
              ((void (*)(id, SEL, id, long, id))tile_hooks[TILE_HOOK_SET3]
                       .original)(self, cmd, image, style, filter))
TILE_SET_HOOK(tile_image_set4, TILE_HOOK_SET4, 0,
              (id self, SEL cmd, id image, long style, id filter, id sdf),
              ((void (*)(id, SEL, id, long, id, id))tile_hooks[TILE_HOOK_SET4]
                       .original)(self, cmd, image, style, filter, sdf))

static struct tile_hook tile_hooks[TILE_HOOK_COUNT] = {
	{ "removeReplacementAppImage", "v16@0:8", (IMP)tile_removed, NULL,
	  NULL },
	{ "setImage:preferredGlassBackgroundStyle:", "v32@0:8@16q24",
	  (IMP)tile_image_set2, NULL, NULL },
	{ "setImage:preferredGlassBackgroundStyle:glassCompositingFilter:",
	  "v40@0:8@16q24@32", (IMP)tile_image_set3, NULL, NULL },
	{ "setImage:preferredGlassBackgroundStyle:glassCompositingFilter:"
	  "sdfElementContents:",
	  "v48@0:8@16q24@32@40", (IMP)tile_image_set4, NULL, NULL },
};

static int
tile_hooks_state(int all)
{
	size_t i;

	for (i = 0; i < TILE_HOOK_COUNT; i++) {
		int on = tile_hooks[i].method &&
		         method_getImplementation(tile_hooks[i].method) ==
		                 tile_hooks[i].replacement;

		if (all ? !on : tile_hooks[i].method != NULL)
			return !all;
	}
	return all;
}

static int
tile_hook_install(id tile, struct mak4_port_buf *out)
{
	Class cls = object_getClass(tile);
	Method methods[TILE_HOOK_COUNT];
	size_t i;

	if (tile_hooks_state(1))
		return 0;
	for (i = 0; i < TILE_HOOK_COUNT; i++) {
		const char *enc;

		methods[i] = class_getInstanceMethod(
			cls, sel_registerName(tile_hooks[i].selector));
		enc = methods[i] ? method_getTypeEncoding(methods[i]) : NULL;
		if (!methods[i] || !enc || strcmp(enc, tile_hooks[i].encoding))
			return out_err(out,
			               "ERROR: Unsupported Dock: missing or "
			               "changed %s method\n",
			               tile_hooks[i].selector);
	}
	for (i = 0; i < TILE_HOOK_COUNT; i++) {
		if (!tile_hooks[i].method) {
			tile_hooks[i].method = methods[i];
			tile_hooks[i].original = method_setImplementation(
				methods[i], tile_hooks[i].replacement);
		}
	}
	return 0;
}

static int
tile_hook_unhook_if_last(int releasing_finder, int releasing_trash,
                         struct mak4_port_buf *out)
{
	size_t i;

	if ((finder_expected && !releasing_finder) ||
	    (trash_target && !releasing_trash))
		return 0;
	for (i = 0; i < TILE_HOOK_COUNT; i++)
		if (tile_hooks[i].method &&
		    method_getImplementation(tile_hooks[i].method) !=
		            tile_hooks[i].replacement)
			return out_err(out,
			               "ERROR: Another plug-in changed Dock "
			               "tile handling; refusing to overwrite "
			               "it\n");
	for (i = 0; i < TILE_HOOK_COUNT; i++) {
		if (tile_hooks[i].method) {
			method_setImplementation(tile_hooks[i].method,
			                         tile_hooks[i].original);
			tile_hooks[i].method = NULL;
			tile_hooks[i].original = NULL;
		}
	}
	return 0;
}

static int
verify_tile_image(id tile, CGImageRef expected, const char *mismatch_err,
                  struct mak4_port_buf *out)
{
	CGImageRef cur = current_image(tile, out);

	return (!cur || !mak4_image_equal(cur, expected)) ?
	               out_err(out, "ERROR: %s\n", mismatch_err) :
	               0;
}

static int
finder_check(id tile, struct mak4_port_buf *out)
{
	if (!finder_expected || finder_target_tile != tile)
		return out_err(out, "ERROR: No active Finder tile theme in "
		                    "this Dock process; set again\n");
	if (verify_tile_image(tile, finder_expected,
	                      "Finder Dock layer no longer matches the "
	                      "replacement",
	                      out))
		return 1;
	return tile_hooks_state(1) ?
	               0 :
	               out_err(out, "ERROR: Finder tile hook is inactive\n");
}

static int
finder_execute(const char *command, const char *path,
               struct mak4_port_buf *out)
{
	id tile = tile_of_type("finder", nil, out);

	if (!tile)
		return 1;
	if (!is_finder(tile))
		return out_err(out, "ERROR: Finder identity mismatch\n");
	if (!strcmp(command, "set")) {
		CGImageRef reference, replacement, cur;
		char missing[1152];
		CGRect rb;

		if (finder_expected && finder_image_path &&
		    !strcmp(finder_image_path, path) &&
		    !finder_check(tile, NULL))
			return mak4_port_buf_printf(
				       out, "PASS: Finder Dock layer already "
					    "matches the replacement.\n"),
			       0;
		if (!(reference = saved_original(tile, out)))
			return 1;
		snprintf(missing, sizeof(missing), "Cannot read image: %s",
		         path);
		if (!(replacement = fit_image(path, reference, missing, out)))
			return 1;
		if (!MSG1(BOOL, tile, "respondsToSelector:", SEL,
		          sel_registerName("setReplacementAppImage:"
		                           "usesIconServices:"
		                           "glassCompositingFilter:")))
			return CGImageRelease(replacement),
			       out_err(out, "ERROR: Unsupported Dock tile "
			                    "image setter\n");
		if (tile_hook_install(tile, out))
			return CGImageRelease(replacement), 1;
		if (finder_expected)
			CGImageRelease(finder_expected);
		finder_expected = replacement;
		free(finder_image_path);
		finder_image_path = strdup(path);
		finder_ref_bounds = body_of(reference);
		apply_replacement(tile, finder_expected, &finder_ours);
		finder_target_tile = tile;
		cur = current_image(tile, out);
		if (!cur || !mak4_image_equal(cur, replacement))
			return out_err(out, "ERROR: Live layer differs from "
			                    "replacement\n");
		rb = body_of(cur);
		mak4_port_buf_printf(
			out,
			"PASS: Finder Dock layer matches replacement pixels "
			"exactly.\nRendered body %gx%g at (%g,%g).\nFitted to "
			"original body %gx%g at (%g,%g).\n",
			rb.size.width, rb.size.height, rb.origin.x,
			rb.origin.y, finder_ref_bounds.size.width,
			finder_ref_bounds.size.height,
			finder_ref_bounds.origin.x,
			finder_ref_bounds.origin.y);
		return 0;
	}
	if (!strcmp(command, "verify"))
		return finder_check(tile, out) ?
		               1 :
		               (mak4_port_buf_printf(
					out,
					"PASS: Finder Dock layer matches "
					"replacement pixels exactly; kept "
					"across %lu Dock resets.\n",
					finder_reapplied),
		                0);
	if (!strcmp(command, "restore")) {
		int ok;

		if (!finder_expected)
			return mak4_port_buf_printf(
				       out, "PASS: Finder Dock layer was not "
					    "themed.\n"),
			       0;
		if (tile_hook_unhook_if_last(1, 0, out))
			return 1;
		ok = restore_tile_pixels(tile, &finder_ours, out);
		CGImageRelease(finder_expected);
		finder_expected = NULL;
		finder_target_tile = nil;
		free(finder_image_path);
		finder_image_path = NULL;
		return ok ? (mak4_port_buf_printf(
				     out,
				     "PASS: Finder Dock layer restored to "
				     "its saved original pixels.\n"),
		             0) :
		            out_err(out,
		                    "ERROR: Restore verification failed\n");
	}
	return out_err(out, "ERROR: Unknown command for finder: %s\n",
	               command);
}

static int
trash_full(id tile, BOOL *out_val, struct mak4_port_buf *out)
{
	Ivar iv =
		class_getInstanceVariable(object_getClass(tile), "_trashFull");
	BOOL value = NO;

	if (!iv || strcmp(ivar_getTypeEncoding(iv), "B"))
		return out_err(out, "ERROR: Unsupported Trash state field\n");
	memcpy(&value, (char *)tile + ivar_getOffset(iv), sizeof(value));
	*out_val = value;
	return 0;
}

static int
trash_apply(struct mak4_port_buf *out)
{
	BOOL is_full = NO;

	if (!trash_target || !trash_replacements[0] || !trash_replacements[1])
		return out_err(out, "ERROR: No active Trash theme\n");
	if (trash_full(trash_target, &is_full, out))
		return 1;
	apply_replacement(trash_target, trash_replacements[is_full ? 1 : 0],
	                  &trash_ours);
	return 0;
}

static void
trash_change(id self, SEL cmd, BOOL value)
{
	dispatch_group_enter(mak4_calls());
	((void (*)(id, SEL, BOOL))trash_orig_change)(self, cmd, value);
	if (self == trash_target && trash_apply(NULL))
		snprintf(trash_error, sizeof(trash_error),
		         "Trash state apply failed");
	dispatch_group_leave(mak4_calls());
}

static int
trash_verify(struct mak4_port_buf *out)
{
	BOOL is_full = NO;

	if (trash_error[0])
		return out_err(out, "ERROR: %s\n", trash_error);
	if (!trash_target ||
	    trash_target != tile_of_type("trash", CLS("DOCKTrashTile"), out))
		return out_err(out, "ERROR: No active Trash theme in this "
		                    "Dock process\n");
	if (trash_full(trash_target, &is_full, out) ||
	    verify_tile_image(trash_target,
	                      trash_replacements[is_full ? 1 : 0],
	                      "Trash pixels do not match the current "
	                      "empty/full theme image",
	                      out))
		return 1;
	if (!trash_change_method ||
	    method_getImplementation(trash_change_method) !=
	            (IMP)trash_change ||
	    !tile_hooks_state(1))
		return out_err(out, "ERROR: Trash state hook is inactive\n");
	return 0;
}

static int
trash_restore(struct mak4_port_buf *out)
{
	int i, rc = 0;

	if (trash_change_method &&
	    method_getImplementation(trash_change_method) != (IMP)trash_change)
		return out_err(out, "ERROR: Another plug-in changed Trash "
		                    "handling; refusing to overwrite it\n");
	if (tile_hook_unhook_if_last(0, 1, out))
		return 1;
	if (trash_change_method) {
		method_setImplementation(trash_change_method,
		                         trash_orig_change);
		trash_change_method = NULL;
		trash_orig_change = NULL;
	}
	if (trash_target) {
		int same = restore_tile_pixels(trash_target, &trash_ours, out);

		MSG(void, trash_target, "release");
		trash_target = nil;
		if (!same) {
			out_err(out, "ERROR: Original Trash pixels were not "
			             "restored\n");
			rc = 1;
		}
	}
	for (i = 0; i < 2; ++i) {
		if (trash_replacements[i])
			CGImageRelease(trash_replacements[i]);
		trash_replacements[i] = NULL;
	}
	trash_error[0] = '\0';
	free(trash_image_path);
	trash_image_path = NULL;
	return rc;
}

static int
trash_execute(const char *cmd, const char *path, struct mak4_port_buf *out)
{
	BOOL is_full = NO;

	if (!strcmp(cmd, "set") && trash_target && trash_image_path &&
	    !strcmp(trash_image_path, path) && !trash_verify(NULL))
		cmd = "verify";
	if (!strcmp(cmd, "set")) {
		id tile = tile_of_type("trash", CLS("DOCKTrashTile"), out);
		Method method;
		char *arg_type;
		CGImageRef prepared[2] = { NULL, NULL };
		int i;

		if (!tile)
			return 1;
		method = class_getInstanceMethod(
			object_getClass(tile),
			sel_registerName("changeState:"));
		arg_type = method ? method_copyArgumentType(method, 2) : NULL;
		if (!method || !arg_type || strcmp(arg_type, "B")) {
			free(arg_type);
			return out_err(out,
			               !method ? "ERROR: Missing Trash state "
			                         "method\n" :
			                         "ERROR: Unsupported Trash "
			                         "state method signature\n");
		}
		free(arg_type);
		for (i = 0; i < 2; ++i) {
			char src[1024], ref_path[256];
			CGImageRef ref;

			snprintf(src, sizeof(src), "%s/%s/256.png", path,
			         i ? "user-trash-full" : "user-trash");
			snprintf(ref_path, sizeof(ref_path),
			         "/System/Library/CoreServices/Dock.app/"
			         "Contents/Resources/%s",
			         i ? "trashfull@2x.png" : "trashempty@2x.png");
			ref = mak4_image_load(ref_path);
			prepared[i] =
				ref ? fit_image(src, ref,
				                "Cannot read Trash image",
				                out) :
				      NULL;
			if (!ref)
				out_err(out,
				        "ERROR: Cannot read Trash image\n");
			else
				CGImageRelease(ref);
			if (!prepared[i]) {
				if (prepared[0])
					CGImageRelease(prepared[0]);
				return 1;
			}
		}
		if ((trash_target && trash_restore(out)) ||
		    tile_hook_install(tile, out))
			return CGImageRelease(prepared[0]),
			       CGImageRelease(prepared[1]), 1;
		trash_target = MSG(id, tile, "retain");
		trash_replacements[0] = prepared[0];
		trash_replacements[1] = prepared[1];
		trash_image_path = strdup(path);
		trash_change_method = method;
		trash_orig_change =
			method_setImplementation(method, (IMP)trash_change);
		if (trash_apply(out) || trash_verify(out))
			return trash_restore(NULL), 1;
	} else if (!strcmp(cmd, "test-states")) {
		BOOL initial = NO, flipped = NO;

		if (trash_verify(out) ||
		    trash_full(trash_target, &initial, out))
			return 1;
		MSG1(void, trash_target, "changeState:", BOOL, !initial);
		if (trash_verify(out) ||
		    trash_full(trash_target, &flipped, out) ||
		    flipped == initial) {
			MSG1(void, trash_target, "changeState:", BOOL,
			     initial);
			return out_err(out,
			               "ERROR: Trash state did not change\n");
		}
		MSG1(void, trash_target, "changeState:", BOOL, initial);
		if (trash_verify(out))
			return 1;
		mak4_port_buf_printf(
			out,
			"PASS: both empty/full images verified via Dock state "
			"changes; original state restored; no files "
			"touched.\n");
	} else if (!strcmp(cmd, "verify")) {
		if (trash_verify(out))
			return 1;
	} else if (!strcmp(cmd, "restore")) {
		if (!trash_target)
			return mak4_port_buf_printf(
				       out,
				       "PASS: Dock Trash was not themed.\n"),
			       0;
		if (trash_restore(out))
			return 1;
		return mak4_port_buf_printf(out, "PASS: stock Trash restored; "
		                                 "state hook removed.\n"),
		       0;
	} else {
		return out_err(out, "ERROR: Unknown command for trash: %s\n",
		               cmd);
	}
	if (trash_full(trash_target, &is_full, out))
		return 1;
	mak4_port_buf_printf(
		out,
		"PASS: Dock Trash is themed (%s); live pixels match; "
		"empty/full state hook active.\n",
		is_full ? "full" : "empty");
	return 0;
}

static int
ready_to_unload(void)
{
	return !tile_hooks_state(0) && !trash_change_method;
}

static void
runtime_release(void)
{
	struct mak4_port_buf ignored = { NULL, 0, 0 };

	if (finder_expected)
		finder_execute("restore", "", &ignored);
	if (trash_target)
		trash_restore(NULL);
	tile_hook_unhook_if_last(1, 1, NULL);
	free(ignored.data);
	if (ready_to_unload())
		mak4_port_unload(mak4_calls(), ready_to_unload);
}

static int
runtime_handle(int argc, const char *const *argv, struct mak4_port_buf *out)
{
	if (argc != 3)
		return out_err(out, "ERROR: usage: KIND COMMAND PATH\n");
	if (!strcmp(argv[0], "finder"))
		return finder_execute(argv[1], argv[2], out);
	if (!strcmp(argv[0], "trash"))
		return trash_execute(argv[1], argv[2], out);
	return out_err(out, "ERROR: Unknown tile kind: %s\n", argv[0]);
}
