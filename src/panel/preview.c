#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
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
#include "clock.h"
#include "dock-items.h"
#include "icon-task-manager.h"
#include "preview.h"
#include "view-util.h"
#include "clock-view.h"

enum {
	CLOCK_HUB_OBSERVERS = 11,
	CLK_SLEEP_SYS = 1U << 0,
	CLK_SLEEP_SCR = 1U << 1,
	CLK_SLEEP_SESS = 1U << 2,
	CLK_SLEEP_LOCK = 1U << 3
};

extern id NSAccessibilityGroupRole, NSAccessibilityStaticTextRole,
	NSInvalidArgumentException, NSCurrentLocaleDidChangeNotification,
	NSSystemTimeZoneDidChangeNotification,
	NSSystemClockDidChangeNotification, NSWorkspaceWillSleepNotification,
	NSWorkspaceDidWakeNotification, NSWorkspaceScreensDidSleepNotification,
	NSWorkspaceScreensDidWakeNotification,
	NSWorkspaceSessionDidResignActiveNotification,
	NSWorkspaceSessionDidBecomeActiveNotification, NSRunLoopCommonModes,
	NSApplicationDidChangeScreenParametersNotification;
extern const id kCAGravityResize;

/* MKDPanelPreview: the panel artwork, Icon-Only Task Manager and clock row. */
struct panel_preview {
	mkd_wbox weak_self;
	id model, task_applet, assets, default_panel_assets,
		default_task_assets, clock_view, config, clock_element,
		subscription, margins_assets, tasks_mirror_layer,
		clock_mirror_layer, last_ax_clock_value;
	struct mkd_panel_insets margins;
	struct mkd_clock_renderer clock_renderer;
	struct mkd_clock_label clock_label;
	struct mkd_row_cache row;
	struct mkd_panel_geometry geometry;
	double geometry_width, geometry_height, content_right, menu_start,
		menu_end, status_width, tray_right, tray_budget,
		rendering_scale, mirror_clock_scale;
	unsigned long mirror_clock_rev;
	uint64_t mirror_clock_view_id, mirror_tasks_rev;
	void *mirror_tasks_applet;
	pid_t mirror_tasks_pid;
	CGRect mirror_tasks_frame, last_ax_clock_frame, mirror_clock_frame;
	void (^tray_changed)(void);
	int geometry_valid, draws_chrome, content_fits, clock_fits, started,
		clock_ready, margins_bottom, accessible_tasks,
		accessible_clock, mirror, ax_clock_valid, mirror_tasks_hidden,
		mirror_clock_hidden, tray_budget_valid, tasks_enabled;
};

/* A preview whose clock follows the shared minute timer. */
struct clock_subscriber {
	struct clock_subscriber *next;
	id view;
	mkd_wbox weak_view;
};

static void clock_hub_add(id view);
static void clock_hub_remove(id view);
static void clock_hub_tick(int reset_formats);

static Class preview_type;
static ptrdiff_t preview_offset;
static struct {
	struct clock_subscriber *subscribers;
	id minute_timer, observers[CLOCK_HUB_OBSERVERS],
		observer_centers[CLOCK_HUB_OBSERVERS];
	unsigned sleep_mask;
	int refresh_pending;
} clock_hub;

static inline struct panel_preview *
preview_data(id view)
{
	return mkd_class_data(view, preview_offset);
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
	mkd_view_enable_layer(self);
	return self;
}

void
mkd_panel_preview_trim_caches(void)
{
	mkd_clock_view_trim_caches();
}

static void
load_panel_margins(const char *dir, const char *location,
                   struct mkd_panel_insets *out)
{
	char err[1024] = { 0 };
	double f[4];

	if (!mkd_panel_margins_err(dir, location, f, err, sizeof(err)))
		mkd_raise(NSInvalidArgumentException,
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

	if (mkd_asset_dir(mkd_fsrep(root), role, dir, sizeof(dir)))
		return STR(dir);
	return mkd_path_join(root, fallback);
}

static void
preview_apply_clock_style(struct panel_preview *p)
{
	id foreground;

	if (p->config)
		foreground = mkd_surface_color(mkd_get(p->config, "text"),
		                                MC("NSColor", "whiteColor"));
	else
		foreground = MC("NSColor", "whiteColor");
	mkd_clock_set_font(&p->clock_renderer,
	                   (CTFontRef)mkd_surface_font(p->config));
	mkd_clock_set_foreground(&p->clock_renderer,
	                          MSG(CGColorRef, foreground, "CGColor"));
}

static void
preview_ensure_clock(id self)
{
	struct panel_preview *p = preview_data(self);
	id element, clock;

	if (!p->draws_chrome || p->clock_view)
		return;
	if (!p->clock_ready) {
		mkd_clock_init(&p->clock_renderer);
		p->clock_ready = 1;
	}
	p->clock_renderer.enabled = 1;
	preview_apply_clock_style(p);
	element = MC("NSAccessibilityElement", "new");
	mkd_assign(&p->clock_element, element);
	CFRelease(element);
	MV1(element, "setAccessibilityRole:", id,
	    NSAccessibilityStaticTextRole);
	MV1(element, "setAccessibilityLabel:", id, STR("Clock"));
	MV1(element, "setAccessibilityParent:", id, self);
	clock = MID((id)mkd_panel_clock_view_class(), "new");
	mkd_assign(&p->clock_view, clock);
	CFRelease(clock);
	mkd_clock_view_setup(clock, &p->clock_renderer, p->rendering_scale);
	MV1(self, "addSubview:", id, clock);
	mkd_clock_view_bump(clock);
	MV1(clock, "setNeedsDisplay:", BOOL, YES);
	p->accessible_clock = -1;
	p->ax_clock_valid = 0;
	mkd_assign(&p->last_ax_clock_value, 0);
}

static void
preview_teardown_clock(id self)
{
	struct panel_preview *p = preview_data(self);

	clock_hub_remove(self);
	if (p->clock_view) {
		mkd_clock_view_set_renderer(p->clock_view, 0);
		MV(p->clock_view, "removeFromSuperview");
		mkd_assign(&p->clock_view, 0);
	}
	mkd_assign(&p->clock_element, 0);
	if (p->clock_ready) {
		mkd_clock_destroy(&p->clock_renderer);
		p->clock_ready = 0;
	}
	mkd_panel_clock_label_clear(&p->clock_label);
	p->clock_fits = 0;
	p->accessible_clock = -1;
	p->ax_clock_valid = 0;
	mkd_assign(&p->last_ax_clock_value, 0);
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
	if (p->started && !p->mirror) {
		preview_ensure_clock(self);
		clock_hub_add(self);
	}
}

static void
preview_make_task_applet(id self, id root, id model, void (^failed)(id))
{
	struct panel_preview *p = preview_data(self);
	id finder_icons, applet;

	finder_icons = mkd_path_join(
		asset_subdirectory(root, "icons", "build/assets/icons"),
		"places/start-here-kde");
	applet = MSG2(id, MID((id)mkd_icon_task_manager_class(), "alloc"),
	              "initWithAssets:model:", id, p->default_task_assets, id,
	              model);
	mkd_assign(&p->task_applet, applet);
	mkd_rel(applet);
	MV1(applet, "setFinderIconDirectory:", id, finder_icons);
	MV1(applet, "setColorsFile:", id,
	    mkd_path_join(
		    asset_subdirectory(root, "tray", "build/assets/tray"),
		    "colors"));
	MV1(applet, "setActivationFailed:", void (^)(id), failed);
	MV1(self, "addSubview:", id, applet);
	MV1(applet, "setItems:", id, MID(model, "items"));
}

static void
preview_log_activation_failed(id error)
{
	const char *description = 0;

	if (error)
		description = mkd_cstr(MID(error, "localizedDescription"));
	fprintf(stderr, "Panel action: %s\n",
	        description ? description : "unknown");
}

static id
preview_init_with_root_mirror(id self, SEL cmd, id root, id model, BOOL mirror)
{
	struct panel_preview *p;

	(void)cmd;
	self = layer_view_init_with_frame(self, MKD_SEL("initWithFrame:"),
	                                  CGRectMake(0, 0, 800, 24));
	if (!self)
		return 0;
	p = preview_data(self);
	p->weak_self = mkd_wbox_new(self);
	p->mirror = mirror != 0;
	p->mirror_tasks_hidden = 1;
	p->mirror_clock_hidden = 1;
	mkd_assign(&p->model, model);
	mkd_assign(&p->default_panel_assets,
	           asset_subdirectory(root, "panel", "build/assets/panel"));
	mkd_assign(&p->assets, p->default_panel_assets);
	mkd_assign(&p->default_task_assets,
	           asset_subdirectory(root, "tasks", "build/assets/tasks"));
	if (!p->mirror) {
		load_panel_margins(mkd_utf8(p->assets), "top", &p->margins);
		mkd_assign(&p->margins_assets, p->assets);
	}
	p->margins_bottom = 0;
	if (model && !p->mirror)
		preview_make_task_applet(self, root, model, ^(id error) {
		  preview_log_activation_failed(error);
		});
	p->draws_chrome = 1;
	p->tasks_enabled = 1;
	p->accessible_tasks = -1;
	p->accessible_clock = -1;
	MV1(self, "setAccessibilityRole:", id, NSAccessibilityGroupRole);
	MV1(self, "setAccessibilityLabel:", id, STR("Panel preview"));
	return self;
}

static id
preview_init_with_root(id self, SEL cmd, id root, id model)
{
	return preview_init_with_root_mirror(self, cmd, root, model, NO);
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

static id
preview_icon_task_manager(id self, SEL cmd)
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
	struct mkd_space_target target = { 0 };
	id window;

	window = MID(self, "window");
	mkd_space_binding(window, &target);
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
	struct panel_preview *p = preview_data(self);
	id applet = p->task_applet;

	(void)cmd;
	if (p->mirror)
		return p->mirror_tasks_frame;
	if (applet && MID(applet, "superview"))
		return mkd_frame(applet);
	return CGRectZero;
}

static void
preview_set_rendering_scale(id self, SEL cmd, CGFloat scale)
{
	struct panel_preview *p = preview_data(self);

	(void)cmd;
	if (scale != 0 && scale != 1 && scale != 2)
		mkd_raise(NSInvalidArgumentException,
		           "Invalid rendering scale");
	if (p->rendering_scale == scale)
		return;
	p->rendering_scale = scale;
	if (p->clock_view) {
		mkd_clock_view_set_scale(p->clock_view, scale);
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
preview_set_status_width(id self, SEL cmd, CGFloat value)
{
	(void)cmd;
	preview_set_layout_edge(self, &preview_data(self)->status_width,
	                        value);
}

static void
preview_set_draws_chrome(id self, SEL cmd, BOOL value)
{
	int draws = value != 0;

	(void)cmd;
	preview_apply_draws_chrome(self, draws);
	MV(self, "invalidateIntrinsicContentSize");
	MV1(self, "setNeedsLayout:", BOOL, YES);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
preview_set_tray_changed(id self, SEL cmd, id block)
{
	(void)cmd;
	mkd_assign_block(&preview_data(self)->tray_changed, block);
}

static void
preview_rebuild_clock(struct panel_preview *p)
{
	if (!p->clock_view)
		return;
	preview_apply_clock_style(p);
	mkd_clock_formats_clear(&p->clock_renderer.formats);
	mkd_clock_build(&p->clock_renderer, NAN);
	mkd_clock_view_bump(p->clock_view);
	MV1(p->clock_view, "setNeedsDisplay:", BOOL, YES);
}

static int
middle_click_code(id val)
{
	if (!mkd_kind(val, "NSString"))
		return 1;
	if (mkd_eqs(val, "none"))
		return 0;
	if (mkd_eqs(val, "close"))
		return 2;
	if (mkd_eqs(val, "toggleMinimized"))
		return 3;
	return 1;
}

static void
preview_apply_task_config(struct panel_preview *p, id config)
{
	id tm = config ? mkd_get(config, "taskManager") : nil;
	id v;
	int spacing = 0, badges = 1, tips = 1, mca = 1;

	if (!mkd_kind(tm, "NSDictionary"))
		tm = nil;
	v = tm ? mkd_get(tm, "enabled") : nil;
	p->tasks_enabled = !v || mkd_flag(v) != 0;
	if (!p->task_applet)
		return;
	v = tm ? mkd_get(tm, "iconSpacing") : nil;
	if (mkd_kind(v, "NSNumber"))
		spacing = mkd_int(v);
	v = tm ? mkd_get(tm, "showBadges") : nil;
	if (v)
		badges = mkd_flag(v) != 0;
	v = tm ? mkd_get(tm, "showToolTips") : nil;
	if (v)
		tips = mkd_flag(v) != 0;
	if (tm)
		mca = middle_click_code(mkd_get(tm, "middleClickAction"));
	MV1(p->task_applet, "setIconSpacing:", int, spacing);
	MV1(p->task_applet, "setShowBadges:", BOOL, badges != 0);
	MV1(p->task_applet, "setShowToolTips:", BOOL, tips != 0);
	MV1(p->task_applet, "setMiddleClickAction:", int, mca);
}

static void
preview_set_surface_configuration(id self, SEL cmd, id config)
{
	struct panel_preview *p = preview_data(self);
	id assets, task_assets;
	int bottom;

	(void)cmd;
	if (mkd_eq(p->config, config))
		return;
	bottom = mkd_eqs(mkd_get(config, "location"), "bottom");
	assets = mkd_get(config, "panelAssets");
	if (!assets)
		assets = p->default_panel_assets;
	if (!mkd_eq(p->margins_assets, assets) ||
	    p->margins_bottom != bottom) {
		load_panel_margins(mkd_utf8(assets),
		                   bottom ? "bottom" : "top", &p->margins);
		mkd_assign(&p->margins_assets, assets);
		p->margins_bottom = bottom;
	}
	task_assets = mkd_get(config, "taskAssets");
	if (p->task_applet) {
		if (!task_assets)
			task_assets = p->default_task_assets;
		MV2(p->task_applet, "setAssetsDirectory:topEdge:", id,
		    task_assets, BOOL, !bottom);
	}
	preview_apply_task_config(p, config);
	mkd_assign(&p->assets, assets);
	mkd_assign_copy(&p->config, config);
	preview_rebuild_clock(p);
	p->geometry_valid = 0;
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
	struct mkd_panel_config config;
	struct mkd_panel_rect display;
	int gap;

	if (p->geometry_valid && p->geometry_width == width &&
	    p->geometry_height == height)
		return;
	config = mkd_surface_config(
		p->config ? p->config : MC("NSDictionary", "dictionary"));
	display = (struct mkd_panel_rect){ 0, 0, (int)lround(width),
	                                    (int)fmax(900, (int)height * 2) };
	gap = (int)round(MKD_PANEL_FLOATING_GAP * config.floatingness);
	config.thickness =
		(int)lround(height) - (config.floating ? 2 * gap : 0);
	p->geometry = mkd_panel_layout(config, display, 0, p->margins, 0);
	p->geometry_width = width;
	p->geometry_height = height;
	p->geometry_valid = 1;
}

static void
preview_fit_clock(id self, struct panel_preview *p, double height)
{
	struct mkd_clock_renderer *r = &p->clock_renderer;
	const struct mkd_panel_geometry *g = &p->geometry;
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
		mkd_clock_build(r, NAN);
	}
	MV1(p->clock_view, "setNeedsDisplay:", BOOL, YES);
}

static void
preview_fit_task_applet(struct panel_preview *p)
{
	const struct mkd_panel_geometry *g = &p->geometry;
	CGSize size;

	size = mkd_frame(p->task_applet).size;
	MV1(p->task_applet, "setLauncherInset:", CGFloat,
	    g->content.top - g->frame.y);
	if (size.height != g->frame.h)
		MV1(p->task_applet, "setFrameSize:", CGSize,
		    CGSizeMake(size.width, g->frame.h));
}

static struct mkd_row_widths
preview_row_widths(struct panel_preview *p)
{
	struct mkd_row_widths widths = { 0 };
	double left = p->geometry.content.left;

	if (p->task_applet && p->tasks_enabled)
		widths.tasks =
			MSG(CGSize, p->task_applet, "intrinsicContentSize")
				.width;
	if (p->draws_chrome && p->clock_view)
		widths.clock = p->clock_renderer.content.width;
	widths.menu = p->menu_end > left ? p->menu_end - left : 0;
	widths.status = p->status_width > 0 ? p->status_width : 0;
	return widths;
}

static double
preview_tray_budget_for(const struct mkd_panel_geometry *g, double width,
                        const struct mkd_row_widths *w)
{
	double avail = width - g->content.left - g->content.right;
	double fixed = 0.0;
	unsigned nfixed = 0;

	if (w->tasks > 0.0) {
		fixed += w->tasks;
		nfixed++;
	}
	if (w->menu > 0.0) {
		fixed += w->menu;
		nfixed++;
	}
	if (w->clock > 0.0) {
		fixed += w->clock;
		nfixed++;
	}
	avail -= fixed + (double)nfixed * 4.0;
	return avail > 0.0 ? avail : 0.0;
}

static const struct mkd_row_cache *
preview_measure_row(id self, struct mkd_panel_geometry *out,
                    struct mkd_row_widths *widths_out)
{
	struct panel_preview *p = preview_data(self);
	const struct mkd_panel_geometry *g = &p->geometry;
	struct mkd_row_widths widths;
	CGRect bounds = mkd_bounds(self);
	double width = bounds.size.width, height = bounds.size.height;
	double minimum;

	preview_update_geometry(p, width, height);
	if (p->draws_chrome)
		preview_fit_clock(self, p, height);
	if (p->task_applet && p->tasks_enabled)
		preview_fit_task_applet(p);
	*out = *g;
	widths = preview_row_widths(p);
	if (widths_out)
		*widths_out = widths;
	minimum = (p->task_applet && p->tasks_enabled) ?
	                  MD(p->task_applet, "minimumContentWidth") :
	                  0;
	return mkd_row_get(&p->row, width - g->content.left - g->content.right,
	                   widths, minimum);
}

static double
preview_tray_budget(id self, SEL cmd)
{
	struct panel_preview *p = preview_data(self);
	struct mkd_row_widths widths;
	CGRect bounds = mkd_bounds(self);
	double width = bounds.size.width, height = bounds.size.height;

	(void)cmd;
	if (width <= 0 || height < 20)
		return HUGE_VAL;
	preview_update_geometry(p, width, height);
	if (p->draws_chrome)
		preview_fit_clock(self, p, height);
	if (p->task_applet && p->tasks_enabled)
		preview_fit_task_applet(p);
	widths = preview_row_widths(p);
	return preview_tray_budget_for(&p->geometry, width, &widths);
}

static CGSize
preview_intrinsic_content_size(id self, SEL cmd)
{
	struct mkd_panel_geometry g;
	const struct mkd_row_cache *row = preview_measure_row(self, &g, NULL);

	(void)cmd;
	return CGSizeMake(ceil(row->required) + g.content.left +
	                          g.content.right,
	                  mkd_bounds(self).size.height);
}

static void
preview_sync_clock_ax(struct panel_preview *p, CGRect bounds)
{
	const struct mkd_clock_renderer *r = &p->clock_renderer;
	id lbl;
	CGRect axf;

	lbl = mkd_panel_clock_label(&p->clock_label, r->dateText, r->timeText);
	axf = mkd_clock_content_frame(r, bounds, p->content_right);
	if (!p->ax_clock_valid || !mkd_eq(p->last_ax_clock_value, lbl)) {
		MV1(p->clock_element, "setAccessibilityValue:", id, lbl);
		mkd_assign(&p->last_ax_clock_value, lbl);
	}
	if (!p->ax_clock_valid ||
	    !CGRectEqualToRect(p->last_ax_clock_frame, axf)) {
		MV1(p->clock_element,
		    "setAccessibilityFrameInParentSpace:", CGRect, axf);
		p->last_ax_clock_frame = axf;
	}
	p->ax_clock_valid = 1;
}

static void
preview_tick_clock(id self)
{
	struct panel_preview *p = preview_data(self);
	CGSize prev;

	if (!p->draws_chrome || !p->clock_view)
		return;
	prev = p->clock_renderer.content;
	mkd_clock_build(&p->clock_renderer, NAN);
	MV1(p->clock_view, "setNeedsDisplay:", BOOL, YES);
	if (p->clock_fits && p->ax_clock_valid &&
	    CGSizeEqualToSize(prev, p->clock_renderer.content)) {
		preview_sync_clock_ax(p, mkd_bounds(self));
		return;
	}
	MV(self, "invalidateIntrinsicContentSize");
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static int
clock_all_displays_asleep(void)
{
	CGDirectDisplayID ids[16];
	uint32_t i, n = 0;

	if (CGGetOnlineDisplayList(16, ids, &n) != kCGErrorSuccess || !n)
		return 0;
	for (i = 0; i < n; i++)
		if (!CGDisplayIsAsleep(ids[i]))
			return 0;
	return 1;
}

static void
clock_hub_stop_timer(void)
{
	if (!clock_hub.minute_timer)
		return;
	MV(clock_hub.minute_timer, "invalidate");
	mkd_assign(&clock_hub.minute_timer, 0);
}

/* Fires at the start of the next minute. */
static void
clock_hub_arm(void)
{
	double delay;

	clock_hub_stop_timer();
	if (!clock_hub.subscribers || clock_hub.sleep_mask)
		return;
	delay = fmax(0.05, 60 - fmod(MD(MC("NSDate", "date"),
	                                "timeIntervalSince1970"),
	                             60));
	mkd_assign(&clock_hub.minute_timer, add_timer(delay, ^(id timer) {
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
		if (!(view = mkd_wbox_load(it->weak_view)))
			continue;
		p = preview_data(view);
		if (p->started && p->draws_chrome && p->clock_view) {
			if (reset_formats)
				mkd_clock_formats_clear(
					&p->clock_renderer.formats);
			preview_tick_clock(view);
		}
		CFRelease(view);
	}
	clock_hub_arm();
}

static void
clock_hub_schedule_refresh(void)
{
	if (clock_hub.refresh_pending || !clock_hub.subscribers ||
	    clock_hub.sleep_mask)
		return;
	clock_hub.refresh_pending = 1;
	dispatch_async(dispatch_get_main_queue(), ^{
	  clock_hub.refresh_pending = 0;
	  if (!clock_hub.subscribers || clock_hub.sleep_mask)
		  return;
	  mkd_clock_view_trim_caches();
	  clock_hub_tick(1);
	});
}

static void
clock_hub_sleep_set(unsigned bit, int asleep)
{
	unsigned prev = clock_hub.sleep_mask;

	if (asleep) {
		clock_hub.sleep_mask |= bit;
		clock_hub_stop_timer();
		return;
	}
	clock_hub.sleep_mask &= ~bit;
	if (bit == CLK_SLEEP_SYS && (prev & CLK_SLEEP_SYS) &&
	    (clock_hub.sleep_mask & CLK_SLEEP_SCR) &&
	    !clock_all_displays_asleep())
		clock_hub.sleep_mask &= ~CLK_SLEEP_SCR;
	if (!clock_hub.sleep_mask)
		clock_hub_schedule_refresh();
}

/* Locale, time zone, clock and wake changes coalesce into one refresh. */
static void
clock_hub_observe(void)
{
	id nc = mkd_nc(), ws = mkd_ws_nc(), dn = mkd_dnc();
	struct {
		id center, name;
		unsigned bit;
		int asleep;
	} obs[CLOCK_HUB_OBSERVERS] = {
		{ nc, NSCurrentLocaleDidChangeNotification, 0, 0 },
		{ nc, NSSystemTimeZoneDidChangeNotification, 0, 0 },
		{ nc, NSSystemClockDidChangeNotification, 0, 0 },
		{ ws, NSWorkspaceWillSleepNotification, CLK_SLEEP_SYS, 1 },
		{ ws, NSWorkspaceScreensDidSleepNotification, CLK_SLEEP_SCR,
		  1 },
		{ ws, NSWorkspaceSessionDidResignActiveNotification,
		  CLK_SLEEP_SESS, 1 },
		{ dn, STR("com.apple.screenIsLocked"), CLK_SLEEP_LOCK, 1 },
		{ ws, NSWorkspaceDidWakeNotification, CLK_SLEEP_SYS, 0 },
		{ ws, NSWorkspaceScreensDidWakeNotification, CLK_SLEEP_SCR, 0 },
		{ ws, NSWorkspaceSessionDidBecomeActiveNotification,
		  CLK_SLEEP_SESS, 0 },
		{ dn, STR("com.apple.screenIsUnlocked"), CLK_SLEEP_LOCK, 0 },
	};
	id queue = MC("NSOperationQueue", "mainQueue");
	int i;

	for (i = 0; i < CLOCK_HUB_OBSERVERS; i++) {
		unsigned bit = obs[i].bit;
		int asleep = obs[i].asleep;

		clock_hub.observer_centers[i] = obs[i].center;
		mkd_assign(&clock_hub.observers[i],
		           mkd_addobs(obs[i].center, obs[i].name, 0, queue,
		                      ^(id note) {
					(void)note;
					if (bit)
						clock_hub_sleep_set(bit,
						                    asleep);
					else
						clock_hub_schedule_refresh();
				      }));
	}
}

static void
clock_hub_add(id self)
{
	struct clock_subscriber *sub, *it;
	struct panel_preview *p = preview_data(self);
	double cur_min;

	for (it = clock_hub.subscribers; it; it = it->next)
		if (it->view == self)
			return;
	if (!(sub = calloc(1, sizeof(*sub))))
		return;
	sub->view = self;
	sub->weak_view = (mkd_wbox)CFRetain((CFTypeRef)p->weak_self);
	sub->next = clock_hub.subscribers;
	clock_hub.subscribers = sub;
	if (!clock_hub.observers[0])
		clock_hub_observe();
	cur_min = floor((CFAbsoluteTimeGetCurrent() +
	                 kCFAbsoluteTimeIntervalSince1970) /
	                60.0);
	if (!p->clock_renderer.timeText ||
	    p->clock_renderer.contentHeight <= 0 ||
	    p->clock_renderer.lastMinute != cur_min)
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
	clock_hub.sleep_mask = 0;
	clock_hub_stop_timer();
	for (i = 0; i < CLOCK_HUB_OBSERVERS; i++) {
		if (!clock_hub.observers[i])
			continue;
		MV1(clock_hub.observer_centers[i], "removeObserver:", id,
		    clock_hub.observers[i]);
		mkd_assign(&clock_hub.observers[i], 0);
		clock_hub.observer_centers[i] = 0;
	}
	mkd_clock_view_trim_caches();
}

static void
preview_place_task_applet(id self, struct panel_preview *p,
                          const struct mkd_panel_geometry *g,
                          const struct mkd_row_layout *layout, double height)
{
	CGRect frame;

	if (!p->task_applet)
		return;
	if (!p->content_fits || !p->tasks_enabled) {
		MV(p->task_applet, "removeFromSuperview");
		return;
	}
	frame = CGRectMake(g->content.left + layout->tasks.x,
	                   height - g->frame.y - g->frame.h,
	                   layout->tasks.width, g->frame.h);
	if (!MID(p->task_applet, "superview"))
		MV1(self, "addSubview:", id, p->task_applet);
	mkd_set_frame_if(p->task_applet, frame);
}

/* Publishes where the menu starts and the tray ends. */
static void
preview_update_edges(struct panel_preview *p,
                     const struct mkd_panel_geometry *g,
                     const struct mkd_row_layout *layout,
                     const struct mkd_row_widths *widths, double width)
{
	double offset, menu_start, tray_right, tray_budget;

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
	tray_budget = preview_tray_budget_for(g, width, widths);
	if (p->menu_start == menu_start && p->tray_right == tray_right &&
	    p->tray_budget_valid && fabs(p->tray_budget - tray_budget) < 0.5)
		return;
	p->menu_start = menu_start;
	p->tray_right = tray_right;
	p->tray_budget = tray_budget;
	p->tray_budget_valid = 1;
	if (p->tray_changed)
		dispatch_async(dispatch_get_main_queue(), p->tray_changed);
}

static void
preview_place_clock(id self, struct panel_preview *p, CGRect bounds)
{
	const struct mkd_clock_renderer *r = &p->clock_renderer;

	if (!p->draws_chrome || !p->clock_view)
		return;
	preview_sync_clock_ax(p, bounds);
	mkd_set_frame_if(p->clock_view,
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

static void
preview_update_accessibility(id self, struct panel_preview *p)
{
	id children[2];
	unsigned long count = 0;
	int tasks, clock;

	tasks = p->content_fits && p->tasks_enabled && p->task_applet;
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
	const struct mkd_row_cache *row;
	struct mkd_panel_geometry g;
	struct mkd_row_widths widths;
	struct mkd_row_layout layout;
	CGRect bounds = mkd_bounds(self);
	double width = bounds.size.width, height = bounds.size.height;

	MSUPER(void, self, CLS("NSView"), cmd);
	if (p->mirror || width <= 0 || height < 20)
		return;
	row = preview_measure_row(self, &g, &widths);
	layout = row->layout;
	if (p->content_fits && !layout.fits)
		fputs("Panel tasks no longer fit; controls are withheld until "
		      "enough width is available.\n",
		      stderr);
	p->content_fits = layout.fits;
	p->clock_fits = p->draws_chrome && row->clock_fits;
	preview_place_task_applet(self, p, &g, &layout, height);
	p->content_right = g.content.right;
	preview_update_edges(p, &g, &layout, &widths, width);
	preview_place_clock(self, p, bounds);
	preview_update_accessibility(self, p);
}

static void
preview_did_change_backing_properties(id self, SEL cmd)
{
	MSUPER(void, self, CLS("NSView"), cmd);
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static void
preview_start(id self, SEL cmd)
{
	struct panel_preview *p = preview_data(self);
	mkd_wbox weak = p->weak_self;
	void (^items_changed)(id, unsigned long) =
		^(id items, unsigned long generation) {
		  id view, applet;

		  (void)generation;
		  if (!(view = mkd_wbox_load(weak)))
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
	if (p->mirror)
		return;
	if (p->model)
		mkd_assign(&p->subscription,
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
		mkd_assign(&p->subscription, 0);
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
	                  &p->config,
	                  &p->margins_assets,
	                  &p->tasks_mirror_layer,
	                  &p->clock_mirror_layer,
	                  &p->last_ax_clock_value };
	size_t i;

	preview_stop(self, MKD_SEL("stop"));
	mkd_rel((id)p->weak_self);
	p->weak_self = NULL;
	preview_teardown_clock(self);
	for (i = 0; i < sizeof(objects) / sizeof(*objects); i++)
		mkd_assign(objects[i], 0);
	mkd_assign_block(&p->tray_changed, 0);
	MSUPER(void, self, CLS("NSView"), cmd);
}

Class
mkd_panel_preview_class(void)
{
	static const struct mkd_method_desc methods[] = {
		{ "initWithRoot:model:", (IMP)preview_init_with_root,
		  "@@:@@" },
		{ "initWithRoot:model:mirror:",
		  (IMP)preview_init_with_root_mirror, "@@:@@B" },
		{ "iconTaskManager", (IMP)preview_icon_task_manager, "@@:" },
		{ "surfaceConfiguration", (IMP)preview_surface_configuration,
		  "@@:" },
		{ "accessibilityChildren", (IMP)preview_accessibility_children,
		  "@@:" },
		{ "menuStart", (IMP)preview_menu_start, "d@:" },
		{ "trayRight", (IMP)preview_tray_right, "d@:" },
		{ "trayBudget", (IMP)preview_tray_budget, "d@:" },
		{ "setRenderingScale:", (IMP)preview_set_rendering_scale,
		  "v@:d" },
		{ "setMenuEnd:", (IMP)preview_set_menu_end, "v@:d" },
		{ "setStatusWidth:", (IMP)preview_set_status_width, "v@:d" },
		{ "contentFits", (IMP)preview_content_fits, "B@:" },
		{ "drawsChrome", (IMP)preview_draws_chrome, "B@:" },
		{ "isOpaque", (IMP)mkd_view_return_no, "B@:" },
		{ "setDrawsChrome:", (IMP)preview_set_draws_chrome, "v@:B" },
		{ "setSurfaceConfiguration:",
		  (IMP)preview_set_surface_configuration, "v@:@" },
		{ "setTrayChanged:", (IMP)preview_set_tray_changed, "v@:@?" },
		{ "tasksFrame", (IMP)preview_tasks_frame, MKD_ENC_RECT "@:" },
		{ "setFrameSize:", (IMP)preview_set_frame_size, NULL },
		{ "intrinsicContentSize", (IMP)preview_intrinsic_content_size,
		  NULL },
		{ "layout", (IMP)preview_layout, NULL },
		{ "acceptsFirstMouse:", (IMP)mkd_view_accepts_first_mouse,
		  NULL },
		{ "dealloc", (IMP)preview_dealloc, "v@:" },
		{ "viewDidChangeBackingProperties",
		  (IMP)preview_did_change_backing_properties, "v@:" },
		{ "start", (IMP)preview_start, "v@:" },
		{ "stop", (IMP)preview_stop, "v@:" }
	};

	if (!preview_type)
		preview_type = mkd_define_class(
			"NSView", "MKDPanelPreview",
			sizeof(struct panel_preview), methods,
			sizeof(methods) / sizeof(*methods), &preview_offset);
	return preview_type;
}

int
mkd_panel_preview_is_mirror(id view)
{
	if (!view || !preview_type ||
	    !MSG1(BOOL, view, "isKindOfClass:", id, (id)preview_type))
		return 0;
	return preview_data(view)->mirror != 0;
}

static void
preview_hide_mirror_layers(struct panel_preview *p)
{
	if (p->tasks_mirror_layer && !p->mirror_tasks_hidden) {
		MV1(p->tasks_mirror_layer, "setHidden:", BOOL, YES);
		p->mirror_tasks_hidden = 1;
	}
	if (p->clock_mirror_layer && !p->mirror_clock_hidden) {
		MV1(p->clock_mirror_layer, "setHidden:", BOOL, YES);
		p->mirror_clock_hidden = 1;
	}
}

void
mkd_panel_preview_promote_interactive(id view, id root)
{
	struct panel_preview *p;
	int was_started;

	if (!view || !preview_type ||
	    !MSG1(BOOL, view, "isKindOfClass:", id, (id)preview_type))
		return;
	p = preview_data(view);
	if (!p->mirror)
		return;
	was_started = p->started;
	p->mirror = 0;
	p->started = 0;
	preview_hide_mirror_layers(p);
	if (p->model && !p->task_applet) {
		preview_make_task_applet(view, root, p->model, ^(id error) {
		  preview_log_activation_failed(error);
		});
		if (p->config) {
			id task_assets = mkd_get(p->config, "taskAssets");
			if (!task_assets)
				task_assets = p->default_task_assets;
			MV2(p->task_applet, "setAssetsDirectory:topEdge:", id,
			    task_assets, BOOL, !p->margins_bottom);
			preview_apply_task_config(p, p->config);
		}
		if (p->rendering_scale > 0)
			MV1(p->task_applet, "setRenderingScale:", CGFloat,
			    p->rendering_scale);
	}
	if (was_started)
		preview_start(view, MKD_SEL("start"));
	MV1(view, "setNeedsLayout:", BOOL, YES);
}

void
mkd_panel_preview_transfer_interactive(id from_view, id to_view)
{
	struct panel_preview *f, *t;
	int was_started;

	if (!from_view || !to_view || from_view == to_view || !preview_type)
		return;
	f = preview_data(from_view);
	t = preview_data(to_view);
	if (f->mirror || !t->mirror)
		return;
	was_started = f->started;
	if (was_started)
		preview_stop(from_view, MKD_SEL("stop"));
	preview_hide_mirror_layers(t);
	t->task_applet = f->task_applet;
	f->task_applet = 0;
	if (t->task_applet) {
		CGRect tf = mkd_frame(t->task_applet);
		MV(t->task_applet, "removeFromSuperview");
		MV1(to_view, "addSubview:", id, t->task_applet);
		mkd_set_frame_if(t->task_applet, tf);
		if (t->config && t->config != f->config) {
			id task_assets = mkd_get(t->config, "taskAssets");
			if (!task_assets)
				task_assets = t->default_task_assets;
			MV2(t->task_applet, "setAssetsDirectory:topEdge:", id,
			    task_assets, BOOL, !t->margins_bottom);
			preview_apply_task_config(t, t->config);
		}
		if (f->rendering_scale != t->rendering_scale)
			MV1(t->task_applet, "setRenderingScale:", CGFloat,
			    t->rendering_scale);
	}
	t->clock_view = f->clock_view;
	f->clock_view = 0;
	t->clock_element = f->clock_element;
	f->clock_element = 0;
	if (t->clock_element)
		MV1(t->clock_element, "setAccessibilityParent:", id, to_view);
	t->clock_renderer = f->clock_renderer;
	memset(&f->clock_renderer, 0, sizeof(f->clock_renderer));
	t->clock_label = f->clock_label;
	memset(&f->clock_label, 0, sizeof(f->clock_label));
	t->clock_ready = f->clock_ready;
	f->clock_ready = 0;
	if (t->clock_view) {
		CGRect cf = mkd_frame(t->clock_view);
		mkd_clock_view_set_renderer(t->clock_view, &t->clock_renderer);
		if (mkd_clock_view_scale(t->clock_view) != t->rendering_scale) {
			mkd_clock_view_set_scale(t->clock_view, t->rendering_scale);
			MV1(t->clock_view, "setNeedsDisplay:", BOOL, YES);
		}
		MV(t->clock_view, "removeFromSuperview");
		MV1(to_view, "addSubview:", id, t->clock_view);
		mkd_set_frame_if(t->clock_view, cf);
	}
	t->content_fits = f->content_fits;
	t->clock_fits = f->clock_fits;
	t->menu_start = f->menu_start;
	t->tray_right = f->tray_right;
	t->tray_budget_valid = 0;
	f->tray_budget_valid = 0;
	t->geometry_valid = 0;
	f->geometry_valid = 0;
	t->accessible_tasks = -1;
	t->accessible_clock = -1;
	f->accessible_tasks = -1;
	f->accessible_clock = -1;
	t->ax_clock_valid = 0;
	f->ax_clock_valid = 0;
	mkd_assign(&t->last_ax_clock_value, 0);
	mkd_assign(&f->last_ax_clock_value, 0);
	f->mirror = 1;
	f->started = was_started;
	preview_update_accessibility(from_view, f);
	t->mirror = 0;
	t->started = 0;
	if (was_started)
		preview_start(to_view, MKD_SEL("start"));
	MV1(to_view, "setNeedsLayout:", BOOL, YES);
}

void
mkd_panel_preview_sync_mirror(id mirror_view, id primary_view,
                              pid_t active_pid)
{
	struct panel_preview *m, *p;
	id mlayer, clayer;
	CGRect tf;
	double dw;

	if (!mirror_view || !primary_view || !preview_type)
		return;
	m = preview_data(mirror_view);
	p = preview_data(primary_view);
	if (!m->mirror || p->mirror || !(mlayer = MID(mirror_view, "layer")))
		return;
	dw = CGRectGetWidth(mkd_bounds(mirror_view)) -
	     CGRectGetWidth(mkd_bounds(primary_view));
	tf = p->task_applet && MID(p->task_applet, "superview") ?
	             mkd_frame(p->task_applet) :
	             CGRectZero;
	m->mirror_tasks_frame = tf;
	m->content_fits = p->content_fits;
	m->clock_fits = p->clock_fits;
	m->menu_start = p->menu_start;
	m->tray_right = p->tray_right + dw;
	if (p->task_applet && p->content_fits && !CGRectIsEmpty(tf)) {
		uint64_t trev =
			mkd_icon_task_manager_mirror_rev(p->task_applet);
		int created = 0;

		if (!m->tasks_mirror_layer) {
			id tl = mkd_view_make_layer();
			MV1(mlayer, "addSublayer:", id, tl);
			mkd_assign(&m->tasks_mirror_layer, tl);
			m->mirror_tasks_hidden = 0;
			created = 1;
		}
		mkd_set_frame_if(m->tasks_mirror_layer, tf);
		if (m->mirror_tasks_hidden) {
			MV1(m->tasks_mirror_layer, "setHidden:", BOOL, NO);
			m->mirror_tasks_hidden = 0;
			created = 1;
		}
		if (created ||
		    m->mirror_tasks_applet != (void *)p->task_applet ||
		    m->mirror_tasks_rev != trev ||
		    m->mirror_tasks_pid != active_pid) {
			mkd_icon_task_manager_mirror_to_layer(
				p->task_applet, m->tasks_mirror_layer,
				active_pid);
			m->mirror_tasks_applet = (void *)p->task_applet;
			m->mirror_tasks_rev = trev;
			m->mirror_tasks_pid = active_pid;
		}
	} else if (m->tasks_mirror_layer && !m->mirror_tasks_hidden) {
		MV1(m->tasks_mirror_layer, "setHidden:", BOOL, YES);
		m->mirror_tasks_hidden = 1;
		m->mirror_tasks_applet = NULL;
	}
	clayer = p->clock_view ? MID(p->clock_view, "layer") : 0;
	if (clayer && p->clock_fits) {
		uint64_t cvid = mkd_clock_view_id(p->clock_view);
		unsigned long crev = mkd_clock_view_rev(p->clock_view);
		id cimg = MID(clayer, "contents");
		double cscale = MSG(CGFloat, clayer, "contentsScale");
		CGRect cf = mkd_frame(p->clock_view);
		int created = 0, img_changed;

		cf.origin.x += dw;
		if (!m->clock_mirror_layer) {
			id cl = mkd_view_make_layer();
			MV1(mlayer, "addSublayer:", id, cl);
			mkd_assign(&m->clock_mirror_layer, cl);
			MV1(cl, "setContentsGravity:", id, kCAGravityResize);
			m->mirror_clock_hidden = 0;
			created = 1;
		}
		img_changed = created ||
		              m->mirror_clock_view_id != cvid ||
		              m->mirror_clock_rev != crev ||
		              m->mirror_clock_scale != cscale ||
		              MID(m->clock_mirror_layer, "contents") != cimg;
		if (created || !CGRectEqualToRect(m->mirror_clock_frame, cf)) {
			mkd_set_frame_if(m->clock_mirror_layer, cf);
			m->mirror_clock_frame = cf;
		}
		if (img_changed) {
			MV1(m->clock_mirror_layer, "setContents:", id, cimg);
			MV1(m->clock_mirror_layer,
			    "setContentsScale:", CGFloat, cscale);
			m->mirror_clock_view_id = cvid;
			m->mirror_clock_rev = crev;
			m->mirror_clock_scale = cscale;
		}
		if (m->mirror_clock_hidden) {
			MV1(m->clock_mirror_layer, "setHidden:", BOOL, NO);
			m->mirror_clock_hidden = 0;
		}
	} else if (m->clock_mirror_layer && !m->mirror_clock_hidden) {
		MV1(m->clock_mirror_layer, "setHidden:", BOOL, YES);
		m->mirror_clock_hidden = 1;
	}
}
