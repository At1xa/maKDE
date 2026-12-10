#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../asset-path.h"
#include "../dock/frame.h"
#include "../menubar/panel-geometry.h"
#include "../menubar/panel-image.h"
#include "../objc-hook.h"
#include "../objc.h"
/* spaces.h requires objc.h; clock-renderer.h requires clock-line.h. */
#include "../menubar/spaces.h"
#include "../menubar/surface.h"
#include "clock-line.h"
#include "clock-renderer.h"
#include "dock-items.h"
#include "presentation-cache.h"
#include "preview-metrics.h"
#include "preview.h"
#include "row-geometry.h"
#include "task-applet.h"

/* AppKit / QuartzCore constants. */
enum {
	REDRAW_ON_DISPLAY = 1,
	ACT_POLICY_PROHIBITED = 2,
	EV_APP_DEFINED = 15,
	STYLE_BORDERLESS = 0,
	STYLE_NONACTIVATING = 1UL << 7,
	BACKING_BUFFERED = 2,
	LEVEL_FLOATING = 3,
	COLL_MOVE_ACTIVE = 1UL << 1,
	COLL_STATIONARY = 1UL << 4,
	COLL_IGNORES_CYCLE = 1UL << 6,
	COLL_FULLSCREEN_AUX = 1UL << 8
};

extern id NSApp, NSAccessibilityGroupRole, NSAccessibilityStaticTextRole;
extern id NSInvalidArgumentException;
extern id NSCurrentLocaleDidChangeNotification;
extern id NSSystemTimeZoneDidChangeNotification;
extern id NSSystemClockDidChangeNotification;
extern id NSWorkspaceDidWakeNotification;
extern id NSApplicationDidChangeScreenParametersNotification;
extern id NSRunLoopCommonModes;
extern const id kCAGravityResize;

struct pv_slot {
	uint64_t gen;
	id obj;
};

struct clock_view_data {
	struct mak4_clock_renderer *renderer;
	CGFloat rendering_scale;
	unsigned long style_generation;
	CGImageRef cached_image;
	id cached_time;
	id cached_date;
	CGSize cached_size;
	CGFloat cached_scale;
	CGFloat cached_content_height;
	CGFloat cached_content_bottom;
	unsigned long cached_generation;
};

struct preview_data {
	uint64_t token;
	id model;
	id tasks;
	id assets;
	id default_panel_assets;
	id default_task_assets;
	id last_image_error;
	struct mak4_panel_insets margins;
	struct mak4_clock_renderer clock;
	id clock_view;
	CGImageRef background;
	id background_layer;
	CGSize background_size;
	CGRect background_rect;
	CGFloat background_scale;
	CGFloat clock_end;
	CGFloat menu_start;
	CGFloat menu_end;
	CGFloat status_start;
	CGFloat status_width;
	CGFloat tray_right;
	CGFloat rendering_scale;
	int draws_chrome;
	int draws_background;
	id surface_configuration;
	void (^tray_changed)(void);
	id clock_element;
	struct mak4_clock_label clock_label;
	struct mak4_preview_metrics metrics;
	struct mak4_preview_clock clock_paint;
	struct mak4_row_cache row;
	id subscription;
	id wake_observer;
	id observers;
	id minute;
	unsigned long clock_generation;
	int clock_dirty;
	int content_fits;
	int clock_fits;
	int started;
};

struct objc_class_stub {
	uintptr_t isa;
	Class (*__ptrauth(ptrauth_key_function_pointer, 1, 0xc671)
	               initializer)(void *, uintptr_t);
};

static Class clock_view_class;
static ptrdiff_t clock_view_offset;
static Class preview_class;
static ptrdiff_t preview_offset;
static struct pv_slot *pv_slots;
static size_t pv_slot_cap;
static uint64_t pv_next_gen;

static struct clock_view_data *
clock_state(id self)
{
	return (struct clock_view_data *)((char *)self + clock_view_offset);
}

static struct preview_data *
pv_state(id self)
{
	return (struct preview_data *)((char *)self + preview_offset);
}

static uint64_t
pv_token_register(id obj)
{
	size_t i, cap;
	struct pv_slot *grown;

	for (i = 0; i < pv_slot_cap; i++) {
		if (!pv_slots[i].obj) {
			pv_slots[i].gen = ++pv_next_gen;
			pv_slots[i].obj = obj;
			return pv_slots[i].gen;
		}
	}
	cap = pv_slot_cap ? pv_slot_cap * 2 : 16;
	grown = realloc(pv_slots, cap * sizeof(*grown));
	if (!grown)
		return 0;
	for (i = pv_slot_cap; i < cap; i++) {
		grown[i].gen = 0;
		grown[i].obj = nil;
	}
	pv_slots = grown;
	i = pv_slot_cap;
	pv_slot_cap = cap;
	pv_slots[i].gen = ++pv_next_gen;
	pv_slots[i].obj = obj;
	return pv_slots[i].gen;
}

static void
pv_token_clear(uint64_t token)
{
	size_t i;

	if (!token)
		return;
	for (i = 0; i < pv_slot_cap; i++) {
		if (pv_slots[i].gen == token) {
			pv_slots[i].gen = 0;
			pv_slots[i].obj = nil;
			return;
		}
	}
}

static id
pv_token_get(uint64_t token)
{
	size_t i;

	if (!token)
		return nil;
	for (i = 0; i < pv_slot_cap; i++) {
		if (pv_slots[i].gen == token)
			return pv_slots[i].obj;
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
release_cg_image(CGImageRef *image)
{
	if (*image) {
		CGImageRelease(*image);
		*image = NULL;
	}
}

static id
no_preview_layer_actions(void)
{
	static id actions;
	static const char *const keys[] = { "contents",       "contentsScale",
	                                    "frame",          "bounds",
	                                    "position",       "hidden",
	                                    "backgroundColor" };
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

/* --- MAK4PanelClockView --- */

static id
cv_init_frame(id self, SEL cmd, CGRect frame)
{
	struct objc_super super = { self, objc_getClass("NSView") };

	self = ((id (*)(struct objc_super *, SEL, CGRect))objc_msgSendSuper)(
		&super, cmd, frame);
	if (self) {
		MSG1(void, self, "setWantsLayer:", BOOL, YES);
		MSG1(void, self, "setLayerContentsRedrawPolicy:", long,
		     REDRAW_ON_DISPLAY);
	}
	return self;
}

static void
cv_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSView") };
	struct clock_view_data *s = clock_state(self);

	release_cg_image(&s->cached_image);
	mak4_assign(&s->cached_time, nil);
	mak4_assign(&s->cached_date, nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static id
cv_hit_test(id self, SEL cmd, CGPoint point)
{
	(void)self;
	(void)cmd;
	(void)point;
	return nil;
}

static BOOL
ret_no(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return NO;
}

static BOOL
ret_yes(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return YES;
}

static void
cv_set_frame_size(id self, SEL cmd, CGSize size)
{
	struct objc_super super = { self, objc_getClass("NSView") };

	((void (*)(struct objc_super *, SEL, CGSize))objc_msgSendSuper)(
		&super, cmd, size);
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static void
cv_backing_changed(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSView") };

	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static void
cv_update_layer(id self, SEL cmd)
{
	struct clock_view_data *s = clock_state(self);
	id layer = MSG(id, self, "layer"), win, scr, time_str, date_str;
	CGRect bounds;
	CGFloat scale;
	int same;
	size_t pw, ph;
	CGContextRef ctx;

	(void)cmd;
	if (!layer)
		return;
	bounds = MSG(CGRect, self, "bounds");
	if (!s->renderer || !s->renderer->enabled || bounds.size.width <= 0 ||
	    bounds.size.height <= 0) {
		release_cg_image(&s->cached_image);
		mak4_assign(&s->cached_time, nil);
		mak4_assign(&s->cached_date, nil);
		MSG(void, CLS("CATransaction"), "begin");
		MSG1(void, CLS("CATransaction"), "setDisableActions:", BOOL,
		     YES);
		MSG1(void, layer, "setContents:", id, nil);
		MSG(void, CLS("CATransaction"), "commit");
		return;
	}
	scale = s->rendering_scale;
	if (scale <= 0) {
		win = MSG(id, self, "window");
		scale = win ? MSG(CGFloat, win, "backingScaleFactor") : 0;
	}
	if (scale <= 0) {
		scr = MSG(id, CLS("NSScreen"), "mainScreen");
		scale = scr ? MSG(CGFloat, scr, "backingScaleFactor") : 0;
	}
	if (scale <= 0)
		scale = 2.0;
	time_str = s->renderer->timeText ? (id)s->renderer->timeText : STR("");
	date_str = s->renderer->dateText ? (id)s->renderer->dateText : STR("");
	same = s->cached_image != NULL &&
	       CGSizeEqualToSize(s->cached_size, bounds.size) &&
	       s->cached_scale == scale &&
	       s->cached_generation == s->style_generation &&
	       s->cached_content_height == s->renderer->contentHeight &&
	       s->cached_content_bottom == s->renderer->contentBottom &&
	       s->cached_time &&
	       MSG1(BOOL, s->cached_time, "isEqual:", id, time_str) &&
	       s->cached_date &&
	       MSG1(BOOL, s->cached_date, "isEqual:", id, date_str);
	if (!same) {
		pw = (size_t)ceil(bounds.size.width * scale);
		ph = (size_t)ceil(bounds.size.height * scale);
		release_cg_image(&s->cached_image);
		if (pw && ph && (ctx = mak4_frame_context(pw, ph))) {
			CGContextScaleCTM(ctx, scale, scale);
			mak4_clock_draw(s->renderer, ctx, bounds, bounds, 0);
			s->cached_image = CGBitmapContextCreateImage(ctx);
			CGContextRelease(ctx);
		}
		assign_copy(&s->cached_time, time_str);
		assign_copy(&s->cached_date, date_str);
		s->cached_size = bounds.size;
		s->cached_scale = scale;
		s->cached_content_height = s->renderer->contentHeight;
		s->cached_content_bottom = s->renderer->contentBottom;
		s->cached_generation = s->style_generation;
	}
	MSG(void, CLS("CATransaction"), "begin");
	MSG1(void, CLS("CATransaction"), "setDisableActions:", BOOL, YES);
	MSG1(void, layer, "setActions:", id, no_preview_layer_actions());
	MSG1(void, layer, "setContents:", id, (id)s->cached_image);
	MSG1(void, layer, "setContentsScale:", CGFloat, scale);
	MSG1(void, layer, "setContentsGravity:", id, kCAGravityResize);
	MSG(void, CLS("CATransaction"), "commit");
}

static Class
init_clock_view_class(void)
{
	Class type;

	if (clock_view_class)
		return clock_view_class;
	if ((type = objc_lookUpClass("MAK4PanelClockView"))) {
		clock_view_offset = ivar_getOffset(
			class_getInstanceVariable(type, "data"));
		clock_view_class = type;
		return type;
	}
	type = objc_allocateClassPair(objc_getClass("NSView"),
	                              "MAK4PanelClockView", 0);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct clock_view_data),
	                     "{Mak4PanelClockView=}") ||
	    !mak4_class_method(type, "initWithFrame:", (IMP)cv_init_frame,
	                       NULL) ||
	    !mak4_class_method(type, "dealloc", (IMP)cv_dealloc, NULL) ||
	    !mak4_class_method(type, "hitTest:", (IMP)cv_hit_test, NULL) ||
	    !mak4_class_method(type, "isAccessibilityElement", (IMP)ret_no,
	                       NULL) ||
	    !mak4_class_method(type, "isOpaque", (IMP)ret_no, NULL) ||
	    !mak4_class_method(type, "wantsUpdateLayer", (IMP)ret_yes, NULL) ||
	    !mak4_class_method(type, "setFrameSize:", (IMP)cv_set_frame_size,
	                       NULL) ||
	    !mak4_class_method(type, "viewDidChangeBackingProperties",
	                       (IMP)cv_backing_changed, NULL) ||
	    !mak4_class_method(type, "updateLayer", (IMP)cv_update_layer,
	                       NULL)) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	clock_view_offset =
		ivar_getOffset(class_getInstanceVariable(type, "data"));
	clock_view_class = type;
	return type;
}

__attribute__((constructor)) static void
register_clock_view_class(void)
{
	if (objc_getClass("NSView"))
		init_clock_view_class();
}

/* --- MAK4PanelPreview helpers --- */

static void
panel_require(int condition, const char *reason)
{
	if (!condition)
		mak4_raise(NSInvalidArgumentException,
		           reason ? reason : "Panel error");
}

static void
panel_checked_margins(const char *directory, const char *location,
                      double out[4])
{
	char error[1024] = { 0 };

	if (!mak4_panel_margins_err(directory, location, out, error,
	                            sizeof(error)))
		panel_require(0, error[0] ? error : "Panel margins error");
}

static id
shared_finder_icon(id path)
{
	static id cached_path;
	static id cached_icon;
	id raw, img;

	if (cached_icon && cached_path &&
	    MSG1(BOOL, cached_path, "isEqual:", id, path))
		return cached_icon;
	raw = MSG(id, CLS("NSImage"), "alloc");
	img = MSG1(id, raw, "initWithContentsOfFile:", id, path);
	mak4_assign(&cached_icon, img);
	if (img)
		CFRelease(img);
	assign_copy(&cached_path, path);
	return cached_icon;
}

static id
resolve_asset_subdir(id root, const char *role, const char *fallback_rel)
{
	char dir[PATH_MAX];
	const char *fs =
		root ? MSG(const char *, root, "fileSystemRepresentation") :
		       NULL;

	if (mak4_asset_dir(fs, role, dir, sizeof(dir)))
		return STR(dir);
	return MSG1(id, root, "stringByAppendingPathComponent:", id,
	            STR(fallback_rel));
}

static void
pv_resolve_geometry(void *context, double width, double height,
                    struct mak4_preview_geometry *out)
{
	struct preview_data *s = pv_state((id)context);
	id cfg_dict = s->surface_configuration ?
	                      s->surface_configuration :
	                      MSG(id, CLS("NSDictionary"), "dictionary");
	struct mak4_panel_config config = mak4_surface_config(cfg_dict);
	struct mak4_panel_rect display;
	struct mak4_panel_geometry g;

	config.thickness =
		(int)lround(height) -
		(config.floating ? 2 * (int)round(MAK4_PANEL_FLOATING_GAP *
		                                  config.floatingness) :
		                   0);
	display = (struct mak4_panel_rect){ 0, 0, (int)lround(width),
	                                    (int)fmax(900, (int)height * 2) };
	g = mak4_panel_layout(config, display, 0, s->margins, 0);
	out->frame = (struct mak4_preview_rect){ g.frame.x, g.frame.y,
	                                         g.frame.w, g.frame.h };
	out->content =
		(struct mak4_preview_insets){ g.content.left, g.content.top,
		                              g.content.right,
		                              g.content.bottom };
	out->borders = g.borders;
}

static void
pv_update_clock_display(struct preview_data *s)
{
	if (mak4_preview_clock_changed(
		    &s->clock_paint, s->clock.time, s->clock.date,
		    s->clock.content.width, s->clock.content.height,
		    s->clock.contentHeight, s->clock.contentBottom))
		MSG1(void, s->clock_view, "setNeedsDisplay:", BOOL, YES);
}

static void
pv_update_clock_style(struct preview_data *s)
{
	id cfg = s->surface_configuration;
	id fsv = mak4_get(cfg, "fontSize");
	double font_size =
		fmin(fmax(fsv ? mak4_double(fsv) : 14.0, 8.0), 32.0);
	id fg = mak4_surface_color(mak4_get(cfg, "text"),
	                           MSG(id, CLS("NSColor"), "whiteColor"));
	id font = MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat,
	               font_size);

	mak4_clock_set_font(&s->clock, (CTFontRef)font);
	mak4_clock_set_foreground(&s->clock, MSG(CGColorRef, fg, "CGColor"));
	mak4_clock_formats_clear(&s->clock.formats);
	mak4_clock_build(&s->clock, NAN);
	clock_state(s->clock_view)->style_generation++;
	MSG1(void, s->clock_view, "setNeedsDisplay:", BOOL, YES);
	pv_update_clock_display(s);
}

/* --- MAK4PanelPreview --- */

static id
pv_init(id self, SEL cmd, id root, id model)
{
	struct objc_super super = { self, objc_getClass("NSView") };
	struct preview_data *s;
	double fixed[4];
	id tray_dir, icons_dir, finder_path, tasks, clock_el, cv, font, white;
	Class ta_cls, cv_cls;

	(void)cmd;
	self = ((id (*)(struct objc_super *, SEL, CGRect))objc_msgSendSuper)(
		&super, sel_registerName("initWithFrame:"),
		CGRectMake(0, 0, 800, 24));
	if (!self)
		return nil;
	MSG1(void, self, "setWantsLayer:", BOOL, YES);
	MSG1(void, self, "setLayerContentsRedrawPolicy:", long,
	     REDRAW_ON_DISPLAY);
	s = pv_state(self);
	s->token = pv_token_register(self);
	mak4_clock_init(&s->clock);
	mak4_assign(&s->model, model);
	mak4_assign(&s->default_panel_assets,
	            resolve_asset_subdir(root, "panel", "assets/panel"));
	mak4_assign(&s->default_task_assets,
	            resolve_asset_subdir(root, "tasks", "assets/tasks"));
	mak4_assign(&s->assets, s->default_panel_assets);
	panel_checked_margins(MSG(const char *, s->assets, "UTF8String"),
	                      "top", fixed);
	s->margins = (struct mak4_panel_insets){ (int)lround(fixed[0]),
	                                         (int)lround(fixed[1]),
	                                         (int)lround(fixed[2]),
	                                         (int)lround(fixed[3]) };
	if (model) {
		tray_dir = resolve_asset_subdir(root, "tray", "assets/tray");
		icons_dir =
			resolve_asset_subdir(root, "icons", "assets/icons");
		finder_path = MSG1(id, icons_dir,
		                   "stringByAppendingPathComponent:", id,
		                   STR("places/start-here-kde/256.png"));
		ta_cls = mak4_task_applet_class();
		tasks = MSG2(id, MSG(id, (id)ta_cls, "alloc"),
		             "initWithAssets:model:", id,
		             s->default_task_assets, id, model);
		mak4_assign(&s->tasks, tasks);
		if (tasks)
			CFRelease(tasks);
		MSG1(void, s->tasks, "setColorsFile:", id,
		     MSG1(id, tray_dir, "stringByAppendingPathComponent:", id,
		          STR("colors")));
		MSG1(void, s->tasks, "setFinderIcon:", id,
		     shared_finder_icon(finder_path));
		MSG1(void, s->tasks, "setActivationFailed:", void (^)(id),
		     ^(id error) {
		       id desc =
			       error ? MSG(id, error, "localizedDescription") :
				       nil;
		       const char *t =
			       desc ? MSG(const char *, desc, "UTF8String") :
				      "unknown";

		       fprintf(stderr, "Panel action: %s\n", t);
		     });
		MSG1(void, self, "addSubview:", id, s->tasks);
		MSG1(void, s->tasks, "setItems:", id, MSG(id, model, "items"));
	}
	clock_el = MSG(id, CLS("NSAccessibilityElement"), "new");
	mak4_assign(&s->clock_element, clock_el);
	CFRelease(clock_el);
	MSG1(void, s->clock_element, "setAccessibilityRole:", id,
	     NSAccessibilityStaticTextRole);
	MSG1(void, s->clock_element, "setAccessibilityLabel:", id,
	     STR("Clock"));
	MSG1(void, s->clock_element, "setAccessibilityParent:", id, self);
	s->clock.enabled = 1;
	font = MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat, 14.0);
	white = MSG(id, CLS("NSColor"), "whiteColor");
	mak4_clock_set_font(&s->clock, (CTFontRef)font);
	mak4_clock_set_foreground(&s->clock,
	                          MSG(CGColorRef, white, "CGColor"));
	cv_cls = init_clock_view_class();
	cv = MSG(id, (id)cv_cls, "new");
	mak4_assign(&s->clock_view, cv);
	CFRelease(cv);
	clock_state(s->clock_view)->renderer = &s->clock;
	MSG1(void, self, "addSubview:", id, s->clock_view);
	s->draws_chrome = 1;
	s->draws_background = 1;
	MSG1(void, self, "setAccessibilityRole:", id,
	     NSAccessibilityGroupRole);
	MSG1(void, self, "setAccessibilityLabel:", id, STR("Panel preview"));
	return self;
}

static id
pv_task_applet(id self, SEL cmd)
{
	(void)cmd;
	return pv_state(self)->tasks;
}

static CGFloat
pv_get_scale(id self, SEL cmd)
{
	(void)cmd;
	return pv_state(self)->rendering_scale;
}

static void
pv_set_scale(id self, SEL cmd, CGFloat scale)
{
	struct preview_data *s = pv_state(self);

	(void)cmd;
	panel_require(scale == 0 || scale == 1 || scale == 2,
	              "Invalid rendering scale");
	if (s->rendering_scale == scale)
		return;
	s->rendering_scale = scale;
	if (s->tasks)
		MSG1(void, s->tasks, "setRenderingScale:", CGFloat, scale);
	clock_state(s->clock_view)->rendering_scale = scale;
	MSG1(void, s->clock_view, "setNeedsDisplay:", BOOL, YES);
	MSG1(void, self, "setNeedsLayout:", BOOL, YES);
}

static BOOL
pv_content_fits(id self, SEL cmd)
{
	(void)cmd;
	return pv_state(self)->content_fits != 0;
}

static id
pv_ax_children(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSView") };
	struct mak4_space_target target = { 0 };
	id win = MSG(id, self, "window");

	mak4_space_binding(win, &target);
	if (target.space && (!win || !MSG(BOOL, win, "isOnActiveSpace")))
		return MSG(id, CLS("NSArray"), "array");
	return ((id (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super,
	                                                             cmd);
}

static CGFloat
pv_menu_start(id self, SEL cmd)
{
	(void)cmd;
	return pv_state(self)->menu_start;
}

static CGFloat
pv_tray_right(id self, SEL cmd)
{
	(void)cmd;
	return pv_state(self)->tray_right;
}

static CGRect
pv_tasks_frame(id self, SEL cmd)
{
	id tasks = pv_state(self)->tasks;

	(void)cmd;
	return tasks && MSG(id, tasks, "superview") ?
	               MSG(CGRect, tasks, "frame") :
	               CGRectZero;
}

static BOOL
pv_get_draws_background(id self, SEL cmd)
{
	(void)cmd;
	return pv_state(self)->draws_background != 0;
}

static void
pv_set_draws_background(id self, SEL cmd, BOOL value)
{
	struct preview_data *s = pv_state(self);

	(void)cmd;
	if (s->draws_background == (value != 0))
		return;
	s->draws_background = value != 0;
	release_cg_image(&s->background);
	MSG1(void, self, "setNeedsLayout:", BOOL, YES);
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static BOOL
pv_get_draws_chrome(id self, SEL cmd)
{
	(void)cmd;
	return pv_state(self)->draws_chrome != 0;
}

static void
pv_set_draws_chrome(id self, SEL cmd, BOOL value)
{
	(void)cmd;
	pv_state(self)->draws_chrome = value != 0;
	pv_set_draws_background(self, NULL, value);
	MSG(void, self, "invalidateIntrinsicContentSize");
	MSG1(void, self, "setNeedsLayout:", BOOL, YES);
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static id
pv_get_surface_config(id self, SEL cmd)
{
	(void)cmd;
	return pv_state(self)->surface_configuration;
}

static void
pv_set_surface_config(id self, SEL cmd, id value)
{
	struct preview_data *s = pv_state(self);
	id panel, loc, task_assets;
	const char *location;
	double fixed[4];

	(void)cmd;
	if (s->surface_configuration &&
	    MSG1(BOOL, s->surface_configuration, "isEqual:", id, value))
		return;
	panel = mak4_get(value, "panelAssets");
	if (!panel)
		panel = s->default_panel_assets;
	loc = mak4_get(value, "location");
	location = loc && MSG1(BOOL, loc, "isEqual:", id, STR("bottom")) ?
	                   "bottom" :
	                   "top";
	panel_checked_margins(MSG(const char *, panel, "UTF8String"), location,
	                      fixed);
	task_assets = mak4_get(value, "taskAssets");
	if (s->tasks)
		MSG1(void, s->tasks, "setAssetsDirectory:", id,
		     task_assets ? task_assets : s->default_task_assets);
	mak4_assign(&s->assets, panel);
	s->margins = (struct mak4_panel_insets){ (int)lround(fixed[0]),
	                                         (int)lround(fixed[1]),
	                                         (int)lround(fixed[2]),
	                                         (int)lround(fixed[3]) };
	assign_copy(&s->surface_configuration, value);
	pv_update_clock_style(s);
	s->metrics.valid = 0;
	release_cg_image(&s->background);
	MSG(void, self, "invalidateIntrinsicContentSize");
	MSG1(void, self, "setNeedsLayout:", BOOL, YES);
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static CGFloat
pv_get_menu_end(id self, SEL cmd)
{
	(void)cmd;
	return pv_state(self)->menu_end;
}

static void
pv_set_menu_end(id self, SEL cmd, CGFloat value)
{
	struct preview_data *s = pv_state(self);

	(void)cmd;
	if (s->menu_end != value) {
		s->menu_end = value;
		MSG1(void, self, "setNeedsLayout:", BOOL, YES);
	}
}

static CGFloat
pv_get_status_start(id self, SEL cmd)
{
	(void)cmd;
	return pv_state(self)->status_start;
}

static void
pv_set_status_start(id self, SEL cmd, CGFloat value)
{
	struct preview_data *s = pv_state(self);

	(void)cmd;
	if (s->status_start != value) {
		s->status_start = value;
		MSG1(void, self, "setNeedsLayout:", BOOL, YES);
	}
}

static CGFloat
pv_get_status_width(id self, SEL cmd)
{
	(void)cmd;
	return pv_state(self)->status_width;
}

static void
pv_set_status_width(id self, SEL cmd, CGFloat value)
{
	struct preview_data *s = pv_state(self);

	(void)cmd;
	if (s->status_width != value) {
		s->status_width = value;
		MSG1(void, self, "setNeedsLayout:", BOOL, YES);
	}
}

static void (^pv_get_tray_changed(id self, SEL cmd))(void)
{
	(void)cmd;
	return pv_state(self)->tray_changed;
}

static void
pv_set_tray_changed(id self, SEL cmd, void (^block)(void))
{
	(void)cmd;
	assign_block(&pv_state(self)->tray_changed, block);
}

static struct mak4_row_widths
pv_widths(id self, const struct mak4_preview_geometry *geometry)
{
	struct preview_data *s = pv_state(self);
	double width = MSG(CGRect, self, "bounds").size.width;
	double left = geometry->content.left;
	double right = width - geometry->content.right;
	struct mak4_row_widths w = { 0 };

	if (s->tasks)
		w.tasks = MSG(CGSize, s->tasks, "intrinsicContentSize").width;
	if (s->draws_chrome)
		w.clock = s->clock.content.width;
	if (s->menu_end > left)
		w.menu = s->menu_end - left;
	if (s->status_width > 0)
		w.status = s->status_width;
	else if (s->status_start > 0 && s->status_start < right)
		w.status = right - s->status_start;
	return w;
}

static const struct mak4_row_cache *
pv_row(id self, const struct mak4_preview_geometry *g)
{
	struct preview_data *s = pv_state(self);
	double avail = MSG(CGRect, self, "bounds").size.width -
	               g->content.left - g->content.right;
	double min_w =
		s->tasks ? MSG(CGFloat, s->tasks, "minimumContentWidth") : 0.0;

	return mak4_row_get(&s->row, avail, pv_widths(self, g), min_w);
}

static void
pv_set_frame_size(id self, SEL cmd, CGSize size)
{
	struct objc_super super = { self, objc_getClass("NSView") };

	((void (*)(struct objc_super *, SEL, CGSize))objc_msgSendSuper)(
		&super, cmd, size);
	MSG1(void, self, "setNeedsLayout:", BOOL, YES);
}

static void
pv_backing_changed(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSView") };

	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
	MSG1(void, self, "setNeedsLayout:", BOOL, YES);
}

static struct mak4_preview_geometry
pv_update_metrics(id self)
{
	struct preview_data *s = pv_state(self);
	CGRect bounds = MSG(CGRect, self, "bounds");
	double width = bounds.size.width;
	double height = bounds.size.height;
	struct mak4_preview_geometry g = *mak4_preview_geometry_get(
		&s->metrics, width, height, pv_resolve_geometry, self);
	double content_height = height - g.content.top - g.content.bottom;
	CGSize sz, cur;

	s->clock.contentBottom = g.content.bottom;
	if (s->clock.contentHeight != content_height) {
		s->clock.contentHeight = content_height;
		mak4_clock_build(&s->clock, NAN);
	}
	pv_update_clock_display(s);
	if (s->tasks) {
		cur = MSG(CGRect, s->tasks, "frame").size;
		sz = cur;
		MSG1(void, s->tasks, "setLauncherInset:", CGFloat,
		     g.content.top - g.frame.y);
		sz.height = g.frame.h;
		if (!CGSizeEqualToSize(sz, cur))
			MSG1(void, s->tasks, "setFrameSize:", CGSize, sz);
	}
	return g;
}

static CGSize
pv_intrinsic_size(id self, SEL cmd)
{
	struct mak4_preview_geometry g = pv_update_metrics(self);
	const struct mak4_row_cache *row = pv_row(self, &g);

	(void)cmd;
	return CGSizeMake(ceil(row->required) + g.content.left +
	                          g.content.right,
	                  MSG(CGRect, self, "bounds").size.height);
}

static void
pv_layout(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSView") };
	struct preview_data *s = pv_state(self);
	CGRect bounds, bg_rect, clock_frame, f;
	double width, height, scale;
	struct mak4_preview_geometry g;
	const struct mak4_row_cache *row;
	struct mak4_row_layout slots;
	CGFloat menu_start, tray_right;
	int redraw;
	id win, scr, children, msg;

	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
	bounds = MSG(CGRect, self, "bounds");
	width = bounds.size.width;
	height = bounds.size.height;
	if (width <= 0 || height < 20)
		return;
	g = pv_update_metrics(self);
	row = pv_row(self, &g);
	slots = row->layout;
	if (s->content_fits && !slots.fits)
		fputs("Panel tasks no longer fit; "
		      "controls are withheld until enough width is "
		      "available.\n",
		      stderr);
	s->content_fits = slots.fits;
	s->clock_fits = s->draws_chrome && row->clock_fits;
	if (s->tasks) {
		if (s->content_fits) {
			f = CGRectMake(g.content.left + slots.tasks.x,
			               height - g.frame.y - g.frame.h,
			               slots.tasks.width, g.frame.h);
			if (!MSG(id, s->tasks, "superview"))
				MSG1(void, self, "addSubview:", id, s->tasks);
			if (!CGRectEqualToRect(f,
			                       MSG(CGRect, s->tasks, "frame")))
				MSG1(void, s->tasks, "setFrame:", CGRect, f);
		} else {
			MSG(void, s->tasks, "removeFromSuperview");
		}
	}
	s->clock_end = g.content.right;
	menu_start =
		g.content.left +
		(slots.fits ? (slots.menu.width > 0 ?
		                       slots.menu.x :
		                       (slots.tasks.width > 0 ?
		                                slots.tasks.x +
		                                        slots.tasks.width + 4 :
		                                0)) :
		              0);
	if (s->menu_start != menu_start) {
		s->menu_start = menu_start;
		if (s->tray_changed)
			dispatch_async(dispatch_get_main_queue(),
			               s->tray_changed);
	}
	bg_rect = CGRectMake(g.frame.x, height - g.frame.y - g.frame.h,
	                     g.frame.w, g.frame.h);
	redraw = !CGRectEqualToRect(bg_rect, s->background_rect);
	s->background_rect = bg_rect;
	tray_right = width - g.content.right -
	             (s->clock_fits ? s->clock.content.width + 4 : 0);
	if (tray_right != s->tray_right) {
		s->tray_right = tray_right;
		if (s->tray_changed)
			dispatch_async(dispatch_get_main_queue(),
			               s->tray_changed);
	}
	MSG1(void, s->clock_element, "setAccessibilityValue:", id,
	     mak4_panel_clock_label(&s->clock_label, s->clock.dateText,
	                            s->clock.timeText));
	MSG1(void, s->clock_element,
	     "setAccessibilityFrameInParentSpace:", CGRect,
	     mak4_clock_content_frame(&s->clock, bounds, s->clock_end));
	clock_frame = CGRectMake(width - s->clock_end - s->clock.content.width,
	                         0, s->clock.content.width, height);
	if (!CGRectEqualToRect(MSG(CGRect, s->clock_view, "frame"),
	                       clock_frame))
		MSG1(void, s->clock_view, "setFrame:", CGRect, clock_frame);
	if (s->clock_fits) {
		if (!MSG(id, s->clock_view, "superview"))
			MSG1(void, self, "addSubview:", id, s->clock_view);
	} else {
		MSG(void, s->clock_view, "removeFromSuperview");
	}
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
	if (s->draws_background &&
	    (!s->background ||
	     !CGSizeEqualToSize(s->background_size, bounds.size) ||
	     s->background_scale != scale)) {
		char error[1024];
		CGImageRef image = mak4_panel_image(
			MSG(const char *, s->assets, "UTF8String"), "top",
			g.borders, g.frame.w, g.frame.h, scale, error,
			sizeof(error));

		if (!image) {
			msg = STR(error);
			if (!s->last_image_error ||
			    !MSG1(BOOL, s->last_image_error, "isEqual:", id,
			          msg))
				fprintf(stderr, "Panel artwork: %s\n", error);
			mak4_assign(&s->last_image_error, msg);
			release_cg_image(&s->background);
			if (s->tasks)
				MSG(void, s->tasks, "removeFromSuperview");
			s->content_fits = 0;
			s->clock_fits = 0;
			MSG(void, s->clock_view, "removeFromSuperview");
			MSG1(void, self, "setAccessibilityChildren:", id,
			     MSG(id, CLS("NSArray"), "array"));
			MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
			return;
		}
		mak4_assign(&s->last_image_error, nil);
		release_cg_image(&s->background);
		s->background = image;
		s->background_size = bounds.size;
		s->background_scale = scale;
		redraw = 1;
	}
	children = MSG(id, CLS("NSMutableArray"), "new");
	if (s->content_fits && s->tasks)
		MSG1(void, children, "addObject:", id, s->tasks);
	if (s->clock_fits)
		MSG1(void, children, "addObject:", id, s->clock_element);
	MSG1(void, self, "setAccessibilityChildren:", id, children);
	CFRelease(children);
	if (redraw)
		MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static BOOL
pv_accepts_first_mouse(id self, SEL cmd, id event)
{
	(void)self;
	(void)cmd;
	(void)event;
	return YES;
}

static void
pv_update_layer(id self, SEL cmd)
{
	struct preview_data *s = pv_state(self);
	id layer = MSG(id, self, "layer"), bg;
	CGRect bounds;
	CGFloat scale;

	(void)cmd;
	if (!layer)
		return;
	bounds = MSG(CGRect, self, "bounds");
	scale = s->background_scale > 0 ? s->background_scale : 1.0;
	MSG(void, CLS("CATransaction"), "begin");
	MSG1(void, CLS("CATransaction"), "setDisableActions:", BOOL, YES);
	if (MSG(CGColorRef, layer, "backgroundColor"))
		MSG1(void, layer, "setBackgroundColor:", CGColorRef, NULL);
	if (!s->draws_background || !s->background) {
		MSG1(void, layer, "setContents:", id, nil);
		if (s->background_layer) {
			MSG1(void, s->background_layer, "setHidden:", BOOL,
			     YES);
			MSG1(void, s->background_layer, "setContents:", id,
			     nil);
		}
	} else if (CGRectEqualToRect(s->background_rect, bounds)) {
		if (s->background_layer) {
			MSG1(void, s->background_layer, "setHidden:", BOOL,
			     YES);
			MSG1(void, s->background_layer, "setContents:", id,
			     nil);
		}
		MSG1(void, layer, "setContents:", id, (id)s->background);
		MSG1(void, layer, "setContentsScale:", CGFloat, scale);
		MSG1(void, layer, "setContentsGravity:", id, kCAGravityResize);
	} else {
		MSG1(void, layer, "setContents:", id, nil);
		if (!s->background_layer) {
			bg = MSG(id, CLS("CALayer"), "layer");
			MSG1(void, bg, "setActions:", id,
			     no_preview_layer_actions());
			MSG1(void, bg, "setContentsGravity:", id,
			     kCAGravityResize);
			MSG2(void, layer, "insertSublayer:atIndex:", id, bg,
			     unsigned, 0);
			mak4_assign(&s->background_layer, bg);
		}
		MSG1(void, s->background_layer, "setFrame:", CGRect,
		     s->background_rect);
		MSG1(void, s->background_layer, "setContents:", id,
		     (id)s->background);
		MSG1(void, s->background_layer, "setContentsScale:", CGFloat,
		     scale);
		MSG1(void, s->background_layer, "setHidden:", BOOL, NO);
	}
	MSG(void, CLS("CATransaction"), "commit");
}

static void pv_clock_changed(id self);

static void
pv_schedule_minute(id self)
{
	struct preview_data *s = pv_state(self);
	uint64_t tok = s->token;
	double now, delay;
	id timer;

	if (s->minute) {
		MSG(void, s->minute, "invalidate");
		mak4_assign(&s->minute, nil);
	}
	if (!s->started)
		return;
	now = MSG(double, MSG(id, CLS("NSDate"), "date"),
	          "timeIntervalSince1970");
	delay = fmax(0.05, 60.0 - fmod(now, 60.0));
	timer = MSG3(id, CLS("NSTimer"),
	             "timerWithTimeInterval:repeats:block:", double, delay,
	             BOOL, NO, void (^)(id), ^(id t) {
		       id o = pv_token_get(tok);

		       (void)t;
		       if (o)
			       pv_clock_changed(o);
		     });
	mak4_assign(&s->minute, timer);
	MSG2(void, MSG(id, CLS("NSRunLoop"), "mainRunLoop"),
	     "addTimer:forMode:", id, s->minute, id, NSRunLoopCommonModes);
}

static void
pv_clock_changed(id self)
{
	struct preview_data *s = pv_state(self);

	mak4_clock_build(&s->clock, NAN);
	pv_update_clock_display(s);
	MSG(void, self, "invalidateIntrinsicContentSize");
	MSG1(void, self, "setNeedsLayout:", BOOL, YES);
	pv_schedule_minute(self);
}

static void
pv_clock_prefs_changed(id self)
{
	struct preview_data *s = pv_state(self);
	unsigned long gen;
	uint64_t tok;

	if (s->clock_dirty || !s->started)
		return;
	s->clock_dirty = 1;
	gen = s->clock_generation;
	tok = s->token;
	dispatch_async(dispatch_get_main_queue(), ^{
	  id o = pv_token_get(tok);
	  struct preview_data *os;

	  if (!o)
		  return;
	  os = pv_state(o);
	  if (os->clock_generation != gen)
		  return;
	  os->clock_dirty = 0;
	  if (os->started) {
		  mak4_clock_formats_clear(&os->clock.formats);
		  pv_clock_changed(o);
	  }
	});
}

static void
pv_start(id self, SEL cmd)
{
	struct preview_data *s = pv_state(self);
	id names[3], dc, ws_nc, mq, obs, sub, arr;
	uint64_t tok;
	unsigned i;

	(void)cmd;
	if (s->started)
		return;
	s->started = 1;
	tok = s->token;
	if (s->model) {
		sub = MSG1(id, s->model,
		           "subscribe:", void (^)(id, unsigned long),
		           ^(id items, unsigned long gen) {
			     id o = pv_token_get(tok);
			     struct preview_data *os;

			     (void)gen;
			     if (!o)
				     return;
			     os = pv_state(o);
			     if (os->tasks)
				     MSG1(void, os->tasks, "setItems:", id,
				          items);
			     MSG1(void, o, "setNeedsLayout:", BOOL, YES);
			   });
		mak4_assign(&s->subscription, sub);
	}
	arr = MSG(id, CLS("NSMutableArray"), "new");
	mak4_assign(&s->observers, arr);
	CFRelease(arr);
	names[0] = NSCurrentLocaleDidChangeNotification;
	names[1] = NSSystemTimeZoneDidChangeNotification;
	names[2] = NSSystemClockDidChangeNotification;
	dc = MSG(id, CLS("NSNotificationCenter"), "defaultCenter");
	mq = MSG(id, CLS("NSOperationQueue"), "mainQueue");
	for (i = 0; i < 3; i++) {
		obs = MSG4(id, dc,
		           "addObserverForName:object:queue:usingBlock:", id,
		           names[i], id, nil, id, mq, void (^)(id),
		           ^(id note) {
			     id o = pv_token_get(tok);

			     (void)note;
			     if (o)
				     pv_clock_prefs_changed(o);
			   });
		MSG1(void, s->observers, "addObject:", id, obs);
	}
	ws_nc = MSG(id, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"),
	            "notificationCenter");
	obs = MSG4(id, ws_nc,
	           "addObserverForName:object:queue:usingBlock:", id,
	           NSWorkspaceDidWakeNotification, id, nil, id, mq,
	           void (^)(id), ^(id note) {
		     id o = pv_token_get(tok);

		     (void)note;
		     if (o)
			     pv_clock_prefs_changed(o);
		   });
	mak4_assign(&s->wake_observer, obs);
	pv_clock_changed(self);
}

static void
pv_stop_observers(struct preview_data *s)
{
	id dc, ws_nc;
	unsigned long i, n;

	if (s->subscription) {
		if (s->model)
			MSG1(void, s->model, "unsubscribe:", id,
			     s->subscription);
		mak4_assign(&s->subscription, nil);
	}
	if (s->minute) {
		MSG(void, s->minute, "invalidate");
		mak4_assign(&s->minute, nil);
	}
	if (s->observers) {
		dc = MSG(id, CLS("NSNotificationCenter"), "defaultCenter");
		n = mak4_count(s->observers);
		for (i = 0; i < n; i++)
			MSG1(void, dc, "removeObserver:", id,
			     mak4_at(s->observers, i));
		mak4_assign(&s->observers, nil);
	}
	if (s->wake_observer) {
		ws_nc = MSG(id, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"),
		            "notificationCenter");
		MSG1(void, ws_nc, "removeObserver:", id, s->wake_observer);
		mak4_assign(&s->wake_observer, nil);
	}
}

static void
pv_stop(id self, SEL cmd)
{
	struct preview_data *s = pv_state(self);

	(void)cmd;
	s->started = 0;
	++s->clock_generation;
	s->clock_dirty = 0;
	pv_stop_observers(s);
}

static void
pv_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSView") };
	struct preview_data *s = pv_state(self);

	pv_token_clear(s->token);
	s->token = 0;
	pv_stop_observers(s);
	if (s->clock_view)
		clock_state(s->clock_view)->renderer = NULL;
	release_cg_image(&s->background);
	mak4_clock_destroy(&s->clock);
	mak4_panel_clock_label_clear(&s->clock_label);
	mak4_preview_clock_clear(&s->clock_paint);
	mak4_assign(&s->model, nil);
	mak4_assign(&s->tasks, nil);
	mak4_assign(&s->assets, nil);
	mak4_assign(&s->default_panel_assets, nil);
	mak4_assign(&s->default_task_assets, nil);
	mak4_assign(&s->last_image_error, nil);
	mak4_assign(&s->clock_view, nil);
	mak4_assign(&s->background_layer, nil);
	mak4_assign(&s->surface_configuration, nil);
	mak4_assign(&s->clock_element, nil);
	assign_block(&s->tray_changed, NULL);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static Class
init_preview_class(void *stub, uintptr_t arg)
{
	Class type;

	(void)stub;
	(void)arg;
	if (preview_class)
		return preview_class;
	if ((type = objc_lookUpClass("MAK4PanelPreview"))) {
		preview_offset = ivar_getOffset(
			class_getInstanceVariable(type, "data"));
		preview_class = type;
		return type;
	}
	type = objc_allocateClassPair(objc_getClass("NSView"),
	                              "MAK4PanelPreview", 0);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct preview_data),
	                     "{Mak4PanelPreview=}") ||
	    !mak4_class_method(type, "initWithRoot:model:", (IMP)pv_init,
	                       "@@:@@") ||
	    !mak4_class_method(type, "dealloc", (IMP)pv_dealloc, NULL) ||
	    !mak4_class_method(type, "taskApplet", (IMP)pv_task_applet,
	                       "@@:") ||
	    !mak4_class_method(type, "renderingScale", (IMP)pv_get_scale,
	                       "d@:") ||
	    !mak4_class_method(type, "setRenderingScale:", (IMP)pv_set_scale,
	                       "v@:d") ||
	    !mak4_class_method(type, "contentFits", (IMP)pv_content_fits,
	                       "B@:") ||
	    !mak4_class_method(type, "accessibilityChildren",
	                       (IMP)pv_ax_children, "@@:") ||
	    !mak4_class_method(type, "menuStart", (IMP)pv_menu_start, "d@:") ||
	    !mak4_class_method(type, "trayRight", (IMP)pv_tray_right, "d@:") ||
	    !mak4_class_method(type, "tasksFrame", (IMP)pv_tasks_frame,
	                       "{CGRect={CGPoint=dd}{CGSize=dd}}@:") ||
	    !mak4_class_method(type, "drawsChrome", (IMP)pv_get_draws_chrome,
	                       "B@:") ||
	    !mak4_class_method(type, "setDrawsChrome:",
	                       (IMP)pv_set_draws_chrome, "v@:B") ||
	    !mak4_class_method(type, "drawsBackground",
	                       (IMP)pv_get_draws_background, "B@:") ||
	    !mak4_class_method(type, "setDrawsBackground:",
	                       (IMP)pv_set_draws_background, "v@:B") ||
	    !mak4_class_method(type, "surfaceConfiguration",
	                       (IMP)pv_get_surface_config, "@@:") ||
	    !mak4_class_method(type, "setSurfaceConfiguration:",
	                       (IMP)pv_set_surface_config, "v@:@") ||
	    !mak4_class_method(type, "menuEnd", (IMP)pv_get_menu_end, "d@:") ||
	    !mak4_class_method(type, "setMenuEnd:", (IMP)pv_set_menu_end,
	                       "v@:d") ||
	    !mak4_class_method(type, "statusStart", (IMP)pv_get_status_start,
	                       "d@:") ||
	    !mak4_class_method(type, "setStatusStart:",
	                       (IMP)pv_set_status_start, "v@:d") ||
	    !mak4_class_method(type, "statusWidth", (IMP)pv_get_status_width,
	                       "d@:") ||
	    !mak4_class_method(type, "setStatusWidth:",
	                       (IMP)pv_set_status_width, "v@:d") ||
	    !mak4_class_method(type, "trayChanged", (IMP)pv_get_tray_changed,
	                       "@?@:") ||
	    !mak4_class_method(type, "setTrayChanged:",
	                       (IMP)pv_set_tray_changed, "v@:@?") ||
	    !mak4_class_method(type, "setFrameSize:", (IMP)pv_set_frame_size,
	                       NULL) ||
	    !mak4_class_method(type, "viewDidChangeBackingProperties",
	                       (IMP)pv_backing_changed, NULL) ||
	    !mak4_class_method(type, "intrinsicContentSize",
	                       (IMP)pv_intrinsic_size, NULL) ||
	    !mak4_class_method(type, "layout", (IMP)pv_layout, NULL) ||
	    !mak4_class_method(type, "acceptsFirstMouse:",
	                       (IMP)pv_accepts_first_mouse, NULL) ||
	    !mak4_class_method(type, "isOpaque", (IMP)ret_no, NULL) ||
	    !mak4_class_method(type, "wantsUpdateLayer", (IMP)ret_yes, NULL) ||
	    !mak4_class_method(type, "updateLayer", (IMP)pv_update_layer,
	                       NULL) ||
	    !mak4_class_method(type, "start", (IMP)pv_start, "v@:") ||
	    !mak4_class_method(type, "stop", (IMP)pv_stop, "v@:")) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	preview_offset =
		ivar_getOffset(class_getInstanceVariable(type, "data"));
	preview_class = type;
	return type;
}

Class
mak4_panel_clock_view_class(void)
{
	return init_clock_view_class();
}

Class
mak4_panel_preview_class(void)
{
	return init_preview_class(NULL, 0);
}

const struct objc_class_stub mak4_panel_preview_stub __asm(
	"_OBJC_CLASS_$_MAK4PanelPreview") = { 1, init_preview_class };

__attribute__((constructor)) static void
register_preview_class(void)
{
	if (objc_getClass("NSView"))
		init_preview_class(NULL, 0);
}

static void
stop_app_loop(void *ctx)
{
	id ev;

	(void)ctx;
	ev = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double,
	              long, id, short, long, long))objc_msgSend)(
		CLS("NSEvent"),
		sel_registerName(
			"otherEventWithType:location:modifierFlags:"
			"timestamp:windowNumber:context:subtype:data1:data2:"),
		EV_APP_DEFINED, CGPointZero, 0, 0.0, 0, nil, 0, 0, 0);
	MSG1(void, NSApp, "stop:", id, nil);
	MSG2(void, NSApp, "postEvent:atStart:", id, ev, BOOL, NO);
}

void
runUntilStopped(double duration)
{
	static const int sigs[3] = { SIGINT, SIGTERM, SIGHUP };
	void (*old[3])(int);
	dispatch_source_t srcs[3];
	id expiry = nil;
	int i;

	for (i = 0; i < 3; i++) {
		old[i] = signal(sigs[i], SIG_IGN);
		srcs[i] = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL,
		                                 (uintptr_t)sigs[i], 0,
		                                 dispatch_get_main_queue());
		dispatch_source_set_event_handler_f(srcs[i], stop_app_loop);
		dispatch_resume(srcs[i]);
	}
	if (duration > 0) {
		expiry = MSG3(id, CLS("NSTimer"),
		              "timerWithTimeInterval:repeats:block:", double,
		              duration, BOOL, NO, void (^)(id), ^(id timer) {
				(void)timer;
				stop_app_loop(NULL);
			      });
		MSG2(void, MSG(id, CLS("NSRunLoop"), "mainRunLoop"),
		     "addTimer:forMode:", id, expiry, id,
		     NSRunLoopCommonModes);
	}
	MSG(void, NSApp, "run");
	if (expiry)
		MSG(void, expiry, "invalidate");
	for (i = 0; i < 3; i++) {
		dispatch_source_cancel(srcs[i]);
		dispatch_release(srcs[i]);
		signal(sigs[i], old[i]);
	}
}

int
runPanelPreview(id root, int height, double duration)
{
	id screen, model, view, window, display, observer, dc;
	CGRect visible, frame;
	Class pv_cls;

	panel_require(height >= 20 && height <= 256,
	              "Preview height must be 20..256 points");
	MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(BOOL, NSApp, "setActivationPolicy:", long, ACT_POLICY_PROHIBITED);
	screen = MSG(id, CLS("NSScreen"), "mainScreen");
	panel_require(screen != nil, "No display available");
	visible = MSG(CGRect, screen, "visibleFrame");
	model = MSG(id, (id)mak4_dock_items_class(), "new");
	pv_cls = init_preview_class(NULL, 0);
	view = MSG2(id, MSG(id, (id)pv_cls, "alloc"),
	            "initWithRoot:model:", id, root, id, model);
	frame = CGRectMake(CGRectGetMinX(visible),
	                   CGRectGetMaxY(visible) - height, visible.size.width,
	                   height);
	window = MSG4(id, MSG(id, CLS("NSPanel"), "alloc"),
	              "initWithContentRect:styleMask:backing:defer:", CGRect,
	              frame, unsigned long,
	              STYLE_BORDERLESS | STYLE_NONACTIVATING, unsigned long,
	              BACKING_BUFFERED, BOOL, NO);
	MSG1(void, window, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, window, "setHidesOnDeactivate:", BOOL, NO);
	MSG1(void, window, "setOpaque:", BOOL, NO);
	MSG1(void, window, "setHasShadow:", BOOL, NO);
	MSG1(void, window, "setBackgroundColor:", id,
	     MSG(id, CLS("NSColor"), "clearColor"));
	MSG1(void, window, "setLevel:", long, LEVEL_FLOATING);
	MSG1(void, window, "setCollectionBehavior:", unsigned long,
	     COLL_MOVE_ACTIVE | COLL_FULLSCREEN_AUX | COLL_STATIONARY |
	             COLL_IGNORES_CYCLE);
	MSG1(void, window, "setContentView:", id, view);
	MSG(void, view, "start");
	MSG(void, view, "layoutSubtreeIfNeeded");
	if (!MSG(BOOL, view, "contentFits")) {
		MSG(void, view, "stop");
		MSG(void, window, "close");
		CFRelease(window);
		CFRelease(view);
		if (model)
			CFRelease(model);
		fputs("Panel tasks do not fit this display at the requested "
		      "height. Try a smaller height.\n",
		      stderr);
		return 1;
	}
	display = mak4_get(MSG(id, screen, "deviceDescription"),
	                   "NSScreenNumber");
	dc = MSG(id, CLS("NSNotificationCenter"), "defaultCenter");
	{
		void (^on_screen)(id) = ^(id note) {
		  id screens = MSG(id, CLS("NSScreen"), "screens");
		  id target = nil, cand, num;
		  unsigned long i, n = mak4_count(screens);
		  CGRect area;

		  (void)note;
		  for (i = 0; i < n; i++) {
			  cand = mak4_at(screens, i);
			  num = mak4_get(MSG(id, cand, "deviceDescription"),
				         "NSScreenNumber");
			  if (num &&
			      MSG1(BOOL, num, "isEqual:", id, display)) {
				  target = cand;
				  break;
			  }
		  }
		  if (!target)
			  target = MSG(id, CLS("NSScreen"), "mainScreen");
		  if (!target)
			  return;
		  area = MSG(CGRect, target, "visibleFrame");
		  MSG2(void, window, "setFrame:display:", CGRect,
		       CGRectMake(CGRectGetMinX(area),
			          CGRectGetMaxY(area) - height,
			          area.size.width, height),
		       BOOL, YES);
		  MSG1(void, view, "setNeedsLayout:", BOOL, YES);
		};

		observer = MSG4(
			id, dc,
			"addObserverForName:object:queue:usingBlock:", id,
			NSApplicationDidChangeScreenParametersNotification, id,
			nil, id, MSG(id, CLS("NSOperationQueue"), "mainQueue"),
			void (^)(id), on_screen);
	}
	MSG(void, window, "orderFrontRegardless");
	fputs("KDE task/clock preview is running below the native menu bar.\n"
	      "Click an app to open/reopen; Command-click a file target to "
	      "reveal it in Finder.\n"
	      "Stop with Ctrl-C in this terminal. Native Dock/menu/status "
	      "services remain active.\n",
	      stderr);
	runUntilStopped(duration);
	MSG1(void, dc, "removeObserver:", id, observer);
	MSG(void, view, "stop");
	MSG1(void, window, "orderOut:", id, nil);
	MSG(void, window, "close");
	CFRelease(window);
	CFRelease(view);
	if (model)
		CFRelease(model);
	mak4_panel_cache_clear();
	return 0;
}
