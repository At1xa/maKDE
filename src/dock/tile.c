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

	return obj && CFGetTypeID((CFTypeRef)obj) == CFStringGetTypeID() &&
	    CFStringGetCString((CFStringRef)obj, buf, sizeof(buf),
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
		id number, tile;

		if (!cfstring_eq(MSG1(id, row, "objectForKey:", id, STR("type")), type))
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

static id
tile_layer(id tile)
{
	Ivar iv = tile ? class_getInstanceVariable(object_getClass(tile), "_layer") : NULL;
	return iv ? object_getIvar(tile, iv) : nil;
}

static CGImageRef
current_image(id tile, struct mak4_port_buf *out)
{
	id layer = tile_layer(tile), image;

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
	id layer = tile_layer(tile), saved;
	Ivar iv = layer ? class_getInstanceVariable(object_getClass(layer), "_savedImageInfo") : NULL;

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

static CGImageRef
fit_image(const char *path, CGImageRef reference, const char *missing_err,
    struct mak4_port_buf *out)
{
	CGImageRef src = mak4_image_load(path), fitted;
	const char *err = NULL;

	if (!src) {
		mak4_port_buf_printf(out, "ERROR: %s\n", missing_err);
		return NULL;
	}
	fitted = mak4_image_fitted(src, reference, &err);
	CGImageRelease(src);
	if (!fitted)
		mak4_port_buf_printf(out, "ERROR: %s\n", err ? err : "Cannot fit image");
	return fitted;
}

static void
apply_replacement(id tile, CGImageRef image, bool *ours_flag)
{
	*ours_flag = true;
	MSG3(void, tile,
	    "setReplacementAppImage:usesIconServices:glassCompositingFilter:",
	    id, (id)image, bool, false, id, nil);
	*ours_flag = false;
	MSG(void, CLS("CATransaction"), "flush");
}

static int
restore_tile_pixels(id tile, bool *ours_flag, struct mak4_port_buf *out)
{
	CGImageRef original = saved_original(tile, out), cur;
	int same;

	if (!original)
		return 0;
	CGImageRetain(original);
	*ours_flag = true;
	MSG(void, tile, "removeReplacementAppImage");
	*ours_flag = false;
	MSG(void, CLS("CATransaction"), "flush");
	cur = current_image(tile, out);
	same = cur && mak4_image_equal(cur, original);
	CGImageRelease(original);
	return same;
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
	TILE_HOOK_REMOVE = 0, TILE_HOOK_SET2, TILE_HOOK_SET3, TILE_HOOK_SET4,
	TILE_HOOK_COUNT
};

struct tile_hook {
	const char *selector, *encoding;
	IMP replacement;
	Method method;
	IMP original;
};

static struct tile_hook tile_hooks[TILE_HOOK_COUNT];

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
	apply_replacement(tile, finder_expected, &finder_ours);
	finder_target_tile = tile;
}

static void
sync_tile(id self, int force)
{
	if (!finder_ours && finder_expected && is_finder(self)) {
		CGImageRef cur = force ? NULL : current_image(self, NULL);
		if (force || self != finder_target_tile ||
		    !mak4_image_equal(cur, finder_expected)) {
			finder_apply(self);
			finder_reapplied++;
		}
	}
	if (!trash_ours && trash_target && self == trash_target) {
		bool is_full = false;
		CGImageRef cur;
		if (force || (trash_full(self, &is_full, NULL) == 0 &&
		    (!(cur = current_image(self, NULL)) ||
		    !mak4_image_equal(cur, trash_replacements[is_full ? 1 : 0])))) {
			if (trash_apply(NULL) != 0)
				snprintf(trash_error, sizeof(trash_error),
				    "Trash re-apply failed");
		}
	}
}

static void
tile_removed(id self, SEL cmd)
{
	dispatch_group_enter(mak4_calls());
	((void (*)(id, SEL))tile_hooks[TILE_HOOK_REMOVE].original)(self, cmd);
	sync_tile(self, 1);
	dispatch_group_leave(mak4_calls());
}

static void
tile_image_set2(id self, SEL cmd, id image, long style)
{
	dispatch_group_enter(mak4_calls());
	((void (*)(id, SEL, id, long))tile_hooks[TILE_HOOK_SET2].original)(
	    self, cmd, image, style);
	sync_tile(self, 0);
	dispatch_group_leave(mak4_calls());
}

static void
tile_image_set3(id self, SEL cmd, id image, long style, id filter)
{
	dispatch_group_enter(mak4_calls());
	((void (*)(id, SEL, id, long, id))tile_hooks[TILE_HOOK_SET3].original)(
	    self, cmd, image, style, filter);
	sync_tile(self, 0);
	dispatch_group_leave(mak4_calls());
}

static void
tile_image_set4(id self, SEL cmd, id image, long style, id filter, id sdf)
{
	dispatch_group_enter(mak4_calls());
	((void (*)(id, SEL, id, long, id, id))
	    tile_hooks[TILE_HOOK_SET4].original)(self, cmd, image, style,
	    filter, sdf);
	sync_tile(self, 0);
	dispatch_group_leave(mak4_calls());
}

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

static int
tile_hooks_state(int all)
{
	for (size_t i = 0; i < TILE_HOOK_COUNT; i++) {
		int on = tile_hooks[i].method &&
		    method_getImplementation(tile_hooks[i].method) == tile_hooks[i].replacement;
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

	if (tile_hooks_state(1))
		return 0;
	for (size_t i = 0; i < TILE_HOOK_COUNT; i++) {
		const char *enc;
		methods[i] = class_getInstanceMethod(cls,
		    sel_registerName(tile_hooks[i].selector));
		enc = methods[i] ? method_getTypeEncoding(methods[i]) : NULL;
		if (!methods[i] || !enc || strcmp(enc, tile_hooks[i].encoding) != 0) {
			if (out)
				mak4_port_buf_printf(out,
				    "ERROR: Unsupported Dock: missing or changed %s method\n",
				    tile_hooks[i].selector);
			return 1;
		}
	}
	for (size_t i = 0; i < TILE_HOOK_COUNT; i++) {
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
	if ((finder_expected && !releasing_finder) ||
	    (trash_target && !releasing_trash))
		return 0;
	for (size_t i = 0; i < TILE_HOOK_COUNT; i++) {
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
	for (size_t i = 0; i < TILE_HOOK_COUNT; i++) {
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

	if (!cur || !mak4_image_equal(cur, expected)) {
		if (out)
			mak4_port_buf_printf(out, "ERROR: %s\n", mismatch_err);
		return 1;
	}
	return 0;
}

static int
finder_check(id tile, struct mak4_port_buf *out)
{
	if (!finder_expected || finder_target_tile != tile) {
		if (out)
			mak4_port_buf_printf(out,
			    "ERROR: No active Finder tile theme in this Dock process; set again\n");
		return 1;
	}
	if (verify_tile_image(tile, finder_expected,
	    "Finder Dock layer no longer matches the replacement", out) != 0)
		return 1;
	if (!tile_hooks_state(1)) {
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
		CGImageRef reference, replacement, cur;
		char missing[1152];
		CGRect rb;

		if (finder_expected && finder_image_path &&
		    strcmp(finder_image_path, path) == 0 &&
		    finder_check(tile, NULL) == 0) {
			mak4_port_buf_printf(out,
			    "PASS: Finder Dock layer already matches the replacement.\n");
			return 0;
		}
		if (!(reference = saved_original(tile, out)))
			return 1;
		snprintf(missing, sizeof(missing), "Cannot read image: %s", path);
		if (!(replacement = fit_image(path, reference, missing, out)))
			return 1;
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
		int ok;
		if (!finder_expected) {
			mak4_port_buf_printf(out, "PASS: Finder Dock layer was not themed.\n");
			return 0;
		}
		if (tile_hook_unhook_if_last(1, 0, out) != 0)
			return 1;
		ok = restore_tile_pixels(tile, &finder_ours, out);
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
	apply_replacement(trash_target, trash_replacements[is_full ? 1 : 0],
	    &trash_ours);
	return 0;
}

static void
trash_change(id self, SEL cmd, bool value)
{
	dispatch_group_enter(mak4_calls());
	((void (*)(id, SEL, bool))trash_orig_change)(self, cmd, value);
	if (self == trash_target && trash_apply(NULL) != 0)
		snprintf(trash_error, sizeof(trash_error), "Trash state apply failed");
	dispatch_group_leave(mak4_calls());
}

static int
trash_verify(struct mak4_port_buf *out)
{
	id live;
	bool is_full = false;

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
	if (verify_tile_image(trash_target, trash_replacements[is_full ? 1 : 0],
	    "Trash pixels do not match the current empty/full theme image", out) != 0)
		return 1;
	if (!trash_change_method ||
	    method_getImplementation(trash_change_method) != (IMP)trash_change ||
	    !tile_hooks_state(1)) {
		if (out)
			mak4_port_buf_printf(out, "ERROR: Trash state hook is inactive\n");
		return 1;
	}
	return 0;
}

static int
trash_restore(struct mak4_port_buf *out)
{
	int rc = 0;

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
		int same = restore_tile_pixels(trash_target, &trash_ours, out);
		MSG(void, trash_target, "release");
		trash_target = nil;
		if (!same) {
			if (out)
				mak4_port_buf_printf(out, "ERROR: Original Trash pixels were not restored\n");
			rc = 1;
		}
	}
	for (int i = 0; i < 2; ++i) {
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
	bool is_full = false;

	if (strcmp(cmd, "set") == 0 && trash_target && trash_image_path &&
	    strcmp(trash_image_path, path) == 0 && trash_verify(NULL) == 0)
		cmd = "verify";
	if (strcmp(cmd, "set") == 0) {
		id tile = tile_of_type("trash", CLS("DOCKTrashTile"), out);
		Method method;
		char *arg_type;
		CGImageRef prepared[2] = { NULL, NULL };

		if (!tile)
			return 1;
		method = class_getInstanceMethod(object_getClass(tile),
		    sel_registerName("changeState:"));
		arg_type = method ? method_copyArgumentType(method, 2) : NULL;
		if (!method || !arg_type || strcmp(arg_type, "B") != 0) {
			free(arg_type);
			mak4_port_buf_printf(out, !method ?
			    "ERROR: Missing Trash state method\n" :
			    "ERROR: Unsupported Trash state method signature\n");
			return 1;
		}
		free(arg_type);
		for (int i = 0; i < 2; ++i) {
			char src_path[1024], ref_path[256];
			CGImageRef ref;
			snprintf(src_path, sizeof(src_path), "%s/%s/256.png",
			    path, i ? "user-trash-full" : "user-trash");
			snprintf(ref_path, sizeof(ref_path),
			    "/System/Library/CoreServices/Dock.app/Contents/Resources/%s",
			    i ? "trashfull@2x.png" : "trashempty@2x.png");
			ref = mak4_image_load(ref_path);
			prepared[i] = ref ? fit_image(src_path, ref, "Cannot read Trash image", out) : NULL;
			if (!ref)
				mak4_port_buf_printf(out, "ERROR: Cannot read Trash image\n");
			else
				CGImageRelease(ref);
			if (!prepared[i]) {
				if (prepared[0]) CGImageRelease(prepared[0]);
				return 1;
			}
		}
		if ((trash_target && trash_restore(out) != 0) ||
		    tile_hook_install(tile, out) != 0) {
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
	    "PASS: Dock Trash is themed (%s); live pixels match; empty/full state hook active.\n",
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
