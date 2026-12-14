#include <CoreText/CoreText.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <ptrauth.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../asset-path.h"
#include "../dock/frame.h"
#include "../lru.h"
#include "../menubar/panel-geometry.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "../menubar/spaces.h"
#include "../menubar/surface.h"
#include "clock-line.h"
#include "clock-renderer.h"
#include "dock-items.h"
#include "presentation-cache.h"
#include "preview.h"
#include "row-geometry.h"
#include "task-applet.h"

enum {
	CLOCK_IMAGE_SLOTS = 2,
	CLOCK_HUB_OBSERVERS = 4,
	/* Observers before this index use the default notification center. */
	CLOCK_HUB_WORKSPACE_OBSERVER = 3,
	STOP_SIGNALS = 3
};

extern id NSApp, NSAccessibilityGroupRole, NSAccessibilityStaticTextRole,
	NSInvalidArgumentException, NSCurrentLocaleDidChangeNotification,
	NSSystemTimeZoneDidChangeNotification,
	NSSystemClockDidChangeNotification, NSWorkspaceDidWakeNotification,
	NSRunLoopCommonModes,
	NSApplicationDidChangeScreenParametersNotification;
extern const id kCAGravityResize;

/* MAK4PanelClockView: draws the preview's clock renderer into its layer. */
struct clock_view {
	struct mak4_clock_renderer *renderer;
	double rendering_scale, cached_scale, cached_content_height,
		cached_content_bottom;
	unsigned long generation, cached_generation;
	CGImageRef image;
	id cached_time, cached_date;
	CGSize cached_size;
};

/* MAK4PanelPreview: the panel artwork, task applet and clock in one row. */
struct panel_preview {
	mak4_wbox weak_self;
	id model, task_applet, assets, default_panel_assets,
		default_task_assets, artwork_error, clock_view,
		background_layer, config, clock_element, subscription,
		margins_assets;
	struct mak4_panel_insets margins;
	struct mak4_clock_renderer clock_renderer;
	struct mak4_clock_label clock_label;
	struct mak4_row_cache row;
	struct mak4_panel_geometry geometry;
	double geometry_width, geometry_height, background_scale,
		content_right, menu_start, menu_end, status_start,
		status_width, tray_right, rendering_scale;
	CGImageRef background;
	CGSize background_size;
	CGRect background_rect;
	void (^tray_changed)(void);
	int geometry_valid, draws_chrome, draws_background, content_fits,
		clock_fits, started, clock_ready, margins_bottom,
		accessible_tasks, accessible_clock;
};

/* Clock images shared by every preview, most recently used last. */
struct clock_image_entry {
	CGSize size;
	double scale, content_height, content_bottom;
	id time_text, date_text;
	void *font;
	CGColorRef foreground;
	CGImageRef image;
};

/* A preview whose clock follows the shared minute timer. */
struct clock_subscriber {
	struct clock_subscriber *next;
	id view;
	mak4_wbox weak_view;
};

static void clock_hub_add(id view);
static void clock_hub_remove(id view);
static void clock_hub_tick(int reset_formats);

static Class clock_view_type, preview_type;
static ptrdiff_t clock_view_offset, preview_offset;
static struct clock_image_entry clock_images[CLOCK_IMAGE_SLOTS];
static size_t clock_image_count;
static struct {
	struct clock_subscriber *subscribers;
	id minute_timer, observers[CLOCK_HUB_OBSERVERS];
	int refresh_pending;
} clock_hub;

static inline struct clock_view *
clock_view_data(id view)
{
	return mak4_class_data(view, clock_view_offset);
}

static inline struct panel_preview *
preview_data(id view)
{
	return mak4_class_data(view, preview_offset);
}

static void
set_layer_image(id layer, CGImageRef image, double scale)
{
	MV1(layer, "setContents:", id, (id)image);
	if (!image)
		return;
	MV1(layer, "setContentsScale:", CGFloat, scale);
	MV1(layer, "setContentsGravity:", id, kCAGravityResize);
}

static id
add_timer(double interval, void (^block)(id))
{
	id loop = MC("NSRunLoop", "mainRunLoop");
	id timer = MSG3(id, CLS("NSTimer"),
	                "timerWithTimeInterval:repeats:block:", double,
	                interval, BOOL, NO, void (^)(id), block);

	if (interval >= 1.0)
		MV1(timer, "setTolerance:", double, 0.25);
	MV2(loop, "addTimer:forMode:", id, timer, id, NSRunLoopCommonModes);
	return timer;
}

static id
layer_view_init_with_frame(id self, SEL cmd, CGRect frame)
{
	self = MSUPER1(id, self, CLS("NSView"), cmd, CGRect, frame);
	if (!self)
		return self;
	MV1(self, "setWantsLayer:", BOOL, YES);
	MV1(self, "setLayerContentsRedrawPolicy:", long, 1);
	return self;
}

static BOOL
clock_view_wants_update_layer(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return YES;
}

static BOOL
clock_view_is_opaque(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return NO;
}

static BOOL
clock_view_is_accessibility_element(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return NO;
}

static id
clock_view_hit_test(id self, SEL cmd, CGPoint point)
{
	(void)self;
	(void)cmd;
	(void)point;
	return (id)0;
}

static void
clock_view_set_frame_size(id self, SEL cmd, CGSize size)
{
	MSUPER1(void, self, CLS("NSView"), cmd, CGSize, size);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
clock_image_free(struct clock_image_entry *e)
{
	if (e->time_text)
		CFRelease(e->time_text);
	if (e->date_text)
		CFRelease(e->date_text);
	if (e->font)
		CFRelease(e->font);
	if (e->foreground)
		CGColorRelease(e->foreground);
	if (e->image)
		CGImageRelease(e->image);
}

static void
clock_image_cache_clear(void)
{
	size_t i;

	for (i = 0; i < clock_image_count; i++)
		clock_image_free(&clock_images[i]);
	memset(clock_images, 0, sizeof(clock_images));
	clock_image_count = 0;
}

static int
clock_image_matches(const struct clock_image_entry *e,
                    const struct mak4_clock_renderer *r, CGSize size,
                    double scale, id time_text, id date_text)
{
	if (!CGSizeEqualToSize(e->size, size) || e->scale != scale)
		return 0;
	if (e->content_height != r->contentHeight ||
	    e->content_bottom != r->contentBottom)
		return 0;
	if (!mak4_eq(e->time_text, time_text) ||
	    !mak4_eq(e->date_text, date_text))
		return 0;
	if (e->font != r->font &&
	    !(e->font && r->font && CFEqual(e->font, r->font)))
		return 0;
	return e->foreground == r->foreground ||
	       (e->foreground && r->foreground &&
	        CGColorEqualToColor(e->foreground, r->foreground));
}

/* A retained cached image for these inputs, or NULL. */
static CGImageRef
clock_image_lookup(const struct mak4_clock_renderer *r, CGSize size,
                   double scale, id time_text, id date_text)
{
	struct clock_image_entry tmp;
	CGImageRef image;
	size_t i;

	for (i = clock_image_count; i-- > 0;) {
		if (!clock_image_matches(&clock_images[i], r, size, scale,
		                         time_text, date_text))
			continue;
		image = CGImageRetain(clock_images[i].image);
		mak4_lru_promote(clock_images, sizeof(tmp), clock_image_count,
		                 i, &tmp);
		return image;
	}
	return 0;
}

static void
clock_image_store(const struct mak4_clock_renderer *r, CGSize size,
                  double scale, id time_text, id date_text, CGImageRef image)
{
	struct clock_image_entry *e;

	if (!image)
		return;
	if (clock_image_count == CLOCK_IMAGE_SLOTS) {
		clock_image_free(&clock_images[0]);
		mak4_lru_shift(clock_images, sizeof(*e), CLOCK_IMAGE_SLOTS);
		clock_image_count--;
	}
	e = &clock_images[clock_image_count];
	clock_image_count++;
	e->size = size;
	e->scale = scale;
	e->content_height = r->contentHeight;
	e->content_bottom = r->contentBottom;
	e->time_text = 0;
	if (time_text)
		e->time_text =
			(id)CFStringCreateCopy(0, (CFStringRef)time_text);
	e->date_text = 0;
	if (date_text)
		e->date_text =
			(id)CFStringCreateCopy(0, (CFStringRef)date_text);
	e->font = 0;
	if (r->font)
		e->font = (void *)CFRetain(r->font);
	e->foreground = 0;
	if (r->foreground)
		e->foreground = CGColorRetain(r->foreground);
	e->image = CGImageRetain(image);
}

static void
clock_view_forget_image(struct clock_view *v)
{
	if (v->image) {
		CGImageRelease(v->image);
		v->image = 0;
	}
	mak4_assign(&v->cached_time, 0);
	mak4_assign(&v->cached_date, 0);
}

static void
clock_view_dealloc(id self, SEL cmd)
{
	clock_view_forget_image(clock_view_data(self));
	MSUPER(void, self, CLS("NSView"), cmd);
}

static void
clock_view_did_change_backing_properties(id self, SEL cmd)
{
	MSUPER(void, self, CLS("NSView"), cmd);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static int
clock_view_image_is_current(const struct clock_view *v, CGSize size,
                            double scale, id time_text, id date_text)
{
	const struct mak4_clock_renderer *r = v->renderer;

	return v->image && CGSizeEqualToSize(v->cached_size, size) &&
	       v->cached_scale == scale &&
	       v->cached_generation == v->generation &&
	       v->cached_content_height == r->contentHeight &&
	       v->cached_content_bottom == r->contentBottom &&
	       mak4_eq(v->cached_time, time_text) &&
	       mak4_eq(v->cached_date, date_text);
}

/* Draws the clock into a new bitmap of bounds at scale, or returns NULL. */
static CGImageRef
render_clock_image(const struct mak4_clock_renderer *r, CGRect bounds,
                   double scale)
{
	CGContextRef ctx;
	CGImageRef image;
	size_t width, height;

	width = (size_t)ceil(bounds.size.width * scale);
	height = (size_t)ceil(bounds.size.height * scale);
	if (!width || !height)
		return 0;
	if (!(ctx = mak4_frame_context(width, height)))
		return 0;
	CGContextScaleCTM(ctx, scale, scale);
	mak4_clock_draw(r, ctx, bounds, bounds, 0);
	image = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	return image;
}

static void
clock_view_refresh_image(struct clock_view *v, CGRect bounds, double scale,
                         id time_text, id date_text)
{
	const struct mak4_clock_renderer *r = v->renderer;

	if (v->image) {
		CGImageRelease(v->image);
		v->image = 0;
	}
	v->image = clock_image_lookup(r, bounds.size, scale, time_text,
	                              date_text);
	if (!v->image) {
		v->image = render_clock_image(r, bounds, scale);
		clock_image_store(r, bounds.size, scale, time_text, date_text,
		                  v->image);
	}
	mak4_assign_copy(&v->cached_time, time_text);
	mak4_assign_copy(&v->cached_date, date_text);
	v->cached_size = bounds.size;
	v->cached_scale = scale;
	v->cached_generation = v->generation;
	v->cached_content_height = r->contentHeight;
	v->cached_content_bottom = r->contentBottom;
}

static void
clock_view_update_layer(id self, SEL cmd)
{
	struct clock_view *v = clock_view_data(self);
	id layer, time_text, date_text;
	CGRect bounds;
	double scale;

	(void)cmd;
	if (!(layer = MID(self, "layer")))
		return;
	bounds = mak4_bounds(self);
	if (!v->renderer || !v->renderer->enabled || mak4_empty_rect(bounds)) {
		clock_view_forget_image(v);
		mak4_tx_begin();
		MV1(layer, "setContents:", id, 0);
		mak4_tx_commit();
		return;
	}
	scale = mak4_backing_scale(self, v->rendering_scale);
	if (v->renderer->timeText)
		time_text = (id)v->renderer->timeText;
	else
		time_text = STR("");
	if (v->renderer->dateText)
		date_text = (id)v->renderer->dateText;
	else
		date_text = STR("");
	if (!clock_view_image_is_current(v, bounds.size, scale, time_text,
	                                 date_text))
		clock_view_refresh_image(v, bounds, scale, time_text,
		                         date_text);
	mak4_tx_begin();
	MV1(layer, "setActions:", id, mak4_no_layer_actions());
	set_layer_image(layer, v->image, scale);
	mak4_tx_commit();
}

Class
mak4_panel_clock_view_class(void)
{
	static const struct mak4_method_desc methods[] = {
		{ "initWithFrame:", (IMP)layer_view_init_with_frame, NULL },
		{ "hitTest:", (IMP)clock_view_hit_test, NULL },
		{ "isAccessibilityElement",
		  (IMP)clock_view_is_accessibility_element, "B@:" },
		{ "isOpaque", (IMP)clock_view_is_opaque, "B@:" },
		{ "wantsUpdateLayer", (IMP)clock_view_wants_update_layer,
		  "B@:" },
		{ "setFrameSize:", (IMP)clock_view_set_frame_size, NULL },
		{ "dealloc", (IMP)clock_view_dealloc, "v@:" },
		{ "viewDidChangeBackingProperties",
		  (IMP)clock_view_did_change_backing_properties, "v@:" },
		{ "updateLayer", (IMP)clock_view_update_layer, "v@:" }
	};

	if (!clock_view_type)
		clock_view_type =
			mak4_define_class("NSView", "MAK4PanelClockView",
			                  sizeof(struct clock_view), methods,
			                  sizeof(methods) / sizeof(*methods),
			                  &clock_view_offset);
	return clock_view_type;
}

static void
load_panel_margins(const char *dir, const char *location,
                   struct mak4_panel_insets *out)
{
	char err[1024] = { 0 };
	double f[4];

	if (!mak4_panel_margins_err(dir, location, f, err, sizeof(err)))
		mak4_raise(NSInvalidArgumentException,
		           err[0] ? err : "Panel margins error");
	out->left = (int)lround(f[0]);
	out->top = (int)lround(f[1]);
	out->right = (int)lround(f[2]);
	out->bottom = (int)lround(f[3]);
}

static id
asset_subdirectory(id root, const char *role, const char *fallback)
{
	char dir[PATH_MAX];

	if (mak4_asset_dir(mak4_fsrep(root), role, dir, sizeof(dir)))
		return STR(dir);
	return mak4_path_join(root, fallback);
}

static void
preview_release_background(struct panel_preview *p)
{
	if (!p->background)
		return;
	CGImageRelease(p->background);
	p->background = 0;
}

static void
preview_apply_clock_style(struct panel_preview *p)
{
	id size = p->config ? mak4_get(p->config, "fontSize") : 0;
	id foreground;

	if (p->config)
		foreground = mak4_surface_color(mak4_get(p->config, "text"),
		                                MC("NSColor", "whiteColor"));
	else
		foreground = MC("NSColor", "whiteColor");
	mak4_clock_set_font(
		&p->clock_renderer,
		(CTFontRef)MSG1(
			id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat,
			fmin(fmax(size ? mak4_double(size) : 14, 8), 32)));
	mak4_clock_set_foreground(&p->clock_renderer,
	                          MSG(CGColorRef, foreground, "CGColor"));
}

static void
preview_ensure_clock(id self)
{
	struct panel_preview *p = preview_data(self);
	struct clock_view *v;
	id element, clock;

	if (!p->draws_chrome || p->clock_view)
		return;
	if (!p->clock_ready) {
		mak4_clock_init(&p->clock_renderer);
		p->clock_ready = 1;
	}
	p->clock_renderer.enabled = 1;
	preview_apply_clock_style(p);
	element = MC("NSAccessibilityElement", "new");
	mak4_assign(&p->clock_element, element);
	CFRelease(element);
	MV1(element, "setAccessibilityRole:", id,
	    NSAccessibilityStaticTextRole);
	MV1(element, "setAccessibilityLabel:", id, STR("Clock"));
	MV1(element, "setAccessibilityParent:", id, self);
	clock = MID((id)mak4_panel_clock_view_class(), "new");
	mak4_assign(&p->clock_view, clock);
	CFRelease(clock);
	v = clock_view_data(clock);
	v->renderer = &p->clock_renderer;
	v->rendering_scale = p->rendering_scale;
	MV1(self, "addSubview:", id, clock);
	mak4_clock_build(&p->clock_renderer, NAN);
	v->generation++;
	MV1(clock, "setNeedsDisplay:", BOOL, YES);
	p->accessible_clock = -1;
}

static void
preview_teardown_clock(id self)
{
	struct panel_preview *p = preview_data(self);

	clock_hub_remove(self);
	if (p->clock_view) {
		clock_view_data(p->clock_view)->renderer = 0;
		MV(p->clock_view, "removeFromSuperview");
		mak4_assign(&p->clock_view, 0);
	}
	mak4_assign(&p->clock_element, 0);
	if (p->clock_ready) {
		mak4_clock_destroy(&p->clock_renderer);
		p->clock_ready = 0;
	}
	mak4_panel_clock_label_clear(&p->clock_label);
	p->clock_fits = 0;
	p->accessible_clock = -1;
}

static void
preview_apply_draws_chrome(id self, int draws)
{
	struct panel_preview *p = preview_data(self);

	p->draws_chrome = draws;
	if (!draws) {
		preview_teardown_clock(self);
		return;
	}
	if (p->started) {
		preview_ensure_clock(self);
		clock_hub_add(self);
	}
}

static void
preview_make_task_applet(id self, id root, id model, void (^failed)(id))
{
	struct panel_preview *p = preview_data(self);
	id finder_icons, applet;

	finder_icons = mak4_path_join(
		asset_subdirectory(root, "icons", "build/assets/icons"),
		"places/start-here-kde");
	applet = MSG2(id, MID((id)mak4_task_applet_class(), "alloc"),
	              "initWithAssets:model:", id, p->default_task_assets, id,
	              model);
	mak4_assign(&p->task_applet, applet);
	mak4_rel(applet);
	MV1(applet, "setFinderIconDirectory:", id, finder_icons);
	MV1(applet, "setColorsFile:", id,
	    mak4_path_join(
		    asset_subdirectory(root, "tray", "build/assets/tray"),
		    "colors"));
	MV1(applet, "setActivationFailed:", void (^)(id), failed);
	MV1(self, "addSubview:", id, applet);
	MV1(applet, "setItems:", id, MID(model, "items"));
}

static id
preview_init_with_root(id self, SEL cmd, id root, id model)
{
	struct panel_preview *p;
	void (^activation_failed)(id) = ^(id error) {
	  const char *description = 0;

	  if (error)
		  description = mak4_cstr(MID(error, "localizedDescription"));
	  fprintf(stderr, "Panel action: %s\n",
		  description ? description : "unknown");
	};

	(void)cmd;
	self = layer_view_init_with_frame(self,
	                                  sel_registerName("initWithFrame:"),
	                                  CGRectMake(0, 0, 800, 24));
	if (!self)
		return 0;
	p = preview_data(self);
	p->weak_self = mak4_wbox_new(self);
	mak4_assign(&p->model, model);
	mak4_assign(&p->default_panel_assets,
	            asset_subdirectory(root, "panel", "build/assets/panel"));
	mak4_assign(&p->assets, p->default_panel_assets);
	mak4_assign(&p->default_task_assets,
	            asset_subdirectory(root, "tasks", "build/assets/tasks"));
	load_panel_margins(mak4_utf8(p->assets), "top", &p->margins);
	mak4_assign(&p->margins_assets, p->assets);
	p->margins_bottom = 0;
	if (model)
		preview_make_task_applet(self, root, model, activation_failed);
	p->draws_chrome = 1;
	p->draws_background = 1;
	p->accessible_tasks = -1;
	p->accessible_clock = -1;
	MV1(self, "setAccessibilityRole:", id, NSAccessibilityGroupRole);
	MV1(self, "setAccessibilityLabel:", id, STR("Panel preview"));
	return self;
}

static BOOL
preview_wants_update_layer(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return YES;
}

static BOOL
preview_is_opaque(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return NO;
}

static BOOL
preview_content_fits(id self, SEL cmd)
{
	(void)cmd;
	return preview_data(self)->content_fits != 0;
}

static BOOL
preview_draws_chrome(id self, SEL cmd)
{
	(void)cmd;
	return preview_data(self)->draws_chrome != 0;
}

static BOOL
preview_draws_background(id self, SEL cmd)
{
	(void)cmd;
	return preview_data(self)->draws_background != 0;
}

static BOOL
preview_accepts_first_mouse(id self, SEL cmd, id event)
{
	(void)self;
	(void)cmd;
	(void)event;
	return YES;
}

static id
preview_task_applet(id self, SEL cmd)
{
	(void)cmd;
	return preview_data(self)->task_applet;
}

static id
preview_surface_configuration(id self, SEL cmd)
{
	(void)cmd;
	return preview_data(self)->config;
}

/* Hides the children while the preview is bound to an inactive space. */
static id
preview_accessibility_children(id self, SEL cmd)
{
	struct mak4_space_target target = { 0 };
	id window;

	window = MID(self, "window");
	mak4_space_binding(window, &target);
	if (target.space && (!window || !MB(window, "isOnActiveSpace")))
		return MC("NSArray", "array");
	return MSUPER(id, self, CLS("NSView"), cmd);
}

static CGFloat
preview_menu_start(id self, SEL cmd)
{
	(void)cmd;
	return preview_data(self)->menu_start;
}

static CGFloat
preview_tray_right(id self, SEL cmd)
{
	(void)cmd;
	return preview_data(self)->tray_right;
}

static CGRect
preview_tasks_frame(id self, SEL cmd)
{
	id applet = preview_data(self)->task_applet;

	(void)cmd;
	if (applet && MID(applet, "superview"))
		return mak4_frame(applet);
	return CGRectZero;
}

static void
preview_set_rendering_scale(id self, SEL cmd, CGFloat scale)
{
	struct panel_preview *p = preview_data(self);

	(void)cmd;
	if (scale != 0 && scale != 1 && scale != 2)
		mak4_raise(NSInvalidArgumentException,
		           "Invalid rendering scale");
	if (p->rendering_scale == scale)
		return;
	p->rendering_scale = scale;
	if (p->clock_view) {
		clock_view_data(p->clock_view)->rendering_scale = scale;
		MV1(p->clock_view, "setNeedsDisplay:", BOOL, YES);
	}
	MV1(self, "setNeedsLayout:", BOOL, YES);
	if (p->task_applet)
		MV1(p->task_applet, "setRenderingScale:", CGFloat, scale);
}

static void
preview_set_layout_edge(id self, double *edge, CGFloat value)
{
	if (*edge == value)
		return;
	*edge = value;
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static void
preview_set_menu_end(id self, SEL cmd, CGFloat value)
{
	(void)cmd;
	preview_set_layout_edge(self, &preview_data(self)->menu_end, value);
}

static void
preview_set_status_start(id self, SEL cmd, CGFloat value)
{
	(void)cmd;
	preview_set_layout_edge(self, &preview_data(self)->status_start,
	                        value);
}

static void
preview_set_status_width(id self, SEL cmd, CGFloat value)
{
	(void)cmd;
	preview_set_layout_edge(self, &preview_data(self)->status_width,
	                        value);
}

static void
preview_apply_draws_background(id self, int draws)
{
	struct panel_preview *p = preview_data(self);

	if (p->draws_background == draws)
		return;
	p->draws_background = draws;
	preview_release_background(p);
	MV1(self, "setNeedsLayout:", BOOL, YES);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
preview_set_draws_chrome(id self, SEL cmd, BOOL value)
{
	int draws = value != 0;

	(void)cmd;
	preview_apply_draws_chrome(self, draws);
	preview_apply_draws_background(self, draws);
	MV(self, "invalidateIntrinsicContentSize");
	MV1(self, "setNeedsLayout:", BOOL, YES);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
preview_set_draws_background(id self, SEL cmd, BOOL value)
{
	(void)cmd;
	preview_apply_draws_background(self, value != 0);
}

static void
preview_set_tray_changed(id self, SEL cmd, id block)
{
	(void)cmd;
	mak4_assign_block(&preview_data(self)->tray_changed, block);
}

static void
preview_rebuild_clock(struct panel_preview *p)
{
	if (!p->clock_view)
		return;
	preview_apply_clock_style(p);
	mak4_clock_formats_clear(&p->clock_renderer.formats);
	mak4_clock_build(&p->clock_renderer, NAN);
	clock_view_data(p->clock_view)->generation++;
	MV1(p->clock_view, "setNeedsDisplay:", BOOL, YES);
}

static void
preview_set_surface_configuration(id self, SEL cmd, id config)
{
	struct panel_preview *p = preview_data(self);
	id assets, task_assets;
	int bottom;

	(void)cmd;
	if (mak4_eq(p->config, config))
		return;
	bottom = mak4_eqs(mak4_get(config, "location"), "bottom");
	assets = mak4_get(config, "panelAssets");
	if (!assets)
		assets = p->default_panel_assets;
	if (!mak4_eq(p->margins_assets, assets) ||
	    p->margins_bottom != bottom) {
		load_panel_margins(mak4_utf8(assets),
		                   bottom ? "bottom" : "top", &p->margins);
		mak4_assign(&p->margins_assets, assets);
		p->margins_bottom = bottom;
	}
	task_assets = mak4_get(config, "taskAssets");
	if (p->task_applet) {
		if (!task_assets)
			task_assets = p->default_task_assets;
		MV1(p->task_applet, "setAssetsDirectory:", id, task_assets);
		MV1(p->task_applet, "setTopEdge:", BOOL, !bottom);
	}
	mak4_assign(&p->assets, assets);
	mak4_assign_copy(&p->config, config);
	preview_rebuild_clock(p);
	p->geometry_valid = 0;
	preview_release_background(p);
	MV(self, "invalidateIntrinsicContentSize");
	MV1(self, "setNeedsLayout:", BOOL, YES);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
preview_set_frame_size(id self, SEL cmd, CGSize size)
{
	MSUPER1(void, self, CLS("NSView"), cmd, CGSize, size);
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static void
preview_update_geometry(struct panel_preview *p, double width, double height)
{
	struct mak4_panel_config config;
	struct mak4_panel_rect display;
	int gap;

	if (p->geometry_valid && p->geometry_width == width &&
	    p->geometry_height == height)
		return;
	config = mak4_surface_config(
		p->config ? p->config : MC("NSDictionary", "dictionary"));
	display = (struct mak4_panel_rect){ 0, 0, (int)lround(width),
	                                    (int)fmax(900, (int)height * 2) };
	gap = (int)round(MAK4_PANEL_FLOATING_GAP * config.floatingness);
	config.thickness =
		(int)lround(height) - (config.floating ? 2 * gap : 0);
	p->geometry = mak4_panel_layout(config, display, 0, p->margins, 0);
	p->geometry_width = width;
	p->geometry_height = height;
	p->geometry_valid = 1;
}

static void
preview_fit_clock(id self, struct panel_preview *p, double height)
{
	struct mak4_clock_renderer *r = &p->clock_renderer;
	const struct mak4_panel_geometry *g = &p->geometry;
	double content_height;

	preview_ensure_clock(self);
	content_height = height - g->content.top - g->content.bottom;
	if (!p->clock_view)
		return;
	if (r->contentHeight == content_height &&
	    r->contentBottom == g->content.bottom)
		return;
	r->contentBottom = g->content.bottom;
	if (r->contentHeight != content_height) {
		r->contentHeight = content_height;
		mak4_clock_build(r, NAN);
	}
	MV1(p->clock_view, "setNeedsDisplay:", BOOL, YES);
}

static void
preview_fit_task_applet(struct panel_preview *p)
{
	const struct mak4_panel_geometry *g = &p->geometry;
	CGSize size;

	size = mak4_frame(p->task_applet).size;
	MV1(p->task_applet, "setLauncherInset:", CGFloat,
	    g->content.top - g->frame.y);
	if (size.height != g->frame.h)
		MV1(p->task_applet, "setFrameSize:", CGSize,
		    CGSizeMake(size.width, g->frame.h));
}

static double
preview_status_width(const struct panel_preview *p, double right)
{
	if (p->status_width > 0)
		return p->status_width;
	if (p->status_start > 0 && p->status_start < right)
		return right - p->status_start;
	return 0;
}

static const struct mak4_row_cache *
preview_measure_row(id self, struct mak4_panel_geometry *out)
{
	struct panel_preview *p = preview_data(self);
	const struct mak4_panel_geometry *g = &p->geometry;
	struct mak4_row_widths widths = { 0 };
	CGRect bounds = mak4_bounds(self);
	double width = bounds.size.width, height = bounds.size.height;
	double left, right, minimum;

	preview_update_geometry(p, width, height);
	if (p->draws_chrome)
		preview_fit_clock(self, p, height);
	if (p->task_applet)
		preview_fit_task_applet(p);
	*out = *g;
	left = g->content.left;
	right = width - g->content.right;
	widths.tasks = 0;
	if (p->task_applet)
		widths.tasks =
			MSG(CGSize, p->task_applet, "intrinsicContentSize")
				.width;
	widths.clock = 0;
	if (p->draws_chrome && p->clock_view)
		widths.clock = p->clock_renderer.content.width;
	widths.menu = p->menu_end > left ? p->menu_end - left : 0;
	widths.status = preview_status_width(p, right);
	minimum = 0;
	if (p->task_applet)
		minimum = MD(p->task_applet, "minimumContentWidth");
	return mak4_row_get(&p->row, width - left - g->content.right, widths,
	                    minimum);
}

static CGSize
preview_intrinsic_content_size(id self, SEL cmd)
{
	struct mak4_panel_geometry g;
	const struct mak4_row_cache *row = preview_measure_row(self, &g);

	(void)cmd;
	return CGSizeMake(ceil(row->required) + g.content.left +
	                          g.content.right,
	                  mak4_bounds(self).size.height);
}

static void
preview_tick_clock(id self)
{
	struct panel_preview *p = preview_data(self);

	if (!p->draws_chrome || !p->clock_view)
		return;
	mak4_clock_build(&p->clock_renderer, NAN);
	MV1(p->clock_view, "setNeedsDisplay:", BOOL, YES);
	MV(self, "invalidateIntrinsicContentSize");
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static id
clock_hub_center(int observer)
{
	if (observer < CLOCK_HUB_WORKSPACE_OBSERVER)
		return mak4_nc();
	return mak4_ws_nc();
}

static void
clock_hub_stop_timer(void)
{
	if (!clock_hub.minute_timer)
		return;
	MV(clock_hub.minute_timer, "invalidate");
	mak4_assign(&clock_hub.minute_timer, 0);
}

/* Fires at the start of the next minute. */
static void
clock_hub_arm(void)
{
	double delay;

	clock_hub_stop_timer();
	if (!clock_hub.subscribers)
		return;
	delay = fmax(0.05, 60 - fmod(MD(MC("NSDate", "date"),
	                                "timeIntervalSince1970"),
	                             60));
	mak4_assign(&clock_hub.minute_timer, add_timer(delay, ^(id timer) {
	  (void)timer;
	  clock_hub_tick(0);
	}));
}

static void
clock_hub_tick(int reset_formats)
{
	struct clock_subscriber *it;
	struct panel_preview *p;
	id view;

	for (it = clock_hub.subscribers; it; it = it->next) {
		if (!(view = mak4_wbox_load(it->weak_view)))
			continue;
		p = preview_data(view);
		if (p->started && p->draws_chrome && p->clock_view) {
			if (reset_formats)
				mak4_clock_formats_clear(
					&p->clock_renderer.formats);
			preview_tick_clock(view);
		}
		CFRelease(view);
	}
	clock_hub_arm();
}

/* Locale, time zone, clock and wake changes coalesce into one refresh. */
static void
clock_hub_observe(void)
{
	id names[CLOCK_HUB_OBSERVERS] = {
		NSCurrentLocaleDidChangeNotification,
		NSSystemTimeZoneDidChangeNotification,
		NSSystemClockDidChangeNotification,
		NSWorkspaceDidWakeNotification
	};
	id queue = MC("NSOperationQueue", "mainQueue");
	void (^changed)(id) = ^(id note) {
	  (void)note;
	  if (clock_hub.refresh_pending || !clock_hub.subscribers)
		  return;
	  clock_hub.refresh_pending = 1;
	  dispatch_async(dispatch_get_main_queue(), ^{
	    clock_hub.refresh_pending = 0;
	    if (!clock_hub.subscribers)
		    return;
	    clock_image_cache_clear();
	    clock_hub_tick(1);
	  });
	};
	int i;

	for (i = 0; i < CLOCK_HUB_OBSERVERS; i++)
		mak4_assign(&clock_hub.observers[i],
		            mak4_addobs(clock_hub_center(i), names[i], 0,
		                        queue, changed));
}

static void
clock_hub_add(id self)
{
	struct clock_subscriber *sub, *it;

	for (it = clock_hub.subscribers; it; it = it->next)
		if (it->view == self)
			return;
	if (!(sub = calloc(1, sizeof(*sub))))
		return;
	sub->view = self;
	sub->weak_view =
		(mak4_wbox)CFRetain((CFTypeRef)preview_data(self)->weak_self);
	sub->next = clock_hub.subscribers;
	clock_hub.subscribers = sub;
	if (!clock_hub.observers[0])
		clock_hub_observe();
	preview_tick_clock(self);
	if (!clock_hub.minute_timer)
		clock_hub_arm();
}

static void
clock_hub_remove(id self)
{
	struct clock_subscriber **link = &clock_hub.subscribers, *cur;
	int i;

	while ((cur = *link)) {
		if (cur->view == self) {
			*link = cur->next;
			CFRelease((CFTypeRef)cur->weak_view);
			free(cur);
			break;
		}
		link = &cur->next;
	}
	if (clock_hub.subscribers)
		return;
	clock_hub.refresh_pending = 0;
	clock_hub_stop_timer();
	for (i = 0; i < CLOCK_HUB_OBSERVERS; i++) {
		if (!clock_hub.observers[i])
			continue;
		MV1(clock_hub_center(i), "removeObserver:", id,
		    clock_hub.observers[i]);
		mak4_assign(&clock_hub.observers[i], 0);
	}
	clock_image_cache_clear();
}

static void
preview_place_task_applet(id self, struct panel_preview *p,
                          const struct mak4_panel_geometry *g,
                          const struct mak4_row_layout *layout, double height)
{
	CGRect frame;

	if (!p->task_applet)
		return;
	if (!p->content_fits) {
		MV(p->task_applet, "removeFromSuperview");
		return;
	}
	frame = CGRectMake(g->content.left + layout->tasks.x,
	                   height - g->frame.y - g->frame.h,
	                   layout->tasks.width, g->frame.h);
	if (!MID(p->task_applet, "superview"))
		MV1(self, "addSubview:", id, p->task_applet);
	mak4_set_frame_if(p->task_applet, frame);
}

/* Publishes where the menu starts and the tray ends. */
static void
preview_update_edges(struct panel_preview *p,
                     const struct mak4_panel_geometry *g,
                     const struct mak4_row_layout *layout, double width)
{
	double offset, menu_start, tray_right;

	if (!layout->fits)
		offset = 0;
	else if (layout->menu.width > 0)
		offset = layout->menu.x;
	else if (layout->tasks.width > 0)
		offset = layout->tasks.x + layout->tasks.width + 4;
	else
		offset = 0;
	menu_start = g->content.left + offset;
	tray_right = width - g->content.right -
	             (p->clock_fits ? p->clock_renderer.content.width + 4 : 0);
	if (p->menu_start == menu_start && p->tray_right == tray_right)
		return;
	p->menu_start = menu_start;
	p->tray_right = tray_right;
	if (p->tray_changed)
		dispatch_async(dispatch_get_main_queue(), p->tray_changed);
}

static void
preview_place_clock(id self, struct panel_preview *p, CGRect bounds)
{
	const struct mak4_clock_renderer *r = &p->clock_renderer;

	if (!p->draws_chrome || !p->clock_view)
		return;
	MV1(p->clock_element, "setAccessibilityValue:", id,
	    mak4_panel_clock_label(&p->clock_label, r->dateText, r->timeText));
	MV1(p->clock_element, "setAccessibilityFrameInParentSpace:", CGRect,
	    mak4_clock_content_frame(r, bounds, p->content_right));
	mak4_set_frame_if(p->clock_view,
	                  CGRectMake(bounds.size.width - p->content_right -
	                                     r->content.width,
	                             0, r->content.width, bounds.size.height));
	if (!p->clock_fits) {
		MV(p->clock_view, "removeFromSuperview");
		return;
	}
	if (!MID(p->clock_view, "superview"))
		MV1(self, "addSubview:", id, p->clock_view);
}

/* Reloads the artwork when needed; returns whether to redisplay. */
static int
preview_refresh_background(id self, struct panel_preview *p,
                           const struct mak4_panel_geometry *g, CGRect bounds)
{
	char err[1024];
	CGImageRef image;
	double scale;
	id message;

	scale = mak4_backing_scale(self, p->rendering_scale);
	if (scale != 1 && scale != 2)
		scale = 2;
	if (!p->draws_background)
		return 0;
	if (p->background &&
	    CGSizeEqualToSize(p->background_size, bounds.size) &&
	    p->background_scale == scale)
		return 0;
	image = mak4_panel_image(
		mak4_utf8(p->assets), p->margins_bottom ? "bottom" : "top",
		g->borders, g->frame.w, g->frame.h, scale, err, sizeof(err));
	if (!image) {
		message = STR(err);
		if (!mak4_eq(p->artwork_error, message))
			fprintf(stderr, "Panel artwork: %s\n", err);
		mak4_assign(&p->artwork_error, message);
		preview_release_background(p);
		if (p->task_applet)
			MV(p->task_applet, "removeFromSuperview");
		if (p->clock_view)
			MV(p->clock_view, "removeFromSuperview");
		p->clock_fits = 0;
		p->content_fits = 0;
		p->accessible_clock = -1;
		p->accessible_tasks = -1;
		return 1;
	}
	mak4_assign(&p->artwork_error, 0);
	preview_release_background(p);
	p->background = image;
	p->background_size = bounds.size;
	p->background_scale = scale;
	return 1;
}

static void
preview_update_accessibility(id self, struct panel_preview *p)
{
	id children[2];
	unsigned long count = 0;
	int tasks, clock;

	tasks = p->content_fits && p->task_applet;
	clock = p->clock_fits && p->clock_element;
	if (p->accessible_tasks == tasks && p->accessible_clock == clock)
		return;
	if (tasks) {
		children[count] = p->task_applet;
		count++;
	}
	if (clock) {
		children[count] = p->clock_element;
		count++;
	}
	MV1(self, "setAccessibilityChildren:", id,
	    MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *, children,
	         unsigned long, count));
	p->accessible_tasks = tasks;
	p->accessible_clock = clock;
}

static void
preview_layout(id self, SEL cmd)
{
	struct panel_preview *p = preview_data(self);
	const struct mak4_row_cache *row;
	struct mak4_panel_geometry g;
	struct mak4_row_layout layout;
	CGRect bounds = mak4_bounds(self), background_rect;
	double width = bounds.size.width, height = bounds.size.height;
	int redisplay;

	MSUPER(void, self, CLS("NSView"), cmd);
	if (width <= 0 || height < 20)
		return;
	row = preview_measure_row(self, &g);
	layout = row->layout;
	if (p->content_fits && !layout.fits)
		fputs("Panel tasks no longer fit; controls are withheld until "
		      "enough width is available.\n",
		      stderr);
	p->content_fits = layout.fits;
	p->clock_fits = p->draws_chrome && row->clock_fits;
	preview_place_task_applet(self, p, &g, &layout, height);
	p->content_right = g.content.right;
	preview_update_edges(p, &g, &layout, width);
	background_rect = CGRectMake(g.frame.x, height - g.frame.y - g.frame.h,
	                             g.frame.w, g.frame.h);
	redisplay = !CGRectEqualToRect(background_rect, p->background_rect);
	p->background_rect = background_rect;
	preview_place_clock(self, p, bounds);
	if (preview_refresh_background(self, p, &g, bounds))
		redisplay = 1;
	preview_update_accessibility(self, p);
	if (redisplay)
		MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
preview_did_change_backing_properties(id self, SEL cmd)
{
	MSUPER(void, self, CLS("NSView"), cmd);
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

/* Shows the background in a sublayer when it does not cover the bounds. */
static void
preview_show_background_sublayer(struct panel_preview *p, id layer,
                                 double scale)
{
	id sublayer;

	MV1(layer, "setContents:", id, 0);
	if (!p->background_layer) {
		sublayer = MC("CALayer", "layer");
		MV1(sublayer, "setActions:", id, mak4_no_layer_actions());
		MV2(layer, "insertSublayer:atIndex:", id, sublayer, unsigned,
		    0);
		mak4_assign(&p->background_layer, sublayer);
	}
	mak4_setframe(p->background_layer, p->background_rect);
	set_layer_image(p->background_layer, p->background, scale);
	MV1(p->background_layer, "setHidden:", BOOL, NO);
}

static void
preview_update_layer(id self, SEL cmd)
{
	struct panel_preview *p = preview_data(self);
	id layer;
	double scale;

	(void)cmd;
	if (!(layer = MID(self, "layer")))
		return;
	scale = p->background_scale > 0 ? p->background_scale : 1;
	mak4_tx_begin();
	if (MSG(CGColorRef, layer, "backgroundColor"))
		MV1(layer, "setBackgroundColor:", CGColorRef, 0);
	if (!p->draws_background || !p->background ||
	    CGRectEqualToRect(p->background_rect, mak4_bounds(self))) {
		if (p->background_layer) {
			MV1(p->background_layer, "setHidden:", BOOL, YES);
			MV1(p->background_layer, "setContents:", id, 0);
		}
		set_layer_image(layer, p->draws_background ? p->background : 0,
		                scale);
	} else {
		preview_show_background_sublayer(p, layer, scale);
	}
	mak4_tx_commit();
}

static void
preview_start(id self, SEL cmd)
{
	struct panel_preview *p = preview_data(self);
	mak4_wbox weak = p->weak_self;
	void (^items_changed)(id, unsigned long) =
		^(id items, unsigned long generation) {
		  id view, applet;

		  (void)generation;
		  if (!(view = mak4_wbox_load(weak)))
			  return;
		  applet = preview_data(view)->task_applet;
		  if (applet)
			  MV1(applet, "setItems:", id, items);
		  MV1(view, "setNeedsLayout:", BOOL, YES);
		  CFRelease(view);
		};

	(void)cmd;
	if (p->started)
		return;
	p->started = 1;
	if (p->model)
		mak4_assign(&p->subscription,
		            MSG1(id, p->model, "subscribe:",
		                 void (^)(id, unsigned long), items_changed));
	if (p->draws_chrome) {
		preview_ensure_clock(self);
		clock_hub_add(self);
	}
}

static void
preview_stop(id self, SEL cmd)
{
	struct panel_preview *p = preview_data(self);

	(void)cmd;
	p->started = 0;
	if (p->subscription) {
		if (p->model)
			MV1(p->model, "unsubscribe:", id, p->subscription);
		mak4_assign(&p->subscription, 0);
	}
	clock_hub_remove(self);
}

static void
preview_dealloc(id self, SEL cmd)
{
	struct panel_preview *p = preview_data(self);
	id *objects[] = { &p->model,
	                  &p->task_applet,
	                  &p->assets,
	                  &p->default_panel_assets,
	                  &p->default_task_assets,
	                  &p->artwork_error,
	                  &p->background_layer,
	                  &p->config,
	                  &p->margins_assets };
	size_t i;

	preview_stop(self, sel_registerName("stop"));
	mak4_rel((id)p->weak_self);
	p->weak_self = NULL;
	preview_teardown_clock(self);
	preview_release_background(p);
	for (i = 0; i < sizeof(objects) / sizeof(*objects); i++)
		mak4_assign(objects[i], 0);
	mak4_assign_block(&p->tray_changed, 0);
	MSUPER(void, self, CLS("NSView"), cmd);
}

static Class
preview_class(void)
{
	static const struct mak4_method_desc methods[] = {
		{ "initWithRoot:model:", (IMP)preview_init_with_root,
		  "@@:@@" },
		{ "taskApplet", (IMP)preview_task_applet, "@@:" },
		{ "surfaceConfiguration", (IMP)preview_surface_configuration,
		  "@@:" },
		{ "accessibilityChildren", (IMP)preview_accessibility_children,
		  "@@:" },
		{ "menuStart", (IMP)preview_menu_start, "d@:" },
		{ "trayRight", (IMP)preview_tray_right, "d@:" },
		{ "setRenderingScale:", (IMP)preview_set_rendering_scale,
		  "v@:d" },
		{ "setMenuEnd:", (IMP)preview_set_menu_end, "v@:d" },
		{ "setStatusStart:", (IMP)preview_set_status_start, "v@:d" },
		{ "setStatusWidth:", (IMP)preview_set_status_width, "v@:d" },
		{ "contentFits", (IMP)preview_content_fits, "B@:" },
		{ "drawsChrome", (IMP)preview_draws_chrome, "B@:" },
		{ "drawsBackground", (IMP)preview_draws_background, "B@:" },
		{ "isOpaque", (IMP)preview_is_opaque, "B@:" },
		{ "wantsUpdateLayer", (IMP)preview_wants_update_layer, "B@:" },
		{ "setDrawsChrome:", (IMP)preview_set_draws_chrome, "v@:B" },
		{ "setDrawsBackground:", (IMP)preview_set_draws_background,
		  "v@:B" },
		{ "setSurfaceConfiguration:",
		  (IMP)preview_set_surface_configuration, "v@:@" },
		{ "setTrayChanged:", (IMP)preview_set_tray_changed, "v@:@?" },
		{ "tasksFrame", (IMP)preview_tasks_frame, MAK4_ENC_RECT "@:" },
		{ "setFrameSize:", (IMP)preview_set_frame_size, NULL },
		{ "intrinsicContentSize", (IMP)preview_intrinsic_content_size,
		  NULL },
		{ "layout", (IMP)preview_layout, NULL },
		{ "acceptsFirstMouse:", (IMP)preview_accepts_first_mouse,
		  NULL },
		{ "dealloc", (IMP)preview_dealloc, "v@:" },
		{ "viewDidChangeBackingProperties",
		  (IMP)preview_did_change_backing_properties, "v@:" },
		{ "updateLayer", (IMP)preview_update_layer, "v@:" },
		{ "start", (IMP)preview_start, "v@:" },
		{ "stop", (IMP)preview_stop, "v@:" }
	};

	if (!preview_type)
		preview_type = mak4_define_class(
			"NSView", "MAK4PanelPreview",
			sizeof(struct panel_preview), methods,
			sizeof(methods) / sizeof(*methods), &preview_offset);
	return preview_type;
}

Class
mak4_panel_preview_class(void)
{
	return preview_class();
}

__attribute__((constructor)) static void
register_preview_classes(void)
{
	if (!objc_getClass("NSView"))
		return;
	mak4_panel_clock_view_class();
	preview_class();
}

/* Stops NSApp and posts an event so its run loop notices. */
static void
stop_application(void *context)
{
	SEL sel = sel_registerName(
		"otherEventWithType:location:modifierFlags:timestamp:"
		"windowNumber:context:subtype:data1:data2:");
	id event = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long,
	                    double, long, id, short, long, long))objc_msgSend)(
		CLS("NSEvent"), sel, 15, CGPointZero, 0, 0, 0, 0, 0, 0, 0);

	(void)context;
	MV1(NSApp, "stop:", id, 0);
	MV2(NSApp, "postEvent:atStart:", id, event, BOOL, NO);
}

void
runUntilStopped(double dur)
{
	static const int stop_signals[STOP_SIGNALS] = { SIGINT, SIGTERM,
	                                                SIGHUP };
	void (*old[STOP_SIGNALS])(int);
	dispatch_source_t sources[STOP_SIGNALS];
	id expiry = 0;
	int i;

	for (i = 0; i < STOP_SIGNALS; i++) {
		old[i] = signal(stop_signals[i], SIG_IGN);
		sources[i] =
			dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL,
			                       (uintptr_t)stop_signals[i], 0,
			                       dispatch_get_main_queue());
		dispatch_source_set_event_handler_f(sources[i],
		                                    stop_application);
		dispatch_resume(sources[i]);
	}
	if (dur > 0)
		expiry = add_timer(dur, ^(id timer) {
		  (void)timer;
		  stop_application(0);
		});
	MV(NSApp, "run");
	if (expiry)
		MV(expiry, "invalidate");
	for (i = 0; i < STOP_SIGNALS; i++) {
		mak4_cancel_source(&sources[i]);
		signal(stop_signals[i], old[i]);
	}
}

/* A panel-height strip at the top or bottom of visible. */
static CGRect
preview_window_frame(CGRect visible, int bottom, int height)
{
	return CGRectMake(CGRectGetMinX(visible),
	                  bottom ? CGRectGetMinY(visible) :
	                           CGRectGetMaxY(visible) - height,
	                  visible.size.width, height);
}

int
runPanelPreview(id root, int h, double dur)
{
	static const char *window_flags_off[4] = {
		"setReleasedWhenClosed:", "setHidesOnDeactivate:",
		"setOpaque:", "setHasShadow:"
	};
	id screen, model, view, window, observer, config;
	uint32_t display;
	CGRect visible;
	void (^screens_changed)(id);
	int i, bottom, rc = 1;

	if (h < 20 || h > 256)
		mak4_raise(NSInvalidArgumentException,
		           "Preview height must be 20..256 points");
	MC("NSApplication", "sharedApplication");
	MSG1(BOOL, NSApp, "setActivationPolicy:", long, 2);
	if (!(screen = MC("NSScreen", "mainScreen")))
		mak4_raise(NSInvalidArgumentException, "No display available");
	visible = MRECT(screen, "visibleFrame");
	config = mak4_surface_configuration(root, 0);
	if (!mak4_kind(config, "NSDictionary"))
		config = 0;
	bottom = config && mak4_surface_config(config).location ==
	                           MAK4_PANEL_LOCATION_BOTTOM;
	model = MID((id)mak4_dock_items_class(), "new");
	view = MSG2(id, MID((id)preview_class(), "alloc"),
	            "initWithRoot:model:", id, root, id, model);
	if (config)
		MV1(view, "setSurfaceConfiguration:", id, config);
	window = MSG4(id, MID(CLS("NSPanel"), "alloc"),
	              "initWithContentRect:styleMask:backing:defer:", CGRect,
	              preview_window_frame(visible, bottom, h), unsigned long,
	              1UL << 7, unsigned long, 2, BOOL, NO);
	for (i = 0; i < 4; i++)
		MV1(window, window_flags_off[i], BOOL, NO);
	MV1(window, "setBackgroundColor:", id, MC("NSColor", "clearColor"));
	MV1(window, "setLevel:", long, 3);
	MV1(window, "setCollectionBehavior:", unsigned long, 0x152);
	MV1(window, "setContentView:", id, view);
	MV(view, "start");
	MV(view, "layoutSubtreeIfNeeded");
	if (!MB(view, "contentFits")) {
		fputs("Panel tasks do not fit this display at the requested "
		      "height. Try a smaller height.\n",
		      stderr);
		goto close_window;
	}
	display = mak4_screen_display(screen);
	screens_changed = ^(id note) {
	  id screens = mak4_screens(), target = 0, candidate;
	  unsigned long j, n = mak4_count(screens);

	  (void)note;
	  for (j = 0; j < n && !target; j++) {
		  candidate = mak4_at(screens, j);
		  if (mak4_screen_display(candidate) == display)
			  target = candidate;
	  }
	  if (!target)
		  target = MC("NSScreen", "mainScreen");
	  if (!target)
		  return;
	  MV2(window, "setFrame:display:", CGRect,
	      preview_window_frame(MRECT(target, "visibleFrame"), bottom, h),
	      BOOL, YES);
	  MV1(view, "setNeedsLayout:", BOOL, YES);
	};
	observer = mak4_addobs(
		mak4_nc(), NSApplicationDidChangeScreenParametersNotification,
		0, MC("NSOperationQueue", "mainQueue"), screens_changed);
	MV(window, "orderFrontRegardless");
	fputs("KDE task/clock preview is running below the native menu bar.\n"
	      "Click an app to open/reopen; Command-click a file target to "
	      "reveal it in Finder.\n"
	      "Stop with Ctrl-C in this terminal. Native Dock/menu/status "
	      "services remain active.\n",
	      stderr);
	runUntilStopped(dur);
	MV1(mak4_nc(), "removeObserver:", id, observer);
	MV1(window, "orderOut:", id, 0);
	mak4_panel_cache_clear();
	rc = 0;
close_window:
	MV(view, "stop");
	MV(window, "close");
	CFRelease(window);
	CFRelease(view);
	mak4_rel(model);
	return rc;
}
