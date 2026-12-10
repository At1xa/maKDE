#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <ImageIO/ImageIO.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../image.h"
#include "../menubar/popup-anchor.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "badge-text.h"
#include "icon-highlight.h"
#include "presentation-cache.h"
#include "task-geometry.h"
/* task-badge.h and task-image.h require task-geometry.h. */
#include "task-applet.h"
#include "task-badge.h"
#include "task-image.h"

/* AppKit / Dock constants. */
enum {
	DOCK_ACTION_OPEN = 0,
	DOCK_ACTION_REVEAL = 1,
	REDRAW_ON_DISPLAY = 1,
	FOCUS_RING_NONE = 1,
	NO_CELL_MASK = 0,
	COMP_COPY = 1,
	TRACK_OPTS = 0x01 | 0x80 | 0x200,
	MOD_CONTROL = 1UL << 18,
	MOD_OPTION = 1UL << 19,
	MOD_COMMAND = 1UL << 20
};

extern id NSAccessibilityGroupRole;
extern const id kCAGravityResize;

struct weak_slot {
	uint64_t gen;
	id obj;
};

struct btn_data {
	struct mak4_task_frames frames;
	uint64_t token;
	id identity;
	id icon_image;
	CGRect icon_rect;
	CGRect icon_box;
	id badge_text;
	struct mak4_badge_colors badge_colors;
	CGFloat scale;
	int active;
	id (^context_menu)(void);
	CGFloat (^popup_edge)(void);
	BOOL (^top_edge)(void);
	id tracking;
	int hover;
	unsigned long press_modifiers;
	struct mak4_badge_layout badge;
	struct mak4_badge_text badge_text_cache;
	id badge_string;
	CGRect icon_content;
	id frame_layer;
	id icon_layer;
	id badge_layer;
	CGImageRef frame_cg[2];
	CGImageRef icon_cg[2];
	CGImageRef badge_cg;
	CGRect badge_frame;
	int badge_built;
};

struct applet_data {
	uint64_t token;
	struct mak4_badge_colors badge_colors;
	id model;
	struct mak4_task_art *theme;
	id buttons;
	id icons;
	id subscription;
	id task_buttons;
	uint64_t theme_revision;
	struct mak4_task_counts counts;
	CGFloat rendering_scale;
	int top_edge;
	id assets_directory;
	id colors_file;
	CGFloat launcher_inset;
	id items;
	id active_pid;
	void (^activate_item)(id);
	void (^activation_failed)(id);
	id finder_icon;
	CGFloat popup_edge;
};

struct objc_class_stub {
	uintptr_t isa;
	Class (*__ptrauth(ptrauth_key_function_pointer, 1, 0xc671)
	               initializer)(void *, uintptr_t);
};

static Class btn_class;
static ptrdiff_t btn_offset;
static Class applet_class;
static ptrdiff_t applet_offset;
static struct weak_slot *slots;
static size_t slot_cap;
static uint64_t next_gen;

static struct btn_data *
btn_state(id self)
{
	return (struct btn_data *)((char *)self + btn_offset);
}

static struct applet_data *
applet_state(id self)
{
	return (struct applet_data *)((char *)self + applet_offset);
}

static uint64_t
slot_register(id obj)
{
	size_t i, cap;
	struct weak_slot *grown;

	for (i = 0; i < slot_cap; i++) {
		if (!slots[i].obj) {
			slots[i].gen = ++next_gen;
			slots[i].obj = obj;
			return slots[i].gen;
		}
	}
	cap = slot_cap ? slot_cap * 2 : 32;
	grown = realloc(slots, cap * sizeof(*grown));
	if (!grown)
		return 0;
	for (i = slot_cap; i < cap; i++) {
		grown[i].gen = 0;
		grown[i].obj = nil;
	}
	slots = grown;
	i = slot_cap;
	slot_cap = cap;
	slots[i].gen = ++next_gen;
	slots[i].obj = obj;
	return slots[i].gen;
}

static void
slot_clear(uint64_t token)
{
	size_t i;

	if (!token)
		return;
	for (i = 0; i < slot_cap; i++) {
		if (slots[i].gen == token) {
			slots[i].gen = 0;
			slots[i].obj = nil;
			return;
		}
	}
}

static id
slot_get(uint64_t token)
{
	size_t i;

	if (!token)
		return nil;
	for (i = 0; i < slot_cap; i++) {
		if (slots[i].gen == token)
			return slots[i].obj;
	}
	return nil;
}

static void
assign_copy(id *field, id value)
{
	id copy = value ? MSG(id, value, "copy") : nil;

	mak4_assign(field, copy);
	if (copy)
		CFRelease(copy);
}

static void
assign_block(void *field, void *block)
{
	void **slot = field;
	void *copy = block ? Block_copy(block) : NULL;

	if (*slot)
		Block_release(*slot);
	*slot = copy;
}

static void
release_image(CGImageRef *image)
{
	if (*image) {
		CGImageRelease(*image);
		*image = NULL;
	}
}

static void
release_context(CGContextRef *context)
{
	if (*context) {
		CGContextRelease(*context);
		*context = NULL;
	}
}

static const char *
fs_repr(id path)
{
	return path ? MSG(const char *, path, "fileSystemRepresentation") :
	              NULL;
}

static id
no_layer_actions(void)
{
	static id actions;
	static const char *const keys[] = { "contents", "contentsScale",
	                                    "frame",    "bounds",
	                                    "position", "hidden",
	                                    "opacity" };
	id null_action, dict;
	size_t i;

	if (!actions) {
		null_action = MSG(id, CLS("NSNull"), "null");
		dict = MSG(id, CLS("NSMutableDictionary"), "new");
		for (i = 0; i < sizeof(keys) / sizeof(*keys); i++)
			mak4_put(dict, keys[i], null_action);
		actions = MSG(id, dict, "copy");
		CFRelease(dict);
	}
	return actions;
}

static id
make_sublayer(id parent)
{
	id layer = MSG(id, CLS("CALayer"), "layer");

	MSG1(void, layer, "setActions:", id, no_layer_actions());
	MSG1(void, layer, "setContentsGravity:", id, kCAGravityResize);
	MSG1(void, parent, "addSublayer:", id, layer);
	return layer;
}

static void
ensure_task_menu_images_visible(id menu)
{
	SEL sel = sel_registerName("setPreferredImageVisibility:");
	id items, item;
	unsigned long i, n;

	if (!menu)
		return;
	items = MSG(id, menu, "itemArray");
	n = mak4_count(items);
	for (i = 0; i < n; i++) {
		item = mak4_at(items, i);
		if (MSG(id, item, "image") &&
		    MSG1(BOOL, item, "respondsToSelector:", SEL, sel))
			((void (*)(id, SEL, long))objc_msgSend)(item, sel, 1);
		if (MSG(BOOL, item, "hasSubmenu"))
			ensure_task_menu_images_visible(
				MSG(id, item, "submenu"));
	}
}

static CGRect
task_icon_content(id image)
{
	static const char content_key = 0;
	id cached;
	CGSize sz;
	CGRect proposed, result, b;
	CGImageRef bitmap;
	double pw, ph, side, x, top, sx, sy;
	size_t width, height;
	unsigned char *pixels;

	if (!image)
		return CGRectZero;
	sz = MSG(CGSize, image, "size");
	if (sz.width <= 0 || sz.height <= 0)
		return CGRectZero;
	cached = objc_getAssociatedObject(image, &content_key);
	if (cached)
		return MSG(CGRect, cached, "rectValue");
	proposed = CGRectMake(0, 0, 256, 256);
	result = CGRectZero;
	bitmap = MSG3(CGImageRef, image,
	              "CGImageForProposedRect:context:hints:", CGRect *,
	              &proposed, id, nil, id, nil);
	if (!bitmap)
		return CGRectZero;
	pw = (double)CGImageGetWidth(bitmap);
	ph = (double)CGImageGetHeight(bitmap);
	pixels = mak4_image_pixels_limit(bitmap, &width, &height, 8192);
	if (!pixels)
		return CGRectZero;
	b = mak4_image_alpha_bounds(pixels, (int)width, (int)height, 96);
	free(pixels);
	if (!CGRectIsEmpty(b)) {
		side = fmin(fmax(b.size.width, b.size.height), fmin(pw, ph));
		x = fmin(fmax(CGRectGetMidX(b) - side / 2.0, 0.0), pw - side);
		top = fmin(fmax(CGRectGetMidY(b) - side / 2.0, 0.0),
		           ph - side);
		sx = sz.width / pw;
		sy = sz.height / ph;
		result = CGRectMake(x * sx, (ph - top - side) * sy, side * sx,
		                    side * sy);
	}
	objc_setAssociatedObject(
		image, &content_key,
		MSG1(id, CLS("NSValue"), "valueWithRect:", CGRect, result),
		OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	return result;
}

static id
shared_file_icon(id url_str)
{
	static id cache;
	id key, icon, url, ws, ut;

	if (!cache)
		cache = MSG(id, CLS("NSMutableDictionary"), "new");
	key = url_str ? url_str : STR("");
	if ((icon = MSG1(id, cache, "objectForKey:", id, key)))
		return icon;
	url = MSG1(id, CLS("NSURL"), "URLWithString:", id, key);
	ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	if (url && MSG(BOOL, url, "isFileURL")) {
		icon = MSG1(id, ws, "iconForFile:", id, MSG(id, url, "path"));
	} else {
		ut = MSG1(id, CLS("UTType"), "typeWithFilenameExtension:", id,
		          STR("webloc"));
		icon = MSG1(id, ws, "iconForContentType:", id, ut);
	}
	if (icon) {
		if (mak4_count(cache) >= 256)
			MSG(void, cache, "removeAllObjects");
		MSG2(void, cache, "setObject:forKey:", id, icon, id, key);
	}
	return icon;
}

static void
log_exception(id exc, const char *where)
{
	id reason = exc ? MSG(id, exc, "reason") : nil;
	const char *text =
		reason ? MSG(const char *, reason, "UTF8String") : NULL;

	fprintf(stderr, "Panel exception (%s): %s\n", where,
	        text ? text : "unknown");
}

/* --- MAK4TaskButton --- */

static void
btn_release_icon_cache(struct btn_data *s)
{
	release_image(&s->icon_cg[0]);
	release_image(&s->icon_cg[1]);
}

static void
btn_release_badge_cache(struct btn_data *s)
{
	release_image(&s->badge_cg);
	s->badge_frame = CGRectZero;
	s->badge_built = 0;
}

static void
btn_invalidate_badge(struct btn_data *s)
{
	mak4_badge_clear(&s->badge);
	mak4_assign(&s->badge_string, nil);
	btn_release_icon_cache(s);
	btn_release_badge_cache(s);
}

static id
btn_init_frame(id self, SEL cmd, CGRect frame)
{
	struct objc_super super = { self, objc_getClass("NSButton") };
	id cell;

	self = ((id (*)(struct objc_super *, SEL, CGRect))objc_msgSendSuper)(
		&super, cmd, frame);
	if (self) {
		btn_state(self)->token = slot_register(self);
		MSG1(void, self, "setWantsLayer:", BOOL, YES);
		MSG1(void, self, "setLayerContentsRedrawPolicy:", long,
		     REDRAW_ON_DISPLAY);
		MSG1(void, self, "setBordered:", BOOL, NO);
		MSG1(void, self, "setTitle:", id, STR(""));
		MSG1(void, self, "setImage:", id, nil);
		MSG1(void, self, "setFocusRingType:", unsigned long,
		     FOCUS_RING_NONE);
		if ((cell = MSG(id, self, "cell")))
			MSG1(void, cell, "setHighlightsBy:", unsigned long,
			     NO_CELL_MASK);
	}
	return self;
}

static void
btn_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSButton") };
	struct btn_data *s = btn_state(self);

	slot_clear(s->token);
	s->token = 0;
	release_image(&s->frame_cg[0]);
	release_image(&s->frame_cg[1]);
	btn_release_icon_cache(s);
	btn_release_badge_cache(s);
	mak4_task_frames_clear(&s->frames);
	mak4_badge_text_clear(&s->badge_text_cache);
	mak4_badge_clear(&s->badge);
	mak4_assign(&s->identity, nil);
	mak4_assign(&s->icon_image, nil);
	mak4_assign(&s->badge_text, nil);
	mak4_assign(&s->badge_string, nil);
	mak4_assign(&s->tracking, nil);
	mak4_assign(&s->frame_layer, nil);
	mak4_assign(&s->icon_layer, nil);
	mak4_assign(&s->badge_layer, nil);
	assign_block(&s->context_menu, NULL);
	assign_block(&s->popup_edge, NULL);
	assign_block(&s->top_edge, NULL);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static id
btn_frame_image(id self, SEL cmd)
{
	(void)cmd;
	return mak4_task_frames_image(&btn_state(self)->frames, 0);
}

static id
btn_hover_image(id self, SEL cmd)
{
	(void)cmd;
	return mak4_task_frames_image(&btn_state(self)->frames, 1);
}

static void
btn_set_frames(id self, CGImageRef normal, CGImageRef hover,
               const struct mak4_task_frame_key *key)
{
	struct btn_data *s = btn_state(self);

	if (!mak4_task_frames_set(&s->frames, key, normal, hover))
		return;
	release_image(&s->frame_cg[0]);
	release_image(&s->frame_cg[1]);
	s->frame_cg[0] = normal ? CGImageRetain(normal) : NULL;
	s->frame_cg[1] = hover ? CGImageRetain(hover) : NULL;
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static void
btn_set_frame_sel(id self, SEL cmd, CGImageRef normal, CGImageRef hover,
                  const struct mak4_task_frame_key *key)
{
	(void)cmd;
	btn_set_frames(self, normal, hover, key);
}

static id
btn_get_identity(id self, SEL cmd)
{
	(void)cmd;
	return btn_state(self)->identity;
}

static void
btn_set_identity(id self, SEL cmd, id identity)
{
	(void)cmd;
	assign_copy(&btn_state(self)->identity, identity);
}

static id
btn_get_icon_image(id self, SEL cmd)
{
	(void)cmd;
	return btn_state(self)->icon_image;
}

static void
btn_set_icon_image(id self, SEL cmd, id image)
{
	struct btn_data *s = btn_state(self);

	(void)cmd;
	if (s->icon_image == image)
		return;
	mak4_assign(&s->icon_image, image);
	s->icon_content = task_icon_content(image);
	btn_release_icon_cache(s);
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static CGRect
btn_get_icon_rect(id self, SEL cmd)
{
	(void)cmd;
	return btn_state(self)->icon_rect;
}

static void
btn_set_icon_rect(id self, SEL cmd, CGRect rect)
{
	struct btn_data *s = btn_state(self);

	(void)cmd;
	if (CGRectEqualToRect(s->icon_rect, rect))
		return;
	s->icon_rect = rect;
	btn_invalidate_badge(s);
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static CGRect
btn_get_icon_box(id self, SEL cmd)
{
	(void)cmd;
	return btn_state(self)->icon_box;
}

static void
btn_set_icon_box(id self, SEL cmd, CGRect rect)
{
	struct btn_data *s = btn_state(self);

	(void)cmd;
	if (CGRectEqualToRect(s->icon_box, rect))
		return;
	s->icon_box = rect;
	btn_invalidate_badge(s);
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static void
btn_set_badge_colors(id self, struct mak4_badge_colors colors)
{
	struct btn_data *s = btn_state(self);

	if (!memcmp(&s->badge_colors, &colors, sizeof(colors)))
		return;
	s->badge_colors = colors;
	btn_invalidate_badge(s);
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static id
btn_get_badge_text(id self, SEL cmd)
{
	(void)cmd;
	return btn_state(self)->badge_text;
}

static void
btn_set_badge_text(id self, SEL cmd, id text)
{
	struct btn_data *s = btn_state(self);

	(void)cmd;
	if (text == s->badge_text ||
	    (text && MSG1(BOOL, text, "isEqual:", id, s->badge_text)))
		return;
	assign_copy(&s->badge_text, text);
	btn_release_icon_cache(s);
	btn_release_badge_cache(s);
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static CGFloat
btn_get_scale(id self, SEL cmd)
{
	(void)cmd;
	return btn_state(self)->scale;
}

static void
btn_set_scale(id self, SEL cmd, CGFloat scale)
{
	struct btn_data *s = btn_state(self);

	(void)cmd;
	if (s->scale == scale)
		return;
	s->scale = scale;
	btn_release_icon_cache(s);
	btn_release_badge_cache(s);
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static BOOL
btn_get_active(id self, SEL cmd)
{
	(void)cmd;
	return btn_state(self)->active != 0;
}

static void
btn_set_active(id self, SEL cmd, BOOL active)
{
	(void)cmd;
	btn_state(self)->active = active != 0;
}

static id (^btn_get_context_menu(id self, SEL cmd))(void)
{
	(void)cmd;
	return btn_state(self)->context_menu;
}

static void
btn_set_context_menu(id self, SEL cmd, id (^block)(void))
{
	(void)cmd;
	assign_block(&btn_state(self)->context_menu, block);
}

static CGFloat (^btn_get_popup_edge(id self, SEL cmd))(void)
{
	(void)cmd;
	return btn_state(self)->popup_edge;
}

static void
btn_set_popup_edge(id self, SEL cmd, CGFloat (^block)(void))
{
	(void)cmd;
	assign_block(&btn_state(self)->popup_edge, block);
}

static BOOL (^btn_get_top_edge(id self, SEL cmd))(void)
{
	(void)cmd;
	return btn_state(self)->top_edge;
}

static void
btn_set_top_edge(id self, SEL cmd, BOOL (^block)(void))
{
	(void)cmd;
	assign_block(&btn_state(self)->top_edge, block);
}

static void
btn_ensure_sublayers(id self)
{
	struct btn_data *s = btn_state(self);
	id root = MSG(id, self, "layer");

	if (!root)
		return;
	if (!s->frame_layer)
		mak4_assign(&s->frame_layer, make_sublayer(root));
	if (!s->icon_layer)
		mak4_assign(&s->icon_layer, make_sublayer(root));
	if (!s->badge_layer)
		mak4_assign(&s->badge_layer, make_sublayer(root));
}

static void
btn_update_tracking_areas(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSButton") };
	struct btn_data *s = btn_state(self);
	id raw, area;

	if (!s->tracking) {
		raw = MSG(id, CLS("NSTrackingArea"), "alloc");
		area = MSG4(id, raw,
		            "initWithRect:options:owner:userInfo:", CGRect,
		            CGRectZero, unsigned long, TRACK_OPTS, id, self,
		            id, nil);
		mak4_assign(&s->tracking, area);
		CFRelease(area);
		MSG1(void, self, "addTrackingArea:", id, s->tracking);
	}
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static void
btn_mouse_entered(id self, SEL cmd, id event)
{
	(void)cmd;
	(void)event;
	btn_state(self)->hover = 1;
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static void
btn_mouse_exited(id self, SEL cmd, id event)
{
	(void)cmd;
	(void)event;
	btn_state(self)->hover = 0;
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static const struct mak4_badge_layout *
btn_badge_layout(struct btn_data *s)
{
	CFStringRef text = mak4_badge_text(&s->badge_text_cache,
	                                   (CFStringRef)s->badge_text, NULL);
	id label = (id)text;
	struct mak4_task_rect box;
	struct mak4_task_icon icon;

	if (label != s->badge_string &&
	    !(label && MSG1(BOOL, label, "isEqual:", id, s->badge_string))) {
		box = (struct mak4_task_rect){ CGRectGetMinX(s->icon_box),
		                               CGRectGetMinY(s->icon_box),
		                               s->icon_box.size.width,
		                               s->icon_box.size.height };
		icon = (struct mak4_task_icon){ CGRectGetMinX(s->icon_rect),
		                                CGRectGetMinY(s->icon_rect),
		                                s->icon_rect.size.width };
		if (mak4_badge_prepare(&s->badge, text, box, icon, NULL,
		                       &s->badge_colors)) {
			assign_copy(&s->badge_string, label);
			btn_release_icon_cache(s);
			btn_release_badge_cache(s);
		}
	}
	return &s->badge;
}

static CGImageRef
btn_icon_cg(struct btn_data *s, int highlighted)
{
	unsigned slot = highlighted ? 1 : 0;
	CGFloat scale;
	size_t w, h;
	CGContextRef ctx __attribute__((cleanup(release_context))) = NULL;
	const struct mak4_badge_layout *badge;
	id gc;

	if (s->icon_cg[slot])
		return s->icon_cg[slot];
	if (!s->icon_image || s->icon_rect.size.width <= 0 ||
	    s->icon_rect.size.height <= 0)
		return NULL;
	scale = s->scale > 0 ? s->scale : 2.0;
	w = (size_t)lround(s->icon_rect.size.width * scale);
	h = (size_t)lround(s->icon_rect.size.height * scale);
	if (!w || !h)
		return NULL;
	ctx = mak4_task_art_context(w, h);
	if (!ctx)
		return NULL;
	MSG(void, CLS("NSGraphicsContext"), "saveGraphicsState");
	gc = MSG2(id, CLS("NSGraphicsContext"),
	          "graphicsContextWithCGContext:flipped:", CGContextRef, ctx,
	          BOOL, NO);
	MSG1(void, CLS("NSGraphicsContext"), "setCurrentContext:", id, gc);
	MSG4(void, s->icon_image,
	     "drawInRect:fromRect:operation:fraction:", CGRect,
	     CGRectMake(0, 0, (CGFloat)w, (CGFloat)h), CGRect, s->icon_content,
	     unsigned long, COMP_COPY, CGFloat, 1.0);
	MSG(void, CLS("NSGraphicsContext"), "restoreGraphicsState");
	if (highlighted)
		mak4_icon_highlight((uint8_t *)CGBitmapContextGetData(ctx),
		                    w * h, 0.7);
	badge = btn_badge_layout(s);
	if (badge->line) {
		CGContextSaveGState(ctx);
		CGContextTranslateCTM(ctx, 0.0, (CGFloat)h);
		CGContextScaleCTM(ctx, scale, -scale);
		CGContextTranslateCTM(ctx, -CGRectGetMinX(s->icon_rect),
		                      -CGRectGetMinY(s->icon_rect));
		mak4_badge_cut(ctx, badge);
		CGContextRestoreGState(ctx);
	}
	s->icon_cg[slot] = CGBitmapContextCreateImage(ctx);
	return s->icon_cg[slot];
}

static CGImageRef
btn_badge_cg(struct btn_data *s)
{
	const struct mak4_badge_layout *badge = btn_badge_layout(s);
	CGFloat scale;
	CGRect frame;
	size_t pw, ph;
	CGContextRef ctx __attribute__((cleanup(release_context))) = NULL;

	if (s->badge_built)
		return s->badge_cg;
	s->badge_built = 1;
	if (!badge->line)
		return NULL;
	scale = s->scale > 0 ? s->scale : 2.0;
	frame = CGRectIntegral(CGRectMake(badge->geometry.badge.x - 1.0,
	                                  badge->geometry.badge.y - 1.0,
	                                  badge->geometry.badge.width + 2.0,
	                                  badge->geometry.badge.height + 2.0));
	pw = (size_t)lround(frame.size.width * scale);
	ph = (size_t)lround(frame.size.height * scale);
	if (!pw || !ph)
		return NULL;
	ctx = mak4_task_art_context(pw, ph);
	if (!ctx)
		return NULL;
	CGContextTranslateCTM(ctx, 0.0, (CGFloat)ph);
	CGContextScaleCTM(ctx, scale, -scale);
	CGContextTranslateCTM(ctx, -CGRectGetMinX(frame),
	                      -CGRectGetMinY(frame));
	mak4_badge_draw(ctx, badge, &s->badge_colors);
	s->badge_frame = frame;
	s->badge_cg = CGBitmapContextCreateImage(ctx);
	return s->badge_cg;
}

static BOOL
ret_yes(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return YES;
}

static BOOL
ret_no(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return NO;
}

static BOOL
ret_first_mouse(id self, SEL cmd, id event)
{
	(void)self;
	(void)cmd;
	(void)event;
	return YES;
}

static void
btn_layout(id self, SEL cmd)
{
	(void)cmd;
	btn_ensure_sublayers(self);
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static void
btn_update_layer(id self, SEL cmd)
{
	struct btn_data *s = btn_state(self);
	CGFloat scale = s->scale > 0 ? s->scale : 2.0;
	const struct mak4_badge_layout *badge = btn_badge_layout(s);
	CGImageRef frame_img = s->hover ? s->frame_cg[1] : s->frame_cg[0];
	CGImageRef icon_img = btn_icon_cg(s, s->hover);
	CGImageRef badge_img = badge->line ? btn_badge_cg(s) : NULL;
	CGRect bounds = MSG(CGRect, self, "bounds");

	(void)cmd;
	btn_ensure_sublayers(self);
	MSG(void, CLS("CATransaction"), "begin");
	MSG1(void, CLS("CATransaction"), "setDisableActions:", BOOL, YES);
	if (s->frame_layer) {
		MSG1(void, s->frame_layer, "setFrame:", CGRect, bounds);
		MSG1(void, s->frame_layer, "setContents:", id, (id)frame_img);
		MSG1(void, s->frame_layer, "setContentsScale:", CGFloat,
		     scale);
		MSG1(void, s->frame_layer, "setHidden:", BOOL,
		     frame_img == NULL);
	}
	if (s->icon_layer) {
		MSG1(void, s->icon_layer, "setFrame:", CGRect, s->icon_rect);
		MSG1(void, s->icon_layer, "setContents:", id, (id)icon_img);
		MSG1(void, s->icon_layer, "setContentsScale:", CGFloat, scale);
		MSG1(void, s->icon_layer, "setHidden:", BOOL,
		     icon_img == NULL);
	}
	if (s->badge_layer) {
		MSG1(void, s->badge_layer, "setFrame:", CGRect,
		     s->badge_frame);
		MSG1(void, s->badge_layer, "setContents:", id, (id)badge_img);
		MSG1(void, s->badge_layer, "setContentsScale:", CGFloat,
		     scale);
		MSG1(void, s->badge_layer, "setHidden:", BOOL,
		     badge_img == NULL);
	}
	MSG(void, CLS("CATransaction"), "commit");
}

static BOOL
btn_ax_selected(id self, SEL cmd)
{
	(void)cmd;
	return btn_state(self)->active != 0;
}

struct btn_exc_ctx {
	id self;
	SEL cmd;
	id arg;
	BOOL ok;
	id caught;
};

static void
catch_save(id exc, void *ctx)
{
	struct btn_exc_ctx *c = ctx;

	c->caught = exc ? (id)CFRetain(exc) : nil;
}

static void
super_mouse_down_body(void *ctx)
{
	struct btn_exc_ctx *c = ctx;
	struct objc_super super = { c->self, objc_getClass("NSButton") };

	((void (*)(struct objc_super *, SEL, id))objc_msgSendSuper)(
		&super, c->cmd, c->arg);
}

static void
right_mouse_down_body(void *ctx)
{
	struct btn_exc_ctx *c = ctx;
	id self = c->self, event = c->arg;
	struct btn_data *s = btn_state(self);
	id menu, win;
	CGFloat edge;
	CGRect rect;

	menu = s->context_menu ? s->context_menu() : nil;
	if (!menu)
		return;
	ensure_task_menu_images_visible(menu);
	mak4_popup_menu_prepare(menu);
	edge = s->popup_edge ? s->popup_edge() : NAN;
	win = MSG(id, self, "window");
	if (isnan(edge) || !win) {
		MSG3(void, CLS("NSMenu"),
		     "popUpContextMenu:withEvent:forView:", id, menu, id,
		     event, id, self);
		return;
	}
	rect = MSG1(CGRect, win, "convertRectToScreen:", CGRect,
	            MSG2(CGRect, self, "convertRect:toView:", CGRect,
	                 MSG(CGRect, self, "bounds"), id, nil));
	mak4_popup_menu_present(menu, CGRectGetMinX(rect), edge,
	                        s->top_edge && s->top_edge());
}

static void
log_right_click_exc(id exc, void *ctx)
{
	(void)ctx;
	log_exception(exc, "task rightMouseDown");
}

static void
btn_right_mouse_down(id self, SEL cmd, id event)
{
	struct btn_exc_ctx ctx = { self, cmd, event, NO, nil };

	mak4_try_catch(right_mouse_down_body, &ctx, log_right_click_exc);
}

static void
btn_mouse_down(id self, SEL cmd, id event)
{
	struct btn_data *s = btn_state(self);
	unsigned long mods = MSG(unsigned long, event, "modifierFlags");
	struct btn_exc_ctx ctx = { self, cmd, event, NO, nil };

	if (mods & MOD_CONTROL) {
		btn_right_mouse_down(self, NULL, event);
		return;
	}
	s->press_modifiers = mods;
	mak4_try_catch(super_mouse_down_body, &ctx, catch_save);
	s->press_modifiers = 0;
	if (ctx.caught)
		MSG(void, MSG(id, ctx.caught, "autorelease"), "raise");
}

static void
show_menu_body(void *ctx)
{
	struct btn_exc_ctx *c = ctx;
	id self = c->self;
	struct btn_data *s = btn_state(self);
	id menu = s->context_menu ? s->context_menu() : nil;
	CGRect bounds;

	if (!MSG(BOOL, self, "isEnabled") || !menu)
		return;
	ensure_task_menu_images_visible(menu);
	mak4_popup_menu_prepare(menu);
	bounds = MSG(CGRect, self, "bounds");
	MSG3(BOOL, menu, "popUpMenuPositioningItem:atLocation:inView:", id,
	     nil, CGPoint, CGPointMake(0, bounds.size.height), id, self);
	c->ok = YES;
}

static void
log_show_menu_exc(id exc, void *ctx)
{
	(void)ctx;
	log_exception(exc, "task accessibilityPerformShowMenu");
}

static BOOL
btn_ax_show_menu(id self, SEL cmd)
{
	struct btn_exc_ctx ctx = { self, cmd, nil, NO, nil };

	if (mak4_try_catch(show_menu_body, &ctx, log_show_menu_exc))
		return NO;
	return ctx.ok;
}

static unsigned long
btn_dock_action(id self, SEL cmd)
{
	unsigned long mask = MOD_COMMAND | MOD_OPTION;

	(void)cmd;
	return (btn_state(self)->press_modifiers & mask) == MOD_COMMAND ?
	               DOCK_ACTION_REVEAL :
	               DOCK_ACTION_OPEN;
}

static void
super_perform_click_body(void *ctx)
{
	struct btn_exc_ctx *c = ctx;
	struct objc_super super = { c->self, objc_getClass("NSButton") };

	((void (*)(struct objc_super *, SEL, id))objc_msgSendSuper)(
		&super, c->cmd, c->arg);
}

static void
btn_perform_click(id self, SEL cmd, id sender)
{
	struct btn_data *s = btn_state(self);
	unsigned long saved = s->press_modifiers;
	struct btn_exc_ctx ctx = { self, cmd, sender, NO, nil };

	s->press_modifiers = 0;
	mak4_try_catch(super_perform_click_body, &ctx, catch_save);
	s->press_modifiers = saved;
	if (ctx.caught)
		MSG(void, MSG(id, ctx.caught, "autorelease"), "raise");
}

static void
ax_press_body(void *ctx)
{
	struct btn_exc_ctx *c = ctx;

	c->ok = MSG2(BOOL, c->self, "sendAction:to:", SEL,
	             MSG(SEL, c->self, "action"), id,
	             MSG(id, c->self, "target"));
}

static BOOL
btn_ax_press(id self, SEL cmd)
{
	struct btn_data *s = btn_state(self);
	unsigned long saved;
	struct btn_exc_ctx ctx = { self, cmd, nil, NO, nil };

	if (!MSG(BOOL, self, "isEnabled"))
		return NO;
	saved = s->press_modifiers;
	s->press_modifiers = 0;
	mak4_try_catch(ax_press_body, &ctx, catch_save);
	s->press_modifiers = saved;
	if (ctx.caught)
		MSG(void, MSG(id, ctx.caught, "autorelease"), "raise");
	return ctx.ok;
}

static Class
init_btn_class(void)
{
	Class type;

	if (btn_class)
		return btn_class;
	if ((type = objc_lookUpClass("MAK4TaskButton"))) {
		btn_offset = ivar_getOffset(
			class_getInstanceVariable(type, "data"));
		btn_class = type;
		return type;
	}
	type = objc_allocateClassPair(objc_getClass("NSButton"),
	                              "MAK4TaskButton", 0);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct btn_data),
	                     "{Mak4TaskButton=}") ||
	    !mak4_class_method(type, "initWithFrame:", (IMP)btn_init_frame,
	                       NULL) ||
	    !mak4_class_method(type, "dealloc", (IMP)btn_dealloc, NULL) ||
	    !mak4_class_method(type, "frameImage", (IMP)btn_frame_image,
	                       "@@:") ||
	    !mak4_class_method(type, "hoverImage", (IMP)btn_hover_image,
	                       "@@:") ||
	    !mak4_class_method(
		    type, "setFrameNormal:hover:key:", (IMP)btn_set_frame_sel,
		    "v@:^{CGImage=}^{CGImage=}^v") ||
	    !mak4_class_method(type, "identity", (IMP)btn_get_identity,
	                       "@@:") ||
	    !mak4_class_method(type, "setIdentity:", (IMP)btn_set_identity,
	                       "v@:@") ||
	    !mak4_class_method(type, "iconImage", (IMP)btn_get_icon_image,
	                       "@@:") ||
	    !mak4_class_method(type, "setIconImage:", (IMP)btn_set_icon_image,
	                       "v@:@") ||
	    !mak4_class_method(type, "iconRect", (IMP)btn_get_icon_rect,
	                       "{CGRect={CGPoint=dd}{CGSize=dd}}@:") ||
	    !mak4_class_method(type, "setIconRect:", (IMP)btn_set_icon_rect,
	                       "v@:{CGRect={CGPoint=dd}{CGSize=dd}}") ||
	    !mak4_class_method(type, "iconBox", (IMP)btn_get_icon_box,
	                       "{CGRect={CGPoint=dd}{CGSize=dd}}@:") ||
	    !mak4_class_method(type, "setIconBox:", (IMP)btn_set_icon_box,
	                       "v@:{CGRect={CGPoint=dd}{CGSize=dd}}") ||
	    !mak4_class_method(type, "badgeText", (IMP)btn_get_badge_text,
	                       "@@:") ||
	    !mak4_class_method(type, "setBadgeText:", (IMP)btn_set_badge_text,
	                       "v@:@") ||
	    !mak4_class_method(type, "scale", (IMP)btn_get_scale, "d@:") ||
	    !mak4_class_method(type, "setScale:", (IMP)btn_set_scale,
	                       "v@:d") ||
	    !mak4_class_method(type, "active", (IMP)btn_get_active, "B@:") ||
	    !mak4_class_method(type, "setActive:", (IMP)btn_set_active,
	                       "v@:B") ||
	    !mak4_class_method(type, "contextMenu", (IMP)btn_get_context_menu,
	                       "@?@:") ||
	    !mak4_class_method(type, "setContextMenu:",
	                       (IMP)btn_set_context_menu, "v@:@?") ||
	    !mak4_class_method(type, "popupEdge", (IMP)btn_get_popup_edge,
	                       "@?@:") ||
	    !mak4_class_method(type, "setPopupEdge:", (IMP)btn_set_popup_edge,
	                       "v@:@?") ||
	    !mak4_class_method(type, "topEdge", (IMP)btn_get_top_edge,
	                       "@?@:") ||
	    !mak4_class_method(type, "setTopEdge:", (IMP)btn_set_top_edge,
	                       "v@:@?") ||
	    !mak4_class_method(type, "updateTrackingAreas",
	                       (IMP)btn_update_tracking_areas, NULL) ||
	    !mak4_class_method(type, "mouseEntered:", (IMP)btn_mouse_entered,
	                       NULL) ||
	    !mak4_class_method(type, "mouseExited:", (IMP)btn_mouse_exited,
	                       NULL) ||
	    !mak4_class_method(type, "isFlipped", (IMP)ret_yes, NULL) ||
	    !mak4_class_method(type, "isOpaque", (IMP)ret_no, NULL) ||
	    !mak4_class_method(type, "wantsUpdateLayer", (IMP)ret_yes, NULL) ||
	    !mak4_class_method(type, "layout", (IMP)btn_layout, NULL) ||
	    !mak4_class_method(type, "updateLayer", (IMP)btn_update_layer,
	                       NULL) ||
	    !mak4_class_method(
		    type, "acceptsFirstMouse:", (IMP)ret_first_mouse, NULL) ||
	    !mak4_class_method(type, "isAccessibilitySelected",
	                       (IMP)btn_ax_selected, "B@:") ||
	    !mak4_class_method(type, "mouseDown:", (IMP)btn_mouse_down,
	                       NULL) ||
	    !mak4_class_method(type, "rightMouseDown:",
	                       (IMP)btn_right_mouse_down, NULL) ||
	    !mak4_class_method(type, "accessibilityPerformShowMenu",
	                       (IMP)btn_ax_show_menu, "B@:") ||
	    !mak4_class_method(type, "dockAction", (IMP)btn_dock_action,
	                       "Q@:") ||
	    !mak4_class_method(type, "performClick:", (IMP)btn_perform_click,
	                       NULL) ||
	    !mak4_class_method(type, "accessibilityPerformPress",
	                       (IMP)btn_ax_press, "B@:")) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	btn_offset = ivar_getOffset(class_getInstanceVariable(type, "data"));
	btn_class = type;
	return type;
}

__attribute__((constructor)) static void
register_task_button_class(void)
{
	if (objc_getClass("NSButton"))
		init_btn_class();
}

/* --- MAK4TaskApplet --- */

static int
is_launcher(id item)
{
	id bid = mak4_get(item, "bundleIdentifier");

	return bid && MSG1(BOOL, bid, "isEqual:", id, STR("com.apple.finder"));
}

static id
applet_init(id self, SEL cmd, id directory, id model)
{
	struct objc_super super = { self, objc_getClass("NSView") };
	struct applet_data *s;

	(void)cmd;
	self = ((id (*)(struct objc_super *, SEL, CGRect))objc_msgSendSuper)(
		&super, sel_registerName("initWithFrame:"),
		CGRectMake(0, 0, 0, 24));
	if (!self)
		return nil;
	MSG1(void, self, "setWantsLayer:", BOOL, YES);
	MSG1(void, self, "setLayerContentsRedrawPolicy:", long,
	     REDRAW_ON_DISPLAY);
	s = applet_state(self);
	s->token = slot_register(self);
	s->badge_colors = mak4_badge_colors(NULL);
	s->theme = mak4_task_art_open(fs_repr(directory));
	assign_copy(&s->assets_directory, directory);
	mak4_assign(&s->model, model);
	s->buttons = MSG(id, CLS("NSMutableDictionary"), "new");
	s->icons = MSG(id, CLS("NSMutableDictionary"), "new");
	mak4_assign(&s->items, MSG(id, CLS("NSArray"), "array"));
	s->top_edge = 1;
	s->popup_edge = NAN;
	MSG1(void, self, "setAccessibilityRole:", id,
	     NSAccessibilityGroupRole);
	MSG1(void, self, "setAccessibilityLabel:", id, STR("Applications"));
	return self;
}

static void
applet_update_layer(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
}

static id
applet_task_buttons(id self, SEL cmd)
{
	id btns = applet_state(self)->task_buttons;

	(void)cmd;
	return btns ? btns : MSG(id, CLS("NSArray"), "array");
}

static id
applet_ax_children(id self, SEL cmd)
{
	return applet_task_buttons(self, cmd);
}

static unsigned long
applet_task_count(id self, SEL cmd)
{
	(void)cmd;
	return applet_state(self)->counts.tasks;
}

static id
applet_get_assets(id self, SEL cmd)
{
	(void)cmd;
	return applet_state(self)->assets_directory;
}

static void
applet_set_assets(id self, SEL cmd, id directory)
{
	struct applet_data *s = applet_state(self);
	struct mak4_task_art *theme;

	(void)cmd;
	if (s->assets_directory &&
	    MSG1(BOOL, s->assets_directory, "isEqual:", id, directory))
		return;
	theme = mak4_task_art_open(fs_repr(directory));
	assign_copy(&s->assets_directory, directory);
	mak4_task_art_close(s->theme);
	s->theme = theme;
	++s->theme_revision;
	MSG(void, self, "invalidateIntrinsicContentSize");
	MSG1(void, self, "setNeedsLayout:", BOOL, YES);
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static int
applet_item_active(struct applet_data *s, id item)
{
	id pids;

	if (s->active_pid) {
		pids = mak4_get(item, "pids");
		return MSG(int, s->active_pid, "intValue") > 0 && pids &&
		       MSG1(BOOL, pids, "containsObject:", id, s->active_pid);
	}
	return mak4_flag(mak4_get(item, "active"));
}

static id
applet_get_active_pid(id self, SEL cmd)
{
	(void)cmd;
	return applet_state(self)->active_pid;
}

static void
applet_set_active_pid(id self, SEL cmd, id pid)
{
	struct applet_data *s = applet_state(self);
	unsigned long i, n;
	id item, key, btn;

	(void)cmd;
	if (s->active_pid == pid ||
	    (s->active_pid && MSG1(BOOL, s->active_pid, "isEqual:", id, pid)))
		return;
	assign_copy(&s->active_pid, pid);
	n = mak4_count(s->items);
	for (i = 0; i < n; i++) {
		item = mak4_at(s->items, i);
		key = mak4_get(item, "id");
		btn = key ? MSG1(id, s->buttons, "objectForKey:", id, key) :
		            nil;
		if (btn)
			btn_state(btn)->active = applet_item_active(s, item);
	}
	MSG1(void, self, "setNeedsLayout:", BOOL, YES);
}

static id
applet_button_for_identity(id self, id identity)
{
	struct applet_data *s = applet_state(self);
	id button = MSG1(id, s->buttons, "objectForKey:", id, identity);
	Class cls;
	uint64_t app_tok, btn_tok;

	if (button)
		return button;
	cls = init_btn_class();
	if (!cls)
		return nil;
	button = MSG1(id, MSG(id, (id)cls, "alloc"), "initWithFrame:", CGRect,
	              CGRectZero);
	btn_set_identity(button, NULL, identity);
	MSG1(void, button, "setTarget:", id, self);
	MSG1(void, button, "setAction:", SEL, sel_registerName("openTask:"));
	app_tok = s->token;
	btn_tok = btn_state(button)->token;
	btn_set_context_menu(button, NULL, ^id {
	  id o = slot_get(app_tok);
	  id b = slot_get(btn_tok);
	  struct applet_data *as;
	  id win, scr, desc, num, ident;
	  uint32_t did = 0;

	  if (!o || !b)
		  return nil;
	  as = applet_state(o);
	  ident = btn_state(b)->identity;
	  win = MSG(id, o, "window");
	  scr = win ? MSG(id, win, "screen") : nil;
	  desc = scr ? MSG(id, scr, "deviceDescription") : nil;
	  num = mak4_get(desc, "NSScreenNumber");
	  if (num)
		  did = MSG(unsigned int, num, "unsignedIntValue");
	  if (did && as->model &&
	      MSG1(BOOL, as->model, "respondsToSelector:", SEL,
		   sel_registerName("contextMenuForItem:displayID:")))
		  return MSG2(id, as->model,
			      "contextMenuForItem:displayID:", id, ident,
			      uint32_t, did);
	  return as->model ? MSG1(id, as->model, "contextMenuForItem:", id,
		                  ident) :
		             nil;
	});
	btn_set_popup_edge(button, NULL, ^CGFloat {
	  id o = slot_get(app_tok);

	  return o ? applet_state(o)->popup_edge : NAN;
	});
	btn_set_top_edge(button, NULL, ^BOOL {
	  id o = slot_get(app_tok);

	  return o && applet_state(o)->top_edge;
	});
	MSG2(void, s->buttons, "setObject:forKey:", id, button, id, identity);
	MSG1(void, self, "addSubview:", id, button);
	CFRelease(button);
	return button;
}

static id
applet_get_items(id self, SEL cmd)
{
	(void)cmd;
	return applet_state(self)->items;
}

static void
applet_set_items(id self, SEL cmd, id items)
{
	struct applet_data *s = applet_state(self);
	id keep, keys, item, role, identity, btn, icon, label, removed;
	unsigned long i, n;

	(void)cmd;
	if (s->items && MSG1(BOOL, s->items, "isEqual:", id, items))
		return;
	assign_copy(&s->items, items);
	s->counts = mak4_task_count_items(s->items);
	keep = MSG(id, CLS("NSMutableSet"), "new");
	n = mak4_count(s->items);
	for (i = 0; i < n; i++) {
		item = mak4_at(s->items, i);
		role = mak4_get(item, "role");
		if (role && MSG1(BOOL, role, "isEqual:", id, STR("spacer")))
			continue;
		identity = mak4_get(item, "id");
		MSG1(void, keep, "addObject:", id, identity);
		btn = applet_button_for_identity(self, identity);
		btn_set_badge_text(btn, NULL, mak4_get(item, "badge"));
		btn_set_badge_colors(btn, s->badge_colors);
		btn_state(btn)->active = applet_item_active(s, item);
		label = mak4_get(item, "label");
		MSG1(void, btn, "setAccessibilityLabel:", id, label);
		MSG1(void, btn, "setToolTip:", id, label);
		icon = is_launcher(item) ? s->finder_icon : nil;
		if (!icon &&
		    !(icon = MSG1(id, s->icons, "objectForKey:", id,
		                  identity)) &&
		    (icon = shared_file_icon(mak4_get(item, "url"))))
			MSG2(void, s->icons, "setObject:forKey:", id, icon, id,
			     identity);
		btn_set_icon_image(btn, NULL, icon);
	}
	keys = MSG(id, MSG(id, s->buttons, "allKeys"), "copy");
	n = mak4_count(keys);
	for (i = 0; i < n; i++) {
		identity = mak4_at(keys, i);
		if (MSG1(BOOL, keep, "containsObject:", id, identity))
			continue;
		removed = MSG1(id, s->buttons, "objectForKey:", id, identity);
		MSG1(void, removed, "setEnabled:", BOOL, NO);
		MSG1(void, removed, "setTarget:", id, nil);
		MSG1(void, removed, "setAction:", SEL, NULL);
		MSG(void, removed, "removeFromSuperview");
		MSG1(void, s->buttons, "removeObjectForKey:", id, identity);
		MSG1(void, s->icons, "removeObjectForKey:", id, identity);
	}
	CFRelease(keys);
	CFRelease(keep);
	mak4_assign(&s->task_buttons,
	            mak4_task_button_array(s->items, s->buttons));
	MSG(void, self, "invalidateIntrinsicContentSize");
	MSG1(void, self, "setNeedsLayout:", BOOL, YES);
}

static id
applet_get_finder_icon(id self, SEL cmd)
{
	(void)cmd;
	return applet_state(self)->finder_icon;
}

static void
applet_set_finder_icon(id self, SEL cmd, id icon)
{
	struct applet_data *s = applet_state(self);
	unsigned long i, n;
	id item, key, btn, use;

	(void)cmd;
	mak4_assign(&s->finder_icon, icon);
	n = mak4_count(s->items);
	for (i = 0; i < n; i++) {
		item = mak4_at(s->items, i);
		if (!is_launcher(item))
			continue;
		key = mak4_get(item, "id");
		btn = key ? MSG1(id, s->buttons, "objectForKey:", id, key) :
		            nil;
		if (btn) {
			use = icon ? icon :
			             MSG1(id, s->icons, "objectForKey:", id,
			                  key);
			btn_set_icon_image(btn, NULL, use);
		}
	}
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static id
applet_get_colors_file(id self, SEL cmd)
{
	(void)cmd;
	return applet_state(self)->colors_file;
}

static void
applet_set_colors_file(id self, SEL cmd, id path)
{
	struct applet_data *s = applet_state(self);
	id vals, b;
	unsigned long i, n;

	(void)cmd;
	assign_copy(&s->colors_file, path);
	s->badge_colors = mak4_badge_colors(fs_repr(path));
	vals = MSG(id, s->buttons, "allValues");
	n = mak4_count(vals);
	for (i = 0; i < n; i++) {
		b = mak4_at(vals, i);
		btn_set_badge_colors(b, s->badge_colors);
		MSG1(void, b, "setNeedsDisplay:", BOOL, YES);
	}
}

static CGFloat
applet_get_scale(id self, SEL cmd)
{
	(void)cmd;
	return applet_state(self)->rendering_scale;
}

static void
applet_set_scale(id self, SEL cmd, CGFloat scale)
{
	struct applet_data *s = applet_state(self);

	(void)cmd;
	if (scale != 0 && scale != 1 && scale != 2) {
		fprintf(stderr, "Panel: invalid task applet scale %g\n",
		        (double)scale);
		return;
	}
	if (s->rendering_scale != scale) {
		s->rendering_scale = scale;
		MSG1(void, self, "setNeedsLayout:", BOOL, YES);
	}
}

static BOOL
applet_get_top_edge(id self, SEL cmd)
{
	(void)cmd;
	return applet_state(self)->top_edge != 0;
}

static void
applet_set_top_edge(id self, SEL cmd, BOOL top)
{
	struct applet_data *s = applet_state(self);

	(void)cmd;
	if (s->top_edge == (top != 0))
		return;
	s->top_edge = top != 0;
	MSG(void, self, "invalidateIntrinsicContentSize");
	MSG1(void, self, "setNeedsLayout:", BOOL, YES);
}

static CGFloat
applet_get_launcher_inset(id self, SEL cmd)
{
	(void)cmd;
	return applet_state(self)->launcher_inset;
}

static void
applet_set_launcher_inset(id self, SEL cmd, CGFloat inset)
{
	struct applet_data *s = applet_state(self);

	(void)cmd;
	if (s->launcher_inset == inset)
		return;
	s->launcher_inset = inset;
	MSG(void, self, "invalidateIntrinsicContentSize");
	MSG1(void, self, "setNeedsLayout:", BOOL, YES);
}

static CGFloat
applet_get_popup_edge(id self, SEL cmd)
{
	(void)cmd;
	return applet_state(self)->popup_edge;
}

static void
applet_set_popup_edge(id self, SEL cmd, CGFloat edge)
{
	(void)cmd;
	applet_state(self)->popup_edge = edge;
}

static void (^applet_get_activate(id self, SEL cmd))(id)
{
	(void)cmd;
	return applet_state(self)->activate_item;
}

static void
applet_set_activate(id self, SEL cmd, void (^block)(id))
{
	(void)cmd;
	assign_block(&applet_state(self)->activate_item, block);
}

static void (^applet_get_failed(id self, SEL cmd))(id)
{
	(void)cmd;
	return applet_state(self)->activation_failed;
}

static void
applet_set_failed(id self, SEL cmd, void (^block)(id))
{
	(void)cmd;
	assign_block(&applet_state(self)->activation_failed, block);
}

static double
applet_launcher_space(id self)
{
	struct applet_data *s = applet_state(self);
	double height, slot, mw;
	struct mak4_task_insets insets;

	if (!s->counts.launcher)
		return 0.0;
	height = MSG(CGRect, self, "bounds").size.height;
	slot = mak4_task_launcher_width(height, s->launcher_inset);
	if (s->theme) {
		insets = mak4_task_art_margins(s->theme, s->top_edge);
		mw = mak4_task_maximum_width(height, insets);
		slot = fmax(slot,
		            mak4_task_icon_box(mw, height, mw, insets).width);
	}
	return slot + MAK4_TASK_APPLET_SPACING;
}

static CGSize
applet_intrinsic_size(id self, SEL cmd)
{
	struct applet_data *s = applet_state(self);
	struct mak4_task_insets m;
	double height = MSG(CGRect, self, "bounds").size.height;

	(void)cmd;
	if (!s->theme)
		return CGSizeMake(0, height);
	m = mak4_task_art_margins(s->theme, s->top_edge);
	return CGSizeMake(applet_launcher_space(self) +
	                          mak4_task_maximum_width(height, m) *
	                                  (double)s->counts.tasks,
	                  height);
}

static CGFloat
applet_min_content_width(id self, SEL cmd)
{
	struct applet_data *s = applet_state(self);
	struct mak4_task_insets m;
	double height = MSG(CGRect, self, "bounds").size.height;

	(void)cmd;
	if (!s->theme || height <= 0)
		return 0.0;
	m = mak4_task_art_margins(s->theme, s->top_edge);
	return applet_launcher_space(self) +
	       mak4_task_minimum_width(height, m) * (double)s->counts.tasks;
}

static void
applet_set_frame_size(id self, SEL cmd, CGSize size)
{
	struct objc_super super = { self, objc_getClass("NSView") };

	((void (*)(struct objc_super *, SEL, CGSize))objc_msgSendSuper)(
		&super, cmd, size);
	MSG(void, self, "invalidateIntrinsicContentSize");
	MSG1(void, self, "setNeedsLayout:", BOOL, YES);
}

static void
applet_backing_changed(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSView") };

	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
	MSG1(void, self, "setNeedsLayout:", BOOL, YES);
}

static void
applet_layout(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSView") };
	struct applet_data *s = applet_state(self);
	struct mak4_task_insets m;
	CGRect bounds;
	double height, width, x, lspace, scale, slot_w, offset;
	struct mak4_task_icon icon;
	struct mak4_task_rect box;
	id win, scr, item, key, btn;
	unsigned long i, n;
	int launcher;

	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
	if (!s->theme)
		return;
	bounds = MSG(CGRect, self, "bounds");
	height = bounds.size.height;
	if (height <= 0)
		return;
	m = mak4_task_art_margins(s->theme, s->top_edge);
	width = mak4_task_maximum_width(height, m);
	x = 0.0;
	lspace = applet_launcher_space(self);
	if (s->counts.tasks)
		width = fmin(width, fmax(0.0, bounds.size.width - lspace) /
		                            (double)s->counts.tasks);
	scale = s->rendering_scale;
	if (scale == 0) {
		win = MSG(id, self, "window");
		scale = win ? MSG(CGFloat, win, "backingScaleFactor") : 0;
	}
	if (scale == 0) {
		scr = MSG(id, CLS("NSScreen"), "mainScreen");
		scale = scr ? MSG(CGFloat, scr, "backingScaleFactor") : 0;
	}
	if (scale != 1 && scale != 2)
		scale = 2.0;
	icon = mak4_task_icon(width, height, width, m, scale);
	box = mak4_task_icon_box(width, height, width, m);
	n = mak4_count(s->items);
	for (i = 0; i < n; i++) {
		item = mak4_at(s->items, i);
		key = mak4_get(item, "id");
		btn = key ? MSG1(id, s->buttons, "objectForKey:", id, key) :
		            nil;
		launcher = is_launcher(item);
		slot_w = launcher ? lspace - MAK4_TASK_APPLET_SPACING : width;
		offset = launcher ? (slot_w - width) / 2.0 : 0.0;
		if (btn) {
			struct btn_data *bs = btn_state(btn);
			unsigned state =
				launcher ?
					UINT_MAX :
					(bs->active ?
					         MAK4_TASK_FOCUS :
					         (mak4_flag(mak4_get(
							  item, "running")) ?
					                  MAK4_TASK_NORMAL :
					                  MAK4_TASK_LAUNCHER));
			struct mak4_task_frame_key fkey = { s->theme_revision,
			                                    state,
			                                    s->top_edge,
			                                    slot_w,
			                                    height,
			                                    scale };

			MSG1(void, btn, "setFrame:", CGRect,
			     CGRectMake(x, 0, slot_w, height));
			if (!mak4_task_frames_match(&bs->frames, &fkey)) {
				CGImageRef normal =
					launcher ?
						NULL :
						mak4_task_art_image(
							s->theme, s->top_edge,
							state, 0, slot_w,
							height, scale);
				CGImageRef hover =
					launcher ?
						NULL :
						mak4_task_art_image(
							s->theme, s->top_edge,
							state, 1, slot_w,
							height, scale);

				btn_set_frames(btn, normal, hover, &fkey);
				release_image(&normal);
				release_image(&hover);
			}
			btn_set_icon_box(btn, NULL,
			                 CGRectMake(box.x + offset, box.y,
			                            box.width, box.height));
			btn_set_scale(btn, NULL, scale);
			btn_set_icon_rect(btn, NULL,
			                  CGRectMake(icon.x + offset, icon.y,
			                             icon.size, icon.size));
		}
		x += launcher ? lspace : width;
	}
}

static void
applet_open_task(id self, SEL cmd, id button)
{
	struct applet_data *s = applet_state(self);
	id ident = btn_state(button)->identity;
	unsigned long action;
	uint64_t tok;

	(void)cmd;
	if (!ident ||
	    MSG1(id, s->buttons, "objectForKey:", id, ident) != button)
		return;
	action = btn_dock_action(button, NULL);
	if (action == DOCK_ACTION_OPEN && s->activate_item) {
		void (^cb)(id) = Block_copy(s->activate_item);

		cb(ident);
		Block_release(cb);
		return;
	}
	tok = s->token;
	if (s->model) {
		MSG3(void, s->model,
		     "performAction:item:completion:", unsigned long, action,
		     id, ident, void (^)(id), ^(id err) {
		       id o = slot_get(tok);
		       void (^failed)(id);

		       if (err && o &&
			   (failed = applet_state(o)->activation_failed))
			       failed(err);
		     });
	}
}

struct sub_ctx {
	id owner;
	id items;
};

static void
sub_apply_body(void *ctx)
{
	struct sub_ctx *c = ctx;

	applet_set_items(c->owner, NULL, c->items);
}

static void
log_items_exc(id exc, void *ctx)
{
	(void)ctx;
	log_exception(exc, "task applet items");
}

static void
applet_start(id self, SEL cmd)
{
	struct applet_data *s = applet_state(self);
	uint64_t tok;
	id sub;

	(void)cmd;
	if (s->subscription || !s->model)
		return;
	tok = s->token;
	sub = MSG1(id, s->model, "subscribe:", void (^)(id, unsigned long),
	           ^(id items, unsigned long rev) {
		     id o = slot_get(tok);
		     struct sub_ctx ctx;

		     (void)rev;
		     if (!o)
			     return;
		     ctx.owner = o;
		     ctx.items = items;
		     mak4_try_catch(sub_apply_body, &ctx, log_items_exc);
		   });
	mak4_assign(&s->subscription, sub);
}

static void
applet_stop(id self, SEL cmd)
{
	struct applet_data *s = applet_state(self);

	(void)cmd;
	if (s->subscription) {
		if (s->model)
			MSG1(void, s->model, "unsubscribe:", id,
			     s->subscription);
		mak4_assign(&s->subscription, nil);
	}
}

static void
applet_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSView") };
	struct applet_data *s = applet_state(self);
	id vals, b;
	unsigned long i, n;

	slot_clear(s->token);
	s->token = 0;
	mak4_task_art_close(s->theme);
	s->theme = NULL;
	if (s->subscription && s->model)
		MSG1(void, s->model, "unsubscribe:", id, s->subscription);
	mak4_assign(&s->subscription, nil);
	vals = s->buttons ? MSG(id, s->buttons, "allValues") : nil;
	n = mak4_count(vals);
	for (i = 0; i < n; i++) {
		b = mak4_at(vals, i);
		MSG1(void, b, "setEnabled:", BOOL, NO);
		MSG1(void, b, "setTarget:", id, nil);
		MSG1(void, b, "setAction:", SEL, NULL);
	}
	mak4_assign(&s->model, nil);
	mak4_assign(&s->buttons, nil);
	mak4_assign(&s->icons, nil);
	mak4_assign(&s->task_buttons, nil);
	mak4_assign(&s->assets_directory, nil);
	mak4_assign(&s->colors_file, nil);
	mak4_assign(&s->items, nil);
	mak4_assign(&s->active_pid, nil);
	mak4_assign(&s->finder_icon, nil);
	assign_block(&s->activate_item, NULL);
	assign_block(&s->activation_failed, NULL);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static Class
init_applet_class(void *stub, uintptr_t arg)
{
	Class type;

	(void)stub;
	(void)arg;
	if (applet_class)
		return applet_class;
	if ((type = objc_lookUpClass("MAK4TaskApplet"))) {
		applet_offset = ivar_getOffset(
			class_getInstanceVariable(type, "data"));
		applet_class = type;
		return type;
	}
	type = objc_allocateClassPair(objc_getClass("NSView"),
	                              "MAK4TaskApplet", 0);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct applet_data),
	                     "{Mak4TaskApplet=}") ||
	    !mak4_class_method(type, "initWithAssets:model:", (IMP)applet_init,
	                       "@@:@@") ||
	    !mak4_class_method(type, "dealloc", (IMP)applet_dealloc, NULL) ||
	    !mak4_class_method(type, "isOpaque", (IMP)ret_no, NULL) ||
	    !mak4_class_method(type, "wantsUpdateLayer", (IMP)ret_yes, NULL) ||
	    !mak4_class_method(type, "updateLayer", (IMP)applet_update_layer,
	                       NULL) ||
	    !mak4_class_method(type, "accessibilityChildren",
	                       (IMP)applet_ax_children, "@@:") ||
	    !mak4_class_method(type, "taskButtons", (IMP)applet_task_buttons,
	                       "@@:") ||
	    !mak4_class_method(type, "taskCount", (IMP)applet_task_count,
	                       "Q@:") ||
	    !mak4_class_method(type, "assetsDirectory", (IMP)applet_get_assets,
	                       "@@:") ||
	    !mak4_class_method(type, "setAssetsDirectory:",
	                       (IMP)applet_set_assets, "v@:@") ||
	    !mak4_class_method(type, "activePID", (IMP)applet_get_active_pid,
	                       "@@:") ||
	    !mak4_class_method(type, "setActivePID:",
	                       (IMP)applet_set_active_pid, "v@:@") ||
	    !mak4_class_method(type, "items", (IMP)applet_get_items, "@@:") ||
	    !mak4_class_method(type, "setItems:", (IMP)applet_set_items,
	                       "v@:@") ||
	    !mak4_class_method(type, "finderIcon", (IMP)applet_get_finder_icon,
	                       "@@:") ||
	    !mak4_class_method(type, "setFinderIcon:",
	                       (IMP)applet_set_finder_icon, "v@:@") ||
	    !mak4_class_method(type, "colorsFile", (IMP)applet_get_colors_file,
	                       "@@:") ||
	    !mak4_class_method(type, "setColorsFile:",
	                       (IMP)applet_set_colors_file, "v@:@") ||
	    !mak4_class_method(type, "renderingScale", (IMP)applet_get_scale,
	                       "d@:") ||
	    !mak4_class_method(type, "setRenderingScale:",
	                       (IMP)applet_set_scale, "v@:d") ||
	    !mak4_class_method(type, "topEdge", (IMP)applet_get_top_edge,
	                       "B@:") ||
	    !mak4_class_method(type, "setTopEdge:", (IMP)applet_set_top_edge,
	                       "v@:B") ||
	    !mak4_class_method(type, "launcherInset",
	                       (IMP)applet_get_launcher_inset, "d@:") ||
	    !mak4_class_method(type, "setLauncherInset:",
	                       (IMP)applet_set_launcher_inset, "v@:d") ||
	    !mak4_class_method(type, "popupEdge", (IMP)applet_get_popup_edge,
	                       "d@:") ||
	    !mak4_class_method(type, "setPopupEdge:",
	                       (IMP)applet_set_popup_edge, "v@:d") ||
	    !mak4_class_method(type, "activateItem", (IMP)applet_get_activate,
	                       "@?@:") ||
	    !mak4_class_method(type, "setActivateItem:",
	                       (IMP)applet_set_activate, "v@:@?") ||
	    !mak4_class_method(type, "activationFailed",
	                       (IMP)applet_get_failed, "@?@:") ||
	    !mak4_class_method(type, "setActivationFailed:",
	                       (IMP)applet_set_failed, "v@:@?") ||
	    !mak4_class_method(type, "intrinsicContentSize",
	                       (IMP)applet_intrinsic_size, NULL) ||
	    !mak4_class_method(type, "minimumContentWidth",
	                       (IMP)applet_min_content_width, "d@:") ||
	    !mak4_class_method(
		    type, "setFrameSize:", (IMP)applet_set_frame_size, NULL) ||
	    !mak4_class_method(type, "viewDidChangeBackingProperties",
	                       (IMP)applet_backing_changed, NULL) ||
	    !mak4_class_method(type, "layout", (IMP)applet_layout, NULL) ||
	    !mak4_class_method(type, "openTask:", (IMP)applet_open_task,
	                       "v@:@") ||
	    !mak4_class_method(type, "start", (IMP)applet_start, "v@:") ||
	    !mak4_class_method(type, "stop", (IMP)applet_stop, "v@:")) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	applet_offset =
		ivar_getOffset(class_getInstanceVariable(type, "data"));
	applet_class = type;
	return type;
}

Class
mak4_task_button_class(void)
{
	return init_btn_class();
}

Class
mak4_task_applet_class(void)
{
	return init_applet_class(NULL, 0);
}

const struct objc_class_stub mak4_task_applet_stub __asm(
	"_OBJC_CLASS_$_MAK4TaskApplet") = { 1, init_applet_class };

__attribute__((constructor)) static void
register_task_applet_class(void)
{
	if (objc_getClass("NSView"))
		init_applet_class(NULL, 0);
}
