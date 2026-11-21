/* Themes a Dock tile's image in the live Dock process, through the private Dock
 * ObjC API. No on-disk Apple resources or icon caches are modified.
 *
 * Two tiles share this code:
 *   kind "finder"  one still image replaces Finder's tile (dockicon).
 *   kind "trash"   two images (empty/full) with a changeState: hook (docktrash). */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../inject/calls.h"
#include "../objc.h"
#include "../image.h"
#include "port.h"

static int
cfstring_eq(id obj, const char *lit)
{
	char buf[256];
	if (!obj || CFGetTypeID((CFTypeRef)obj) != CFStringGetTypeID())
		return 0;
	return CFStringGetCString((CFStringRef)obj, buf, sizeof(buf),
	    kCFStringEncodingUTF8) && strcmp(buf, lit) == 0;
}

static id
tile_of_type(const char *type, id required_class, struct mak4_port_buf *out)
{
	id tx = MSG(id, CLS("DOCKInstallTransaction"), "new");
	id rows, result = nil;
	unsigned long i, count;

	if (!tx || !MSG1(bool, tx, "respondsToSelector:", SEL, sel_registerName("dockContents")) ||
	    !MSG1(bool, tx, "respondsToSelector:", SEL, sel_registerName("tileForIdentifer:"))) {
		if (tx)
			MSG(void, tx, "release");
		mak4_port_buf_printf(out, "ERROR: Unsupported Dock transaction API\n");
		return nil;
	}
	rows = MSG(id, tx, "dockContents");
	count = MSG(unsigned long, rows, "count");
	for (i = 0; i < count; ++i) {
		id row = MSG1(id, rows, "objectAtIndex:", unsigned long, i);
		id rtype = MSG1(id, row, "objectForKey:", id, STR("type"));
		id number, tile;
		if (!cfstring_eq(rtype, type))
			continue;
		number = MSG1(id, row, "objectForKey:", id, STR("id"));
		tile = MSG1(id, tx, "tileForIdentifer:", int, MSG(int, number, "intValue"));
		if (result) {
			MSG(void, tx, "release");
			mak4_port_buf_printf(out, "ERROR: Multiple %s tiles\n", type);
			return nil;
		}
		result = tile;
	}
	MSG(void, tx, "release");
	if (!result) {
		mak4_port_buf_printf(out, "ERROR: %s tile unavailable\n", type);
		return nil;
	}
	if (required_class && !MSG1(bool, result, "isKindOfClass:", id, required_class)) {
		mak4_port_buf_printf(out, "ERROR: %s tile has an unexpected class\n", type);
		return nil;
	}
	return result;
}

static CGImageRef
current_image(id tile, struct mak4_port_buf *out)
{
	Ivar iv = class_getInstanceVariable(object_getClass(tile), "_layer");
	id layer = iv ? object_getIvar(tile, iv) : nil;
	id image;
	if (!layer || !MSG1(bool, layer, "respondsToSelector:", SEL, sel_registerName("imageLayer"))) {
		if (out)
			mak4_port_buf_printf(out, "ERROR: Unsupported Dock tile layer\n");
		return NULL;
	}
	image = MSG(id, MSG(id, layer, "imageLayer"), "contents");
	if (!image || CFGetTypeID((CFTypeRef)image) != CGImageGetTypeID()) {
		if (out)
			mak4_port_buf_printf(out,
			    "ERROR: Dock tile has no CGImage contents; reveal the Dock and retry\n");
		return NULL;
	}
	return (CGImageRef)image;
}

static CGImageRef
saved_original(id tile, struct mak4_port_buf *out)
{
	Ivar iv = class_getInstanceVariable(object_getClass(tile), "_layer");
	id layer = iv ? object_getIvar(tile, iv) : nil;
	id saved;

	iv = class_getInstanceVariable(object_getClass(layer), "_savedImageInfo");
	if (!iv) {
		if (out)
			mak4_port_buf_printf(out, "ERROR: Unsupported Dock: missing saved-image slot\n");
		return NULL;
	}
	saved = object_getIvar(layer, iv);
	if (saved) {
		iv = class_getInstanceVariable(object_getClass(saved), "_image");
		saved = iv ? object_getIvar(saved, iv) : nil;
	}
	if (saved && CFGetTypeID((CFTypeRef)saved) == CGImageGetTypeID())
		return (CGImageRef)saved;
	return current_image(tile, out);
}

static CGRect
body_of(CGImageRef image)
{
	size_t w = 0, h = 0;
	unsigned char *px = mak4_image_pixels(image, &w, &h);
	CGRect b = px ? mak4_image_alpha_bounds(px, (int)w, (int)h, 128) : CGRectNull;
	free(px);
	return b;
}

/* --- Shared Tile hooks (Finder + Trash) ---------------------------------- */

static CGImageRef finder_expected;
static id finder_target_tile;
static CGRect finder_ref_bounds;
static char *finder_image_path;
static bool finder_ours;
static unsigned long finder_reapplied;

static id trash_target;
static CGImageRef trash_replacements[2];
static char *trash_image_path;
static Method trash_change_method;
static IMP trash_orig_change;
static bool trash_ours;
static char trash_error[256];

enum {
	TILE_HOOK_REMOVE = 0,
	TILE_HOOK_SET2,
	TILE_HOOK_SET3,
	TILE_HOOK_SET4,
	TILE_HOOK_COUNT
};

struct tile_hook {
	const char *selector;
	const char *encoding;
	IMP replacement;
	Method method;
	IMP original;
};

static void tile_removed(id self, SEL cmd);
static void tile_image_set2(id self, SEL cmd, id image, long style);
static void tile_image_set3(id self, SEL cmd, id image, long style, id filter);
static void tile_image_set4(id self, SEL cmd, id image, long style, id filter,
    id sdf);

static struct tile_hook tile_hooks[TILE_HOOK_COUNT] = {
	{ "removeReplacementAppImage", "v16@0:8", (IMP)tile_removed, NULL, NULL },
	{ "setImage:preferredGlassBackgroundStyle:", "v32@0:8@16q24",
	  (IMP)tile_image_set2, NULL, NULL },
	{ "setImage:preferredGlassBackgroundStyle:glassCompositingFilter:",
	  "v40@0:8@16q24@32", (IMP)tile_image_set3, NULL, NULL },
	{ "setImage:preferredGlassBackgroundStyle:glassCompositingFilter:"
	  "sdfElementContents:", "v48@0:8@16q24@32@40",
	  (IMP)tile_image_set4, NULL, NULL },
};

static int trash_full(id tile, bool *out_val, struct mak4_port_buf *out);
static int trash_apply(struct mak4_port_buf *out);

static int
is_finder(id tile)
{
	return MSG1(bool, tile, "isKindOfClass:", id, CLS("DOCKDesktopTile")) &&
	       cfstring_eq(MSG(id, tile, "bundleIdentifier"), "com.apple.finder");
}

static void
finder_apply(id tile)
{
	finder_ours = true;
	MSG3(void, tile,
	    "setReplacementAppImage:usesIconServices:glassCompositingFilter:",
	    id, (id)finder_expected, bool, false, id, nil);
	finder_ours = false;
	MSG(void, CLS("CATransaction"), "flush");
	finder_target_tile = tile;
}

static void
tile_after_image_set(id self)
{
	if (!finder_ours && finder_expected && is_finder(self)) {
		CGImageRef cur = current_image(self, NULL);
		if (self != finder_target_tile ||
		    !mak4_image_equal(cur, finder_expected)) {
			finder_apply(self);
			finder_reapplied++;
		}
	}
	if (!trash_ours && trash_target && self == trash_target) {
		bool is_full = false;
		if (trash_full(self, &is_full, NULL) == 0) {
			CGImageRef cur = current_image(self, NULL);
			if (!cur || !mak4_image_equal(cur,
			    trash_replacements[is_full ? 1 : 0])) {
				if (trash_apply(NULL) != 0)
					snprintf(trash_error,
					    sizeof(trash_error),
					    "Trash re-apply failed");
			}
		}
	}
}

static void
tile_removed(id self, SEL cmd)
{
	dispatch_group_enter(mak4_calls());
	((void (*)(id, SEL))tile_hooks[TILE_HOOK_REMOVE].original)(self, cmd);
	if (!finder_ours && finder_expected && is_finder(self)) {
		finder_apply(self);
		finder_reapplied++;
	}
	if (!trash_ours && trash_target && self == trash_target) {
		if (trash_apply(NULL) != 0)
			snprintf(trash_error, sizeof(trash_error),
			    "Trash re-apply failed");
	}
	dispatch_group_leave(mak4_calls());
}

static void
tile_image_set2(id self, SEL cmd, id image, long style)
{
	dispatch_group_enter(mak4_calls());
	((void (*)(id, SEL, id, long))tile_hooks[TILE_HOOK_SET2].original)(
	    self, cmd, image, style);
	tile_after_image_set(self);
	dispatch_group_leave(mak4_calls());
}

static void
tile_image_set3(id self, SEL cmd, id image, long style, id filter)
{
	dispatch_group_enter(mak4_calls());
	((void (*)(id, SEL, id, long, id))tile_hooks[TILE_HOOK_SET3].original)(
	    self, cmd, image, style, filter);
	tile_after_image_set(self);
	dispatch_group_leave(mak4_calls());
}

static void
tile_image_set4(id self, SEL cmd, id image, long style, id filter, id sdf)
{
	dispatch_group_enter(mak4_calls());
	((void (*)(id, SEL, id, long, id, id))
	    tile_hooks[TILE_HOOK_SET4].original)(self, cmd, image, style,
	    filter, sdf);
	tile_after_image_set(self);
	dispatch_group_leave(mak4_calls());
}

static int
tile_hooks_active(void)
{
	size_t i;

	for (i = 0; i < TILE_HOOK_COUNT; i++) {
		if (!tile_hooks[i].method ||
		    method_getImplementation(tile_hooks[i].method) !=
		    tile_hooks[i].replacement)
			return 0;
	}
	return 1;
}

static int
tile_hooks_any(void)
{
	size_t i;

	for (i = 0; i < TILE_HOOK_COUNT; i++) {
		if (tile_hooks[i].method)
			return 1;
	}
	return 0;
}

static int
tile_hook_install(id tile, struct mak4_port_buf *out)
{
	Class cls;
	Method methods[TILE_HOOK_COUNT];
	size_t i;

	if (tile_hooks_active())
		return 0;
	cls = object_getClass(tile);
	for (i = 0; i < TILE_HOOK_COUNT; i++) {
		const char *enc;

		methods[i] = class_getInstanceMethod(cls,
		    sel_registerName(tile_hooks[i].selector));
		enc = methods[i] ? method_getTypeEncoding(methods[i]) : NULL;
		if (!methods[i] || !enc ||
		    strcmp(enc, tile_hooks[i].encoding) != 0) {
			if (out)
				mak4_port_buf_printf(out,
				    "ERROR: Unsupported Dock: missing or "
				    "changed %s method\n",
				    tile_hooks[i].selector);
			return 1;
		}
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
	int finder_remains = finder_expected && !releasing_finder;
	int trash_remains = trash_target && !releasing_trash;
	size_t i;

	if (finder_remains || trash_remains)
		return 0;
	for (i = 0; i < TILE_HOOK_COUNT; i++) {
		if (tile_hooks[i].method &&
		    method_getImplementation(tile_hooks[i].method) !=
		    tile_hooks[i].replacement) {
			if (out)
				mak4_port_buf_printf(out,
				    "ERROR: Another plug-in changed Dock tile "
				    "handling; refusing to overwrite it\n");
			return 1;
		}
	}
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
finder_check(id tile, struct mak4_port_buf *out)
{
	CGImageRef cur;
	if (!finder_expected || finder_target_tile != tile) {
		if (out)
			mak4_port_buf_printf(out,
			    "ERROR: No active Finder tile theme in this Dock process; set again\n");
		return 1;
	}
	cur = current_image(tile, out);
	if (!cur || !mak4_image_equal(cur, finder_expected)) {
		if (out)
			mak4_port_buf_printf(out,
			    "ERROR: Finder Dock layer no longer matches the replacement\n");
		return 1;
	}
	if (!tile_hooks_active()) {
		if (out)
			mak4_port_buf_printf(out, "ERROR: Finder tile hook is inactive\n");
		return 1;
	}
	return 0;
}

static int
finder_execute(const char *command, const char *path, struct mak4_port_buf *out)
{
	id tile = tile_of_type("finder", nil, out);
	if (!tile)
		return 1;
	if (!is_finder(tile)) {
		mak4_port_buf_printf(out, "ERROR: Finder identity mismatch\n");
		return 1;
	}
	if (strcmp(command, "set") == 0) {
		CGImageRef input, reference, replacement, cur;
		const char *err = NULL;
		CGRect rb;

		if (finder_expected && finder_image_path && strcmp(finder_image_path, path) == 0 &&
		    finder_check(tile, NULL) == 0) {
			mak4_port_buf_printf(out,
			    "PASS: Finder Dock layer already matches the replacement.\n");
			return 0;
		}
		input = mak4_image_load(path);
		if (!input) {
			mak4_port_buf_printf(out, "ERROR: Cannot read image: %s\n", path);
			return 1;
		}
		reference = saved_original(tile, out);
		if (!reference) {
			CGImageRelease(input);
			return 1;
		}
		replacement = mak4_image_fitted(input, reference, &err);
		CGImageRelease(input);
		if (!replacement) {
			mak4_port_buf_printf(out, "ERROR: %s\n", err ? err : "Cannot fit image");
			return 1;
		}
		if (!MSG1(bool, tile, "respondsToSelector:", SEL,
		    sel_registerName("setReplacementAppImage:usesIconServices:glassCompositingFilter:"))) {
			CGImageRelease(replacement);
			mak4_port_buf_printf(out, "ERROR: Unsupported Dock tile image setter\n");
			return 1;
		}
		if (tile_hook_install(tile, out) != 0) {
			CGImageRelease(replacement);
			return 1;
		}
		if (finder_expected)
			CGImageRelease(finder_expected);
		finder_expected = replacement;
		free(finder_image_path);
		finder_image_path = strdup(path);
		finder_ref_bounds = body_of(reference);
		finder_apply(tile);
		cur = current_image(tile, out);
		if (!cur || !mak4_image_equal(cur, replacement)) {
			mak4_port_buf_printf(out, "ERROR: Live layer differs from replacement\n");
			return 1;
		}
		rb = body_of(cur);
		mak4_port_buf_printf(out,
		    "PASS: Finder Dock layer matches replacement pixels exactly.\n"
		    "Rendered body %gx%g at (%g,%g).\n"
		    "Fitted to original body %gx%g at (%g,%g).\n",
		    rb.size.width, rb.size.height, rb.origin.x, rb.origin.y,
		    finder_ref_bounds.size.width, finder_ref_bounds.size.height,
		    finder_ref_bounds.origin.x, finder_ref_bounds.origin.y);
		return 0;
	}
	if (strcmp(command, "verify") == 0) {
		if (finder_check(tile, out) != 0)
			return 1;
		mak4_port_buf_printf(out,
		    "PASS: Finder Dock layer matches replacement pixels exactly; kept across %lu Dock resets.\n",
		    finder_reapplied);
		return 0;
	}
	if (strcmp(command, "restore") == 0) {
		CGImageRef original, cur;
		int ok;
		if (!finder_expected) {
			mak4_port_buf_printf(out, "PASS: Finder Dock layer was not themed.\n");
			return 0;
		}
		if (tile_hook_unhook_if_last(1, 0, out) != 0)
			return 1;
		original = saved_original(tile, out);
		if (!original)
			return 1;
		CGImageRetain(original);
		finder_ours = true;
		MSG(void, tile, "removeReplacementAppImage");
		finder_ours = false;
		MSG(void, CLS("CATransaction"), "flush");
		cur = current_image(tile, out);
		ok = cur && mak4_image_equal(cur, original);
		CGImageRelease(original);
		CGImageRelease(finder_expected);
		finder_expected = NULL;
		finder_target_tile = nil;
		free(finder_image_path);
		finder_image_path = NULL;
		if (!ok) {
			mak4_port_buf_printf(out, "ERROR: Restore verification failed\n");
			return 1;
		}
		mak4_port_buf_printf(out,
		    "PASS: Finder Dock layer restored to its saved original pixels.\n");
		return 0;
	}
	mak4_port_buf_printf(out, "ERROR: Unknown command for finder: %s\n", command);
	return 1;
}

/* --- Trash tile ---------------------------------------------------------- */

static int
trash_full(id tile, bool *out_val, struct mak4_port_buf *out)
{
	Ivar iv = class_getInstanceVariable(object_getClass(tile), "_trashFull");
	bool value = false;
	if (!iv || strcmp(ivar_getTypeEncoding(iv), "B") != 0) {
		if (out)
			mak4_port_buf_printf(out, "ERROR: Unsupported Trash state field\n");
		return 1;
	}
	memcpy(&value, (char *)tile + ivar_getOffset(iv), sizeof(value));
	*out_val = value;
	return 0;
}

static int
trash_apply(struct mak4_port_buf *out)
{
	bool is_full = false;
	if (!trash_target || !trash_replacements[0] || !trash_replacements[1]) {
		if (out)
			mak4_port_buf_printf(out, "ERROR: No active Trash theme\n");
		return 1;
	}
	if (trash_full(trash_target, &is_full, out) != 0)
		return 1;
	trash_ours = true;
	MSG3(void, trash_target,
	    "setReplacementAppImage:usesIconServices:glassCompositingFilter:",
	    id, (id)trash_replacements[is_full ? 1 : 0], bool, false, id, nil);
	trash_ours = false;
	MSG(void, CLS("CATransaction"), "flush");
	return 0;
}

static void
trash_change(id self, SEL cmd, bool value)
{
	dispatch_group_enter(mak4_calls());
	((void (*)(id, SEL, bool))trash_orig_change)(self, cmd, value);
	if (self == trash_target) {
		if (trash_apply(NULL) != 0)
			snprintf(trash_error, sizeof(trash_error), "Trash state apply failed");
	}
	dispatch_group_leave(mak4_calls());
}

static int
trash_verify(struct mak4_port_buf *out)
{
	id live;
	bool is_full = false;
	CGImageRef cur;

	if (trash_error[0]) {
		if (out)
			mak4_port_buf_printf(out, "ERROR: %s\n", trash_error);
		return 1;
	}
	live = tile_of_type("trash", CLS("DOCKTrashTile"), out);
	if (!trash_target || trash_target != live) {
		if (out)
			mak4_port_buf_printf(out,
			    "ERROR: No active Trash theme in this Dock process\n");
		return 1;
	}
	if (trash_full(trash_target, &is_full, out) != 0)
		return 1;
	cur = current_image(trash_target, out);
	if (!cur || !mak4_image_equal(cur, trash_replacements[is_full ? 1 : 0])) {
		if (out)
			mak4_port_buf_printf(out,
			    "ERROR: Trash pixels do not match the current empty/full Oxygen image\n");
		return 1;
	}
	if (!trash_change_method ||
	    method_getImplementation(trash_change_method) != (IMP)trash_change ||
	    !tile_hooks_active()) {
		if (out)
			mak4_port_buf_printf(out, "ERROR: Trash state hook is inactive\n");
		return 1;
	}
	return 0;
}

static int
trash_restore(struct mak4_port_buf *out)
{
	int i, rc = 0;

	if (trash_change_method &&
	    method_getImplementation(trash_change_method) != (IMP)trash_change) {
		if (out)
			mak4_port_buf_printf(out,
			    "ERROR: Another plug-in changed Trash handling; refusing to overwrite it\n");
		return 1;
	}
	if (tile_hook_unhook_if_last(0, 1, out) != 0)
		return 1;
	if (trash_change_method) {
		method_setImplementation(trash_change_method, trash_orig_change);
		trash_change_method = NULL;
		trash_orig_change = NULL;
	}
	if (trash_target) {
		CGImageRef reference = saved_original(trash_target, out);
		CGImageRef cur;
		int same = 0;
		if (reference)
			CGImageRetain(reference);
		trash_ours = true;
		MSG(void, trash_target, "removeReplacementAppImage");
		trash_ours = false;
		cur = current_image(trash_target, out);
		same = reference && cur && mak4_image_equal(cur, reference);
		if (reference)
			CGImageRelease(reference);
		MSG(void, trash_target, "release");
		trash_target = nil;
		if (!same) {
			if (out)
				mak4_port_buf_printf(out, "ERROR: Original Trash pixels were not restored\n");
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
	MSG(void, CLS("CATransaction"), "flush");
	return rc;
}

static int
trash_execute(const char *cmd, const char *path, struct mak4_port_buf *out)
{
	bool is_full = false;

	if (strcmp(cmd, "set") == 0 && trash_target && trash_image_path &&
	    strcmp(trash_image_path, path) == 0 && trash_verify(NULL) == 0) {
		cmd = "verify";
	}
	if (strcmp(cmd, "set") == 0) {
		id tile = tile_of_type("trash", CLS("DOCKTrashTile"), out);
		Method method;
		char *arg_type;
		CGImageRef prepared[2] = { NULL, NULL };
		int i;

		if (!tile)
			return 1;
		method = class_getInstanceMethod(object_getClass(tile),
		    sel_registerName("changeState:"));
		if (!method) {
			mak4_port_buf_printf(out, "ERROR: Missing Trash state method\n");
			return 1;
		}
		arg_type = method_copyArgumentType(method, 2);
		if (!arg_type || strcmp(arg_type, "B") != 0) {
			free(arg_type);
			mak4_port_buf_printf(out, "ERROR: Unsupported Trash state method signature\n");
			return 1;
		}
		free(arg_type);
		for (i = 0; i < 2; ++i) {
			char src_path[1024], ref_path[256];
			CGImageRef src, ref;
			const char *err = NULL;
			snprintf(src_path, sizeof(src_path), "%s/%s/256.png",
			    path, i ? "user-trash-full" : "user-trash");
			snprintf(ref_path, sizeof(ref_path),
			    "/System/Library/CoreServices/Dock.app/Contents/Resources/%s",
			    i ? "trashfull@2x.png" : "trashempty@2x.png");
			src = mak4_image_load(src_path);
			ref = mak4_image_load(ref_path);
			if (!src || !ref) {
				if (src) CGImageRelease(src);
				if (ref) CGImageRelease(ref);
				if (prepared[0]) CGImageRelease(prepared[0]);
				mak4_port_buf_printf(out, "ERROR: Cannot read Trash image\n");
				return 1;
			}
			prepared[i] = mak4_image_fitted(src, ref, &err);
			CGImageRelease(src);
			CGImageRelease(ref);
			if (!prepared[i]) {
				if (prepared[0]) CGImageRelease(prepared[0]);
				mak4_port_buf_printf(out, "ERROR: %s\n", err ? err : "Cannot fit image");
				return 1;
			}
		}
		if (trash_target && trash_restore(out) != 0) {
			CGImageRelease(prepared[0]);
			CGImageRelease(prepared[1]);
			return 1;
		}
		if (tile_hook_install(tile, out) != 0) {
			CGImageRelease(prepared[0]);
			CGImageRelease(prepared[1]);
			return 1;
		}
		trash_target = MSG(id, tile, "retain");
		trash_replacements[0] = prepared[0];
		trash_replacements[1] = prepared[1];
		trash_image_path = strdup(path);
		trash_change_method = method;
		trash_orig_change = method_setImplementation(method, (IMP)trash_change);
		if (trash_apply(out) != 0 || trash_verify(out) != 0) {
			trash_restore(NULL);
			return 1;
		}
	} else if (strcmp(cmd, "test-states") == 0) {
		bool initial = false, flipped = false;
		if (trash_verify(out) != 0 || trash_full(trash_target, &initial, out) != 0)
			return 1;
		MSG1(void, trash_target, "changeState:", bool, !initial);
		if (trash_verify(out) != 0 || trash_full(trash_target, &flipped, out) != 0 ||
		    flipped == initial) {
			MSG1(void, trash_target, "changeState:", bool, initial);
			mak4_port_buf_printf(out, "ERROR: Trash state did not change\n");
			return 1;
		}
		MSG1(void, trash_target, "changeState:", bool, initial);
		if (trash_verify(out) != 0)
			return 1;
		mak4_port_buf_printf(out,
		    "PASS: both empty/full images verified via Dock state changes; original state restored; no files touched.\n");
	} else if (strcmp(cmd, "verify") == 0) {
		if (trash_verify(out) != 0)
			return 1;
	} else if (strcmp(cmd, "restore") == 0) {
		if (!trash_target) {
			mak4_port_buf_printf(out, "PASS: Dock Trash was not themed.\n");
			return 0;
		}
		if (trash_restore(out) != 0)
			return 1;
		mak4_port_buf_printf(out, "PASS: stock Trash restored; state hook removed.\n");
		return 0;
	} else {
		mak4_port_buf_printf(out, "ERROR: Unknown command for trash: %s\n", cmd);
		return 1;
	}
	if (trash_full(trash_target, &is_full, out) != 0)
		return 1;
	mak4_port_buf_printf(out,
	    "PASS: Dock Trash is Oxygen %s; live pixels match; empty/full state hook active.\n",
	    is_full ? "full" : "empty");
	return 0;
}

static int
ready_to_unload(void)
{
	return !tile_hooks_any() && !trash_change_method;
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
	if (argc != 3) {
		mak4_port_buf_printf(out, "ERROR: usage: KIND COMMAND PATH\n");
		return 1;
	}
	if (strcmp(argv[0], "finder") == 0)
		return finder_execute(argv[1], argv[2], out);
	if (strcmp(argv[0], "trash") == 0)
		return trash_execute(argv[1], argv[2], out);
	mak4_port_buf_printf(out, "ERROR: Unknown tile kind: %s\n", argv[0]);
	return 1;
}
