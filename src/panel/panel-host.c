/*
 * One KDE/Plasma composition per native menu Space. Menu and tray owners
 * supply local rendering contexts; this host owns geometry, animation and hit
 * placement for the complete panel.
 */
#include <ApplicationServices/ApplicationServices.h>
#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurfaceRef.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <libproc.h>
#include <limits.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <math.h>
struct _malloc_zone_t;
extern size_t malloc_zone_pressure_relief(struct _malloc_zone_t *, size_t);
#include <notify.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "../objc-hook.h"
#include "../objc.h"
#include "../util.h"
#include "../asset-path.h"
#include "../dock/app-menu.h"
#include "../dock/fade-channel.h"
#include "../dock/frame.h"
#include "../menubar/native-overview.h"
#include "../menubar/notification-owner.h"
#include "../menubar/panel-geometry.h"
#include "../menubar/popup-place.h"
#include "../menubar/popup-session.h"
#include "../menubar/remote.h"
#include "../menubar/reveal-state.h"
#include "../menubar/skylight-build.h"
#include "../menubar/spaces.h"
#include "../menubar/status-pixels.h"
#include "../menubar/status-transport.h"
#include "../menubar/surface.h"
#include "../menubar/panel-background.h"
#include "applet-hover.h"
#include "server-settings.h"
#include "composition-cache.h"
#include "dock-badges.h"
#include "dock-items.h"
#include "dock-recent.h"
#include "dock-session.h"
#include "docking.h"
#include "fade-sources.h"
#include "global-menu-widget.h"
#include "host-state.h"
#include "icon-task-manager.h"
#include "input-region.h"
#include "minimize-targets.h"
#include "owner-watch.h"
#include "panel-host.h"
#include "panel-popup.h"
#include "preview.h"
#include "ready.h"
#include "retired-keys.h"
#include "reveal-events.h"
#include "source-layout-state.h"
#include "source-layout.h"
#include "space-fronts.h"
#include "space-reveal.h"
#include "space-state.h"
#include "status-discovery.h"
#include "status-launch.h"
#include "status-notice.h"
#include "status-record.h"
#include "status-startup.h"
#include "view-util.h"
#include "tray-applets.h"
#include "tray-highlight.h"
#include "tray-item-view.h"
#include "tray-layout.h"
#include "update-schedule.h"
#include "window-events.h"
#include "window-moves.h"
#include "window-spaces.h"

#define LEN(a) (sizeof(a) / sizeof(*(a)))
#define HOST_MEASURE_THROTTLE_SEC 0.032
enum {
	STYLE_BORDERLESS = 0,
	STYLE_NONACTIVATING = 1 << 7,
	BACKING_BUFFERED = 2,
	AUTORESIZE_NONE = 0,
	OCCLUSION_VISIBLE = 1UL << 1,
	PTR_WEAK_POINTER = (5UL << 0) | (2UL << 8),
	UTF8_ENCODING = 4,
	IMG_TYPE_PNG = 4,
	POLICY_ACCESSORY = 1,
	POLICY_PROHIBITED = 2,
	KVO_NEW = 1
};
extern id objc_storeWeak(id *location, id val);
extern double CACurrentMediaTime(void);
extern id NSStringFromRect(CGRect rect), NSStringFromSize(CGSize size),
	NSTemporaryDirectory(void);
extern id NSApp, NSGenericException, NSRunLoopCommonModes,
	NSKeyValueChangeNewKey, NSWindowDidChangeOcclusionStateNotification,
	NSWorkspaceDidActivateApplicationNotification,
	NSWorkspaceDidHideApplicationNotification,
	NSWorkspaceDidUnhideApplicationNotification,
	NSWorkspaceActiveSpaceDidChangeNotification,
	NSWorkspaceDidLaunchApplicationNotification,
	NSWorkspaceDidTerminateApplicationNotification,
	NSWorkspaceWillSleepNotification,
	NSWorkspaceScreensDidSleepNotification,
	NSWorkspaceSessionDidResignActiveNotification,
	NSWorkspaceDidWakeNotification, NSWorkspaceScreensDidWakeNotification,
	NSWorkspaceSessionDidBecomeActiveNotification,
	NSWorkspaceApplicationKey,
	NSApplicationDidChangeScreenParametersNotification;
/* MKD_TIMING=1: milliseconds since host start at each milestone. */
static double host_started;
static char global_menu_key;
static CFStringRef const host_port_name = CFSTR("org.makde.panel.host");
struct ns_range {
	unsigned long location, length;
};
struct released_frame {
	pid_t owner;
	uint64_t identity;
	uint32_t surface;
};
struct panel_layout_snap {
	CGRect frame;
	double popup_edge, popup_spacing;
	uint8_t visible;
};

/* The parts of the configuration dictionary read on hot paths, parsed once. */
struct host_config {
	struct mkd_panel_config panel;
	BOOL bottom, integrated, has_floatingness, coverage_needed;
};

struct host_state {
	id root, configuration, model, badges;
	id windows, screens;
	struct mkd_space_target *space_targets;
	size_t space_target_count, panel_reveal_count, panel_reveal_cap;
	struct mkd_panel_bg *background;
	struct mkd_host_state host_state;
	id space_topology, tray_layout, current_panels;
	BOOL coordinates_status, owns_session_endpoint, running, windows_dirty,
		front_dirty, appearance_switch, status_scan_pending,
		status_scan_queued, source_layouts_deferred,
		input_regions_deferred, status_startup_watched, docked,
		dock_ready, watching_applets, keyboard_active, watching_apps,
		receiving_status_capability, display_reconfig_registered,
		move_measure, finder_pid_valid, last_layouts_valid,
		lazy_desktop_pending, post_ready_scheduled, post_ready_done;
	struct mkd_update_schedule updates;
	struct mkd_status_notice *status_registrations;
	dispatch_source_t tray_pixel_source;
	id status_pending;
	struct mkd_status_launches *status_launches;
	struct mkd_status_startup status_startup;
	struct mkd_owner_watch *status_startup_watch, *dock_watch;
	int status_startup_token, status_hold_released, tray_thickness;
	struct mkd_window_events *window_events;
	id observers;
	struct mkd_window_moves *moves;
	struct mkd_space_state space_state;
	struct mkd_docking docking;
	struct mkd_dock_session *dock_session;
	pid_t dock_pid, finder_pid, last_front_pid;
	struct mkd_panel_motion floating_animation, bottom_reveal_motion;
	id floating_display_link, bottom_reveal_link, bottom_global_monitor,
		bottom_local_monitor;
	double *panel_reveals;
	struct panel_layout_snap *last_layouts;
	size_t last_layout_count, last_layout_cap;
	double animation_max, tray_width;
	unsigned long animation_frames, snapshots, dockings, coverage_notices,
		tray_pixel_rejects;
	id space_coverage, tray_surfaces, menu_surfaces, tray_pixels,
		owner_exits, status_rebinds, unoccluded_windows;
	struct mkd_reveal_events *reveal_events;
	unsigned long generation, tray_mirror_gen;
	id fade_sources;
	mach_port_t tray_pixel_port;
	struct mkd_status_host *tray_transport;
	id source_layouts;
	struct mkd_overview overview;
	struct mkd_weak *weak_self, *display_reconfig_ctx;
	id elig_cache;
	uint64_t cov_mask;
	double measure_last_time;
	dispatch_source_t measure_throttle_source, reveal_settle_source,
		compact_source, floating_settle_source, wake_resync_source,
		post_ready_source;
	BOOL fronts_seeded, cov_mask_valid, measure_throttle_pending,
		floating_link_ticked, bg_ready;
	struct mkd_panel_popup popup;
	struct host_config config;
	/* The poses last given to the background, valid when poses_presented.
	 */
	double *presented_poses, *anim_poses;
	size_t presented_count, presented_cap, anim_poses_cap;
	BOOL poses_presented;
};

/* MKDPanelHost keeps one struct host_state in its data ivar. */
static ptrdiff_t host_offset;

static struct host_state *
host_state(id self)
{
	return mkd_class_data(self, host_offset);
}

typedef struct host_state HS;
typedef struct mkd_space_target SPT;
typedef struct mkd_panel_motion PM;
typedef struct mkd_weak MW;
static const uint16_t host_slot_offs[] = { offsetof(HS, root),
                                           offsetof(HS, configuration),
                                           offsetof(HS, model),
                                           offsetof(HS, windows),
                                           offsetof(HS, screens),
                                           offsetof(HS, space_topology),
                                           offsetof(HS, tray_layout),
                                           offsetof(HS, current_panels),
                                           offsetof(HS, status_pending),
                                           offsetof(HS, observers),
                                           offsetof(HS, space_coverage),
                                           offsetof(HS, tray_surfaces),
                                           offsetof(HS, menu_surfaces),
                                           offsetof(HS, tray_pixels),
                                           offsetof(HS, owner_exits),
                                           offsetof(HS, status_rebinds),
                                           offsetof(HS, unoccluded_windows),
                                           offsetof(HS, fade_sources),
                                           offsetof(HS, source_layouts),
                                           offsetof(HS, elig_cache) };
#define PREFIX(s, p) ((s) && MSG1(BOOL, (s), "hasPrefix:", id, STR(p)))
#define IDX_OF(a, o)                                                     \
        ((a) ? MSG1(unsigned long, (a), "indexOfObjectIdenticalTo:", id, \
                    (o)) :                                               \
               (unsigned long)LONG_MAX)
#define STOP_PTR(fn, p)     \
        do {                \
                fn(p);      \
                (p) = NULL; \
        } while (0)
static inline id
first_obj(id a)
{
	return a ? MID(a, "firstObject") : nil;
}
static inline id
dget(id d, id k)
{
	return d && k ? MSG1(id, d, "objectForKey:", id, k) : nil;
}
static inline void
dset(id d, id k, id v)
{
	if (d && k && v)
		mkd_set(d, k, v);
}
static inline void
ddel(id d, id k)
{
	if (d && k)
		mkd_del(d, k);
}
static inline int
nsint(id o)
{
	return o ? MSG(int, o, "intValue") : 0;
}
static inline void *
nsptr(id o)
{
	return o ? MSG(void *, o, "pointerValue") : NULL;
}
static inline pid_t
apppid(id a)
{
	return a ? MSG(pid_t, a, "processIdentifier") : 0;
}
#define HOST_CUR(s, t) (mkd_space_current((t), (s)->space_topology) != 0)

static id
new_obj(Class cls)
{
	return cls ? MID(MID((id)cls, "alloc"), "init") : nil;
}

static void
assign_owned(id *slot, id v)
{
	id old = *slot;
	*slot = v;
	mkd_rel(old);
}

static void
weak_release_async(void *ctx)
{
	mkd_weak_release(ctx);
}

static id
create_source_layouts(void)
{
	return new_obj(mkd_source_layouts_class());
}

static id
host_text_color(HS *s)
{
	return mkd_surface_color(mkd_get(s->configuration, "text"),
	                          MC("NSColor", "whiteColor"));
}

static void
host_parse_config(HS *s)
{
	id cfg = s->configuration, dtp;
	struct host_config *c = &s->config;

	c->panel = mkd_surface_config(cfg);
	c->bottom = c->panel.location == MKD_PANEL_LOCATION_BOTTOM;
	c->integrated = mkd_flag(mkd_get(cfg, "integrated")) != 0;
	c->has_floatingness = mkd_get(cfg, "floatingness") != nil;
	c->coverage_needed = mkd_coverage_needed((CFDictionaryRef)cfg) != 0;
	dtp = mkd_get(cfg, "dockTilePlugins");
	mkd_dock_plugins_set_enabled(!dtp || mkd_flag(dtp));
}

/* The configuration a popup sees, as mkd_panel_bg_presentation_config
 * gives it: fullscreen panels never float, and an integrated floating panel
 * follows the current floating animation. */
static struct mkd_panel_config
host_popup_cfg(HS *s, const SPT *t)
{
	struct mkd_panel_config c = s->config.panel;

	if (t->fullscreen) {
		if (c.floating || s->config.has_floatingness) {
			c.floating = 0;
			c.floatingness = 0.0;
		}
	} else if (s->config.integrated && c.floating) {
		c.floatingness = mkd_panel_bg_floatingness();
	}
	return c;
}

static void
set_reveal(HS *s, size_t i, double v)
{
	if (s->panel_reveals && i < s->panel_reveal_count)
		s->panel_reveals[i] = v;
}

static void
clear_link(id *slot)
{
	if (*slot) {
		MV(*slot, "invalidate");
		mkd_assign(slot, nil);
	}
}

static void
pause_link(id link)
{
	if (link)
		MV1(link, "setPaused:", BOOL, YES);
}
static const struct mkd_panel_popup_ops host_popup_ops;
static void
host_order_out(id self, id w)
{
	HS *s = host_state(self);
	if (mkd_visible(w))
		mkd_panel_popup_dismiss(&s->popup);
	if (s->unoccluded_windows)
		MV1(s->unoccluded_windows, "removeObject:", id, w);
	MV1(w, "orderOut:", id, nil);
	mkd_panel_bg_set_visible(w, NO);
}

static void
host_stop_badges(HS *s)
{
	if (s->badges) {
		mkd_dock_badges_stop(s->badges);
		mkd_assign(&s->badges, nil);
	}
}

static void
host_clear_links(HS *s)
{
	clear_link(&s->floating_display_link);
	clear_link(&s->bottom_reveal_link);
	mkd_cancel_source(&s->floating_settle_source);
	s->floating_link_ticked = NO;
	s->bottom_reveal_motion = (PM){ 0, 0, 0 };
}

static pid_t
frontmost_pid(void)
{
	return apppid(MID(mkd_ws(), "frontmostApplication"));
}
static pid_t
host_finder_pid(HS *s)
{
	if (!s->finder_pid_valid) {
		s->finder_pid = apppid(first_obj(
			MSG1(id, CLS("NSRunningApplication"),
			     "runningApplicationsWithBundleIdentifier:", id,
			     STR("com.apple.finder"))));
		s->finder_pid_valid = YES;
	}
	return s->finder_pid;
}

static void
host_weak_run(MW *w, void (^fn)(id owner))
{
	id owner = mkd_weak_load(w);
	if (!owner)
		return;
	fn(owner);
	CFRelease(owner);
}
static void
host_bind_popup_prepare(id view, MW *w, enum mkd_popup_surface kind)
{
	MV1(view, "setPopupPrepare:", void (^)(pid_t, uint64_t),
	    ^(pid_t pid, uint64_t idv) {
	      host_weak_run(w, ^(id owner) {
		mkd_panel_popup_prepare_click(&host_state(owner)->popup, kind,
			                      pid, idv);
	      });
	    });
}
static void
host_bind_popup_open(id view, MW *w, enum mkd_popup_surface kind)
{
	MV1(view, "setPopupOpen:", BOOL(^)(id, double),
	    ^BOOL(id v, double ts) {
	      __block BOOL ok = NO;
	      host_weak_run(w, ^(id owner) {
		ok = mkd_panel_popup_open_local(
			     &host_state(owner)->popup, kind,
			     kind == MKD_PS_APP ?
				     (uint64_t)(uintptr_t)v :
				     (uint64_t)ML(v, "sourceWindow"),
			     v, ts) != 0;
	      });
	      return ok;
	    });
}

static void
host_weak_try(MW *w, const char *tag, void (^fn)(id owner))
{
	host_weak_run(w, ^(id owner) {
	  mkd_try_log(tag, ^{
	    fn(owner);
	  });
	});
}

static void
host_weak_try_rel(MW *w, const char *tag, void (^fn)(id owner))
{
	host_weak_try(w, tag, fn);
	mkd_weak_release(w);
}
static void
host_main_async(MW *weak_ref, const char *tag, void (^fn)(id owner))
{
	MW *w = mkd_weak_retain(weak_ref);
	dispatch_async(dispatch_get_main_queue(), ^{
	  host_weak_try_rel(w, tag, fn);
	});
}
static void
host_bg_work(HS *s, long qos, const char *bg_tag, const char *main_tag,
             void (^bg)(void), void (^on_main)(id owner),
             void (^cleanup)(void))
{
	MW *w = mkd_weak_retain(s->weak_self);
	dispatch_async(dispatch_get_global_queue(qos, 0), ^{
	  void *pool = objc_autoreleasePoolPush();
	  mkd_try_log(bg_tag, bg);
	  objc_autoreleasePoolPop(pool);
	  dispatch_async(dispatch_get_main_queue(), ^{
	    host_weak_try_rel(w, main_tag, on_main);
	    if (cleanup)
		    cleanup();
	  });
	});
}
static int
arm_timer(dispatch_source_t *slot, MW *w, const char *tag, int64_t ns,
          uint64_t leeway, void (^fn)(id owner))
{
	dispatch_time_t when = dispatch_time(DISPATCH_TIME_NOW, ns);
	if (!*slot) {
		MW *wr = mkd_weak_retain(w);
		dispatch_source_t src =
			dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0,
			                       0, dispatch_get_main_queue());
		if (!src) {
			mkd_weak_release(wr);
			return 0;
		}
		dispatch_source_set_event_handler(src, ^{
		  host_weak_try(wr, tag, fn);
		});
		dispatch_source_set_cancel_handler(src, ^{
		  mkd_weak_release(wr);
		});
		*slot = src;
		dispatch_source_set_timer(src, when, DISPATCH_TIME_FOREVER,
		                          leeway);
		dispatch_resume(src);
		return 1;
	}
	dispatch_source_set_timer(*slot, when, DISPATCH_TIME_FOREVER, leeway);
	return 1;
}
static void
host_compact_memory_now(void)
{
	int st = 0;

	mkd_dock_items_trim_caches();
	mkd_icon_task_manager_trim_caches();
	mkd_tray_applets_trim_caches();
	mkd_tray_item_view_trim_caches();
	mkd_panel_cache_clear();
	vm_purgable_control(mach_task_self(), 0, VM_PURGABLE_PURGE_ALL, &st);
	malloc_zone_pressure_relief(NULL, 0);
}
static void
host_compact_memory(id self, int64_t delay_ms)
{
	HS *s = host_state(self);
	arm_timer(&s->compact_source, s->weak_self, "compactMemory",
	          delay_ms * NSEC_PER_MSEC, 50 * NSEC_PER_MSEC, ^(id o) {
		    mkd_cancel_source(&host_state(o)->compact_source);
		    host_compact_memory_now();
		  });
}

static CGRect
dict_rect(id item, double dx)
{
	return CGRectMake(dx + mkd_double(mkd_get(item, "x")),
	                  mkd_double(mkd_get(item, "y")),
	                  mkd_double(mkd_get(item, "width")),
	                  mkd_double(mkd_get(item, "height")));
}

static double (*host_clock_fn)(void);
static double (*host_reveal_reader)(uint64_t, int);

void
mkd_panel_host_set_clock(double (*fn)(void))
{
	__atomic_store_n(&host_clock_fn, fn, __ATOMIC_RELEASE);
}

void
mkd_panel_host_set_reveal_reader(double (*fn)(uint64_t space, int refresh))
{
	__atomic_store_n(&host_reveal_reader, fn, __ATOMIC_RELEASE);
}

static double
host_now(void)
{
	double (*fn)(void) = __atomic_load_n(&host_clock_fn, __ATOMIC_ACQUIRE);

	return fn ? fn() : CACurrentMediaTime();
}

static BOOL
host_has_active_float_anim(HS *s)
{
	return mkd_panel_motion_active(s->floating_animation, host_now()) !=
	               0 ||
	       (s->floating_display_link &&
	        !MB(s->floating_display_link, "isPaused"));
}

static void
host_link_frame(id self, id link, const char *tag, void (^fn)(void))
{
	HS *s = host_state(self);
	if (!s->running || mkd_overview_active(&s->overview) ||
	    mkd_try_log(tag, fn))
		MV1(link, "setPaused:", BOOL, YES);
}
static void
ensure_panel_reveals(HS *s, size_t n)
{
	double *p;
	if (!s->panel_reveals)
		s->panel_reveal_cap = 0;
	if (n > s->panel_reveal_cap) {
		if (!(p = realloc(s->panel_reveals, n * sizeof(*p)))) {
			s->panel_reveal_count = 0;
			return;
		}
		s->panel_reveals = p;
		s->panel_reveal_cap = n;
	}
	if (n)
		memset(s->panel_reveals, 0, n * sizeof(*s->panel_reveals));
	s->panel_reveal_count = n;
}

static void
milestone(const char *name)
{
	const char *env = getenv("MKD_TIMING");
	if (env && *env)
		fprintf(stderr, "panel host %6.1f ms %s\n",
		        (mkd_uptime() - host_started) * 1000.0, name);
}

static void
host_need(int cond, const char *reason)
{
	if (!cond)
		mkd_raise(NSGenericException,
		           reason ? reason : "Panel host error");
}
static void __attribute__((format(printf, 2, 3)))
appendf(id mstr, const char *fmt, ...)
{
	char buf[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	MV1(mstr, "appendString:", id, STR(buf));
}

static SPT
space_target(id window)
{
	SPT t = { 0 };
	mkd_space_binding(window, &t);
	return t;
}
static CGRect
view_screen_rect(id win, id v)
{
	CGRect wf = MSG2(CGRect, v, "convertRect:toView:", CGRect,
	                 mkd_bounds(v), id, nil);
	return MSG1(CGRect, win, "convertRectToScreen:", CGRect, wf);
}
static BOOL
host_bg_update(HS *s, const double *poses, const char *ctx_msg)
{
	id bg_err = nil;
	if (poses)
		mkd_panel_bg_set_poses(s->background, poses,
		                        s->space_target_count);
	if (mkd_panel_bg_update(s->background, s->configuration,
	                         s->space_targets, s->space_target_count,
	                         s->windows, NO, &bg_err))
		return YES;
	fprintf(stderr, "Panel: %s failed: %s\n", ctx_msg,
	        mkd_cstr(bg_err) ? mkd_cstr(bg_err) : "unknown error");
	return NO;
}
static int
space_targets_match_frames(const SPT *a, size_t na, const SPT *b, size_t nb)
{
	size_t i;
	if (!mkd_space_targets_equal(a, na, b, nb))
		return 0;
	for (i = 0; i < na; i++)
		if (!CGRectEqualToRect(a[i].frame, b[i].frame))
			return 0;
	return 1;
}
static BOOL
host_targets_changed(HS *s, SPT **out_t, size_t *out_n)
{
	size_t n = 0;
	SPT *t = mkd_space_copy_targets(s->space_topology, &n, NO, NULL);
	BOOL ch = n && !space_targets_match_frames(t, n, s->space_targets,
	                                           s->space_target_count);
	if (out_t) {
		*out_t = t;
		*out_n = n;
	} else
		free(t);
	return ch;
}
static id
desktop_key_in(const SPT *t, size_t n, id topology)
{
	struct mkd_space_active act;
	size_t i;
	char key[48];
	mkd_space_active_init(&act, topology, t, n);
	for (i = 0; i < n; i++)
		if (!t[i].fullscreen &&
		    mkd_space_target_active(&t[i], &act)) {
			mkd_space_key(&t[i], key);
			return STR(key);
		}
	return STR("");
}
static id
child_with_id(id parent, id identifier)
{
	id subs = parent ? MID(parent, "subviews") : nil;
	unsigned long i, n = mkd_count(subs);
	for (i = 0; i < n; i++)
		if (mkd_eq(MID(mkd_at(subs, i), "identifier"), identifier))
			return mkd_at(subs, i);
	return nil;
}
static BOOL
append_placement(id list, id window, CGRect frame, id scale, id spacing,
                 id popup, id cell, int visible, BOOL applet)
{
	CFDictionaryRef p = mkd_layout_placement(
		(CFTypeRef)window, (CFTypeRef)mkd_rectval(frame),
		(CFTypeRef)scale, (CFTypeRef)spacing, (CFTypeRef)popup,
		(CFTypeRef)cell, visible, applet);
	if (!p)
		return NO;
	mkd_add(list, (id)p);
	CFRelease(p);
	return YES;
}
/* Poses match to the micro-unit, and agree on which panels are raised. */
static BOOL
host_poses_presented(HS *s, const double *poses, size_t count)
{
	size_t i;

	if (!s->poses_presented)
		return NO;
	if (!poses)
		count = 0;
	if (count != s->presented_count)
		return NO;
	for (i = 0; i < count; i++) {
		double a = poses[i], b = s->presented_poses[i];

		if ((a > 1e-6) != (b > 1e-6) || fabs(a - b) >= 5e-7)
			return NO;
	}
	return YES;
}

static void
host_remember_poses(HS *s, const double *poses, size_t count)
{
	if (!poses)
		count = 0;
	if (count > s->presented_cap) {
		double *grown =
			realloc(s->presented_poses, count * sizeof(*grown));
		if (!grown) {
			s->poses_presented = NO;
			return;
		}
		s->presented_poses = grown;
		s->presented_cap = count;
	}
	if (count)
		memcpy(s->presented_poses, poses, count * sizeof(*poses));
	s->presented_count = count;
	s->poses_presented = YES;
}
static MW *early_host_get(void);
static void early_host_set(MW *w);
static void host_cancel_status_startup_watch(id),
	host_schedule_build_windows(id), host_schedule_measure(id),
	host_schedule_reveal_measure(id), host_schedule_frame_refresh(id),
	host_schedule_floating_frame(id), host_post_source_layouts(id),
	host_post_status_layout(id), host_watch_applets(id),
	host_serve_dock(id), sync_bottom_reveal_timer(id),
	host_sync_reveal_settle(id), host_watch_running_apps(HS *);
static void host_layout_remote_tray(id, id), host_attach_status_owners(id, id),
	host_status_changed(id, id), host_layout_remote_menu(id, id, pid_t),
	host_release_idle_owner(id, pid_t), host_watch_owner(id, pid_t),
	host_close_windows(id, id, BOOL), host_reveal_space(id, SEL, uint64_t),
	host_display_reconfig_cb(CGDirectDisplayID,
	                         CGDisplayChangeSummaryFlags, void *);
static void host_schedule_update(id, int, BOOL, void (^)(id));
static void host_record_front(id, BOOL);
static void host_measure(id, SEL);
static void host_update_popup_edge(id, id, SPT, struct mkd_surface, double);
static BOOL host_position_reveal_window(id, size_t, id, SPT, double);
static double host_status_total(id);
static id host_tray_layout(id);

static int
host_cfg_floating(HS *s)
{
	return s->config.panel.floating != 0;
}
static void
host_stop_dock_session(HS *s)
{
	STOP_PTR(mkd_dock_session_stop, s->dock_session);
	STOP_PTR(mkd_owner_watch_stop, s->dock_watch);
	s->dock_pid = 0;
	s->dock_ready = NO;
}
static void
clear_bottom_reveal_timer(HS *s)
{
	id *mons[2] = { &s->bottom_global_monitor, &s->bottom_local_monitor };
	size_t i;
	clear_link(&s->bottom_reveal_link);
	s->bottom_reveal_motion = (PM){ 0, 0, 0 };
	if (s->config.bottom && s->panel_reveals)
		for (i = 0;
		     i < s->space_target_count && i < s->panel_reveal_count;
		     i++)
			if (s->space_targets[i].fullscreen)
				s->panel_reveals[i] = 0.0;
	for (i = 0; i < 2; i++)
		if (*mons[i]) {
			MV1(CLS("NSEvent"), "removeMonitor:", id, (*mons[i]));
			assign_owned(mons[i], nil);
		}
}
static void
clear_display_reconfig(HS *s)
{
	if (s->display_reconfig_registered) {
		CGDisplayRemoveReconfigurationCallback(
			host_display_reconfig_cb, s->display_reconfig_ctx);
		s->display_reconfig_registered = NO;
	}
	if (s->display_reconfig_ctx)
		STOP_PTR(mkd_weak_release, s->display_reconfig_ctx);
}
static void
host_stop_handles(id self, BOOL post_layouts)
{
	HS *s = host_state(self);
	id vals = s->owner_exits ? MID(s->owner_exits, "allValues") : nil;
	unsigned long i, n = mkd_count(vals);
	host_stop_dock_session(s);
	if (s->watching_apps) {
		MV2(mkd_ws(), "removeObserver:forKeyPath:", id, self, id,
		    STR("runningApplications"));
		s->watching_apps = NO;
	}
	if (s->watching_applets) {
		tray_applets_unwatch();
		s->watching_applets = NO;
	}
	STOP_PTR(mkd_status_launches_stop, s->status_launches);
	STOP_PTR(mkd_status_host_stop, s->tray_transport);
	for (i = 0; i < n; i++)
		mkd_owner_watch_stop(nsptr(mkd_at(vals, i)));
	if (s->owner_exits)
		MV(s->owner_exits, "removeAllObjects");
	mkd_cancel_source(&s->tray_pixel_source);
	if (post_layouts)
		host_post_source_layouts(self);
	clear_bottom_reveal_timer(s);
	mkd_cancel_source(&s->reveal_settle_source);
	mkd_cancel_source(&s->measure_throttle_source);
	mkd_cancel_source(&s->compact_source);
	mkd_cancel_source(&s->floating_settle_source);
	mkd_cancel_source(&s->wake_resync_source);
	mkd_cancel_source(&s->post_ready_source);
	s->measure_throttle_pending = NO;
	s->floating_link_ticked = NO;
	clear_display_reconfig(s);
	mkd_overview_stop(&s->overview);
	STOP_PTR(mkd_status_notice_stop, s->status_registrations);
	STOP_PTR(mkd_window_events_stop, s->window_events);
	STOP_PTR(mkd_window_moves_destroy, s->moves);
	STOP_PTR(mkd_reveal_events_stop, s->reveal_events);
	mkd_docking_clear(&s->docking);
	mkd_space_clear(&s->space_state);
}

static void
disarm_measure_throttle(HS *s)
{
	if (s->measure_throttle_source)
		dispatch_source_set_timer(s->measure_throttle_source,
		                          DISPATCH_TIME_FOREVER,
		                          DISPATCH_TIME_FOREVER, 0);
	s->measure_throttle_pending = NO;
}
static void
disarm_floating_settle(HS *s)
{
	if (s->floating_settle_source)
		dispatch_source_set_timer(s->floating_settle_source,
		                          DISPATCH_TIME_FOREVER,
		                          DISPATCH_TIME_FOREVER, 0);
}

static BOOL
host_coverage_eligible(HS *s, pid_t pid)
{
	id k = pid > 0 ? mkd_integer(pid) : nil, v;
	BOOL ok;
	if (!k)
		return NO;
	if ((v = dget(s->elig_cache, k)))
		return mkd_flag(v) != 0;
	ok = mkd_coverage_owner_eligible(pid) != 0;
	dset(s->elig_cache, k, mkd_boolean(ok));
	return ok;
}

static BOOL
host_needs_moves(HS *s)
{
	return (s->config.integrated && host_cfg_floating(s)) ||
	       s->config.coverage_needed;
}
static void
host_fire_move_measure(id owner, HS *s, double now)
{
	BOOL was_pending = s->updates.pending[MKD_UPDATE_MEASURE] != 0;
	s->measure_last_time = now;
	if (!was_pending)
		s->move_measure = YES;
	mkd_update_invalidate(&s->updates);
	host_schedule_update(owner, MKD_UPDATE_MEASURE, NO, ^(id o) {
	  host_measure(o, NULL);
	});
}
static void
host_window_moves(id owner)
{
	HS *s = host_state(owner);
	double now = host_now(), elapsed = now - s->measure_last_time;
	int64_t ns;
	if (!s->running)
		return;
	if (s->measure_last_time <= 0.0 ||
	    elapsed >= HOST_MEASURE_THROTTLE_SEC) {
		disarm_measure_throttle(s);
		return host_fire_move_measure(owner, s, now);
	}
	if (s->measure_throttle_pending)
		return;
	ns = (int64_t)((HOST_MEASURE_THROTTLE_SEC - elapsed) *
	               (double)NSEC_PER_SEC);
	if (!arm_timer(&s->measure_throttle_source, s->weak_self,
	               "throttledMeasure", ns, 4 * NSEC_PER_MSEC, ^(id o) {
			 HS *hs = host_state(o);
			 if (hs->running && hs->measure_throttle_pending)
				 disarm_measure_throttle(hs),
					 host_fire_move_measure(o, hs,
					                        host_now());
		       }))
		return host_fire_move_measure(owner, s, now);
	s->measure_throttle_pending = YES;
}
static void
host_sync_moves(HS *s, BOOL refresh)
{
	MW *w = s->weak_self;
	if (!s->running || !host_needs_moves(s)) {
		STOP_PTR(mkd_window_moves_destroy, s->moves);
		return;
	}
	if (s->moves) {
		if (refresh)
			host_watch_running_apps(s);
		return;
	}
	s->moves = mkd_window_moves_create(^{
	  host_weak_try(w, "windowMoves", ^(id o) {
	    host_window_moves(o);
	  });
	});
	host_watch_running_apps(s);
}

static void
clear_observers(HS *s)
{
	unsigned long i, n = mkd_count(s->observers);
	for (i = 0; i < n; i++) {
		id pair = mkd_at(s->observers, i);
		MV1(mkd_at(pair, 0), "removeObserver:", id, mkd_at(pair, 1));
	}
	mkd_assign(&s->observers, nil);
}

static void
reset_floating_motion(HS *s)
{
	double base = host_cfg_floating(s) ? 1.0 : 0.0;
	s->floating_animation = (PM){ base, base, 0 },
	mkd_panel_bg_set_floatingness(base);
}
static void
host_dealloc(id self, SEL cmd)
{
	HS *s = host_state(self);
	size_t i;
	mkd_panel_popup_teardown(&host_state(self)->popup);
	if (s->weak_self) {
		if (early_host_get() == s->weak_self)
			early_host_set(NULL);
		objc_storeWeak(&s->weak_self->target, nil);
		dispatch_async_f(dispatch_get_main_queue(), s->weak_self,
		                 weak_release_async);
		s->weak_self = NULL;
	}
	clear_link(&s->floating_display_link);
	host_cancel_status_startup_watch(self);
	clear_observers(s);
	host_stop_badges(s);
	host_stop_handles(self, NO);
	mkd_host_state_clear(&s->host_state);
	free(s->space_targets);
	free(s->panel_reveals);
	free(s->last_layouts);
	free(s->presented_poses);
	free(s->anim_poses);
	mkd_panel_bg_free(s->background);
	s->background = NULL;
	for (i = 0; i < LEN(host_slot_offs); i++)
		mkd_assign((char *)s + host_slot_offs[i], nil);
	MSUPER(void, self, CLS("NSObject"), cmd);
}
static id
host_init_root_cfg(id self, SEL cmd, id root, id configuration)
{
	static const struct {
		const char *k, *r, *d;
	} assets[3] = { { "panelAssets", "panel", "build/assets/panel" },
	                { "taskAssets", "tasks", "build/assets/tasks" },
	                { "tabbarAssets", "tabbar", "build/assets/tabbar" } };
	static const size_t dict_offs[] = {
		offsetof(HS, tray_surfaces),  offsetof(HS, tray_pixels),
		offsetof(HS, status_rebinds), offsetof(HS, owner_exits),
		offsetof(HS, menu_surfaces),  offsetof(HS, elig_cache)
	};
	HS *s;
	id config, path;
	char resolved[PATH_MAX], legacy[PATH_MAX];
	size_t i;
	(void)cmd;
	if (!(self = MSUPER(id, self, CLS("NSObject"), MKD_SEL("init"))))
		return nil;
	s = host_state(self);
	s->weak_self = mkd_weak_new(self);
	mkd_panel_popup_init(&s->popup, &host_popup_ops, self);
	config = configuration ? MID(configuration, "mutableCopy") :
	                         MC("NSMutableDictionary", "new");
	mkd_assign(&s->root, root);
	for (i = 0; i < LEN(assets); i++) {
		if (!(path = mkd_get_string(config, assets[i].k)))
			path = mkd_asset_dir(mkd_fsrep(root), assets[i].r,
			                     resolved, sizeof(resolved)) ?
			               STR(resolved) :
			               STR(assets[i].d);
		host_need(mkd_kind(path, "NSString") && mkd_length(path) > 0,
		          "theme asset directory must be a path");
		path = STR(mkd_asset_path(mkd_fsrep(path), legacy,
		                          sizeof(legacy)));
		mkd_put(config, assets[i].k,
		        MB(path, "isAbsolutePath") ?
		                path :
		                MSG1(id, root,
		                     "stringByAppendingPathComponent:", id,
		                     path));
	}
	assign_owned(&s->configuration, config);
	host_parse_config(s);
	reset_floating_motion(s);
	mkd_assign(&s->model, mkd_dock_items_create());
	assign_owned(&s->windows, MC("NSMutableArray", "new"));
	s->background = mkd_panel_bg_new();
	s->coordinates_status = YES;
	mkd_assign(&s->fade_sources, mkd_fade_sources_create());
	assign_owned(&s->source_layouts, create_source_layouts());
	for (i = 0; i < LEN(dict_offs); i++)
		assign_owned((id *)((char *)s + dict_offs[i]),
		             MC("NSMutableDictionary", "new"));
	mkd_assign(&s->unoccluded_windows,
	            MSG1(id, CLS("NSHashTable"), "hashTableWithOptions:",
	                 unsigned long, PTR_WEAK_POINTER));
	return self;
}

static char composition_key, panel_view_key, global_menu_left_key,
	tray_mirror_key, tray_mirror_snap_key, tray_highlight_key;

struct tray_highlight_box {
	struct mkd_tray_highlight *hl;
};

static struct runtime_class tray_highlight_box_type;

static struct tray_highlight_box *
tray_highlight_box_data(id obj)
{
	return mkd_class_data(obj, tray_highlight_box_type.offset);
}

static void
tray_highlight_box_dealloc(id self, SEL cmd)
{
	struct tray_highlight_box *b = tray_highlight_box_data(self);

	if (b->hl) {
		mkd_tray_highlight_free(b->hl);
		b->hl = NULL;
	}
	MSUPER(void, self, CLS("NSObject"), cmd);
}

static struct mkd_tray_highlight *
host_tray_highlight(id comp, int create)
{
	static const struct mkd_method_desc methods[] = {
		{ "dealloc", (IMP)tray_highlight_box_dealloc, "v@:" }
	};
	id box;

	if (!comp)
		return NULL;
	if (!(box = mkd_assoc(comp, &tray_highlight_key))) {
		id layer;

		if (!create || !(layer = MID(comp, "layer")))
			return NULL;
		if (!tray_highlight_box_type.type)
			tray_highlight_box_type.type = mkd_define_class(
				"NSObject", "MKDTrayHighlightBox_",
				sizeof(struct tray_highlight_box), methods, 1,
				&tray_highlight_box_type.offset);
		if (!tray_highlight_box_type.type ||
		    !(box = MID(MID((id)tray_highlight_box_type.type, "alloc"),
		                "init")))
			return NULL;
		tray_highlight_box_data(box)->hl =
			mkd_tray_highlight_new(layer);
		mkd_setassoc(comp, &tray_highlight_key, box);
		CFRelease(box);
	}
	return tray_highlight_box_data(box)->hl;
}

static id
host_active_tray_view(const struct mkd_active_popup *act, id comp)
{
	Class rv_cls;
	id subs;
	unsigned long i, n;

	if (!act || !comp ||
	    (act->kind != MKD_PS_TRAY && act->kind != MKD_PS_TRAY_LOCAL))
		return nil;
	rv_cls = mkd_tray_item_view_class();
	subs = MID(comp, "subviews");
	n = mkd_count(subs);
	for (i = 0; i < n; i++) {
		id c = mkd_at(subs, i);

		if (object_getClass(c) != rv_cls)
			continue;
		if (act->kind == MKD_PS_TRAY) {
			if (MSG(pid_t, c, "owner") == act->pid &&
			    (!act->has_id ||
			     (uint64_t)ML(c, "sourceWindow") == act->id))
				return c;
		} else if (mkd_tray_item_is_local_keyboard(c) &&
		           (!act->has_id ||
		            (uint64_t)ML(c, "sourceWindow") == act->id)) {
			return c;
		}
	}
	return nil;
}

static id
host_composition_in(id w)
{
	id comp;

	if (!w)
		return nil;
	if ((comp = mkd_assoc(w, &composition_key)))
		return comp;
	return child_with_id(MID(w, "contentView"),
	                     (id)CFSTR("makde.panel-body"));
}

static id
host_global_menu_in(id w)
{
	return w ? mkd_assoc(w, &global_menu_key) : nil;
}

static id
make_layer_view(CGRect f, const char *ident)
{
	id v = MSG1(id, MID(CLS("NSView"), "alloc"), "initWithFrame:", CGRect,
	            f);
	if (ident)
		MV1(v, "setIdentifier:", id, STR(ident));
	mkd_view_enable_layer(v);
	return v;
}
static void
host_foreach_win_rv(id win, void (^fn)(id v))
{
	Class rv_cls = mkd_tray_item_view_class();
	id comp = host_composition_in(win),
	   subs = comp ? MID(comp, "subviews") : nil;
	unsigned long i, n = mkd_count(subs);
	for (i = 0; i < n; i++) {
		id sub = mkd_at(subs, i);
		if (object_getClass(sub) == rv_cls)
			fn(sub);
	}
}

static void
host_foreach_rv(HS *s, void (^fn)(id v))
{
	unsigned long i, n = mkd_count(s->windows);
	for (i = 0; i < n; i++)
		host_foreach_win_rv(mkd_at(s->windows, i), fn);
}
static id
host_ensure_global_menu_in(id self, id window)
{
	HS *s = host_state(self);
	id fb = host_global_menu_in(window), comp, fg, ln;
	if (fb || !window || !(comp = host_composition_in(window)))
		return fb;
	fb = MSG1(id, MID((id)mkd_global_menu_widget_class(), "alloc"),
	          "initWithFrame:", CGRect, mkd_bounds(comp));
	mkd_view_enable_layer(fb);
	mkd_setassoc(window, &global_menu_key, fb);
	MV1(fb, "setFont:", id, mkd_surface_font(s->configuration));
	fg = host_text_color(s);
	MV1(fb, "setForeground:", id, fg);
	MV1(fb, "setHighlightedText:", id, mkd_applet_hover_foreground(fg));
	ln = mkd_assoc(window, &global_menu_left_key);
	MV1(fb, "setContentLeft:", CGFloat, (ln ? mkd_double(ln) : 0.0));
	host_bind_popup_prepare(fb, s->weak_self, MKD_PS_MENU);
	MV1(comp, "addSubview:", id, fb);
	CFRelease(fb);
	return fb;
}
static id
host_view_in(id self, SEL cmd, id window)
{
	id view, comp, subs;
	Class pv_cls;
	unsigned long i, n;

	(void)self;
	(void)cmd;
	if (!window)
		return nil;
	if ((view = mkd_assoc(window, &panel_view_key)))
		return view;
	comp = host_composition_in(window);
	subs = comp ? MID(comp, "subviews") : nil;
	pv_cls = mkd_panel_preview_class();
	n = mkd_count(subs);
	for (i = 0; i < n; i++)
		if (MSG1(BOOL, mkd_at(subs, i), "isKindOfClass:", id,
		         (id)pv_cls))
			return mkd_at(subs, i);
	return nil;
}
static void
host_sync_tray_highlight_win(id self, id window, int animate)
{
	HS *s = host_state(self);
	id view = host_view_in(self, NULL, window);
	id comp = host_composition_in(window), match, ta;
	struct mkd_tray_highlight *hl;
	const char *dir;

	if (!view || !comp || !s->space_target_count ||
	    space_target(window).display != s->space_targets[0].display)
		return;
	if (mkd_panel_preview_is_mirror(view)) {
		if ((hl = host_tray_highlight(comp, 0)))
			mkd_tray_highlight_update(hl, CGRectZero, 0, 0);
		return;
	}
	match = host_active_tray_view(&s->popup.active, comp);
	if (!(hl = host_tray_highlight(comp, match != nil)))
		return;
	ta = mkd_get_string(s->configuration, "tabbarAssets");
	dir = ta ? mkd_fsrep(ta) : NULL;
	mkd_tray_highlight_set_theme(hl, dir, !s->config.bottom,
	                             MD(window, "backingScaleFactor"));
	if (match) {
		struct mkd_panel_insets fxm =
			mkd_panel_bg_fixed_margins(s->configuration, NULL);
		CGRect fr = mkd_tray_highlight_rect(mkd_frame(match),
		                                    mkd_bounds(comp), fxm.left,
		                                    fxm.right);

		mkd_tray_highlight_update(hl, fr, 1, animate);
	} else {
		mkd_tray_highlight_update(hl, CGRectZero, 0, animate);
	}
}
static id
host_current_window(id self, SPT *out)
{
	HS *s = host_state(self);
	struct mkd_space_active act;
	unsigned long i, n = mkd_count(s->windows);
	mkd_space_active_init(&act, s->space_topology, s->space_targets,
	                       s->space_target_count);
	for (i = 0; i < n; i++) {
		id w = mkd_at(s->windows, i);
		SPT t = space_target(w);
		if (!mkd_space_target_active(&t, &act))
			continue;
		if (out)
			*out = t;
		return w;
	}
	return nil;
}

static id
host_surface_port(id map, pid_t pid)
{
	id f = first_obj(dget(map, mkd_integer(pid))),
	   p = f ? mkd_get(f, "port") : nil;
	return mkd_kind(p, "NSString") ? p : nil;
}
static double *
host_poses_into(id self, double now, double **buf, size_t *cap)
{
	HS *s = host_state(self);
	size_t n = s->space_target_count;
	if (!n)
		return NULL;
	if (n > *cap) {
		double *p = realloc(*buf, n * sizeof(*p));
		if (!p)
			return NULL;
		*buf = p;
		*cap = n;
	}
	mkd_host_poses(&s->docking, s->space_targets, n, s->floating_animation,
	               now, host_cfg_floating(s), *buf);
	return *buf;
}
static BOOL
host_poses_current(id self, double now)
{
	HS *s = host_state(self);
	double *poses =
		host_poses_into(self, now, &s->anim_poses, &s->anim_poses_cap);
	return host_poses_presented(s, poses, s->space_target_count);
}
static double *
host_copy_poses_at(id self, double now)
{
	HS *s = host_state(self);
	double *poses = s->space_target_count ?
	                        calloc(s->space_target_count, sizeof(*poses)) :
	                        NULL;
	if (poses)
		mkd_host_poses(&s->docking, s->space_targets,
		                s->space_target_count, s->floating_animation,
		                now, host_cfg_floating(s), poses);
	return poses;
}
static void
host_close_windows(id self, id windows, BOOL finish_menu)
{
	HS *s = host_state(self);
	unsigned long i, n = mkd_count(windows);
	for (i = 0; i < n; i++) {
		id w = mkd_at(windows, i), fb = host_global_menu_in(w), v, ta;
		if (s->unoccluded_windows)
			MV1(s->unoccluded_windows, "removeObject:", id, w);
		if (fb) {
			MV1(fb, "setPopupPrepare:", void (^)(pid_t, uint64_t),
			    nil);
			MV(fb, "clear");
		}
		if (!finish_menu)
			MV1(w, "setIdentifier:", id, nil);
		host_foreach_win_rv(w, ^(id rv) {
		  MV1(rv, "setPopupPrepare:", void (^)(pid_t, uint64_t), nil);
		  MV1(rv, "setPopupOpen:", BOOL(^)(id, double), nil);
		});
		if ((v = host_view_in(self, NULL, w))) {
			id comp = host_composition_in(w);
			if (comp)
				mkd_setassoc(comp, &tray_highlight_key, nil);
			if ((ta = MID(v, "iconTaskManager"))) {
				MV1(ta, "setPopupOpen:", BOOL(^)(id, double),
				    nil);
				MV1(ta, "setPopupPrepare:", void (^)(id), nil);
			}
			MV(v, "stop");
		}
		MV(w, "close");
	}
}
static double
host_effective_reveal(HS *s, size_t i, BOOL active, int refresh)
{
	SPT target;
	char key[48];
	double v;
	double (*reader)(uint64_t, int);
	if (!s || i >= s->space_target_count)
		return 0.0;
	target = s->space_targets[i];
	if (!target.fullscreen)
		return 1.0;
	if (!active)
		return 0.0;
	if (s->config.bottom) {
		if (mkd_get(s->configuration, "fullscreenReveal") &&
		    !mkd_flag(mkd_get(s->configuration, "fullscreenReveal")))
			return 0.0;
		v = fmin(fmax(mkd_panel_motion_value(s->bottom_reveal_motion,
		                                     host_now()),
		              0.0),
		         1.0);
		if (s->bottom_reveal_motion.target > 0.0)
			v = fmax(v, 1e-6);
		return isfinite(v) && v > 0.0 ? v : 0.0;
	}
	reader = __atomic_load_n(&host_reveal_reader, __ATOMIC_ACQUIRE);
	if (reader) {
		v = reader(target.space, refresh ? 1 : 0);
	} else {
		mkd_space_key(&target, key);
		v = mkd_space_reveal_default(&s->space_state, key,
		                             target.space, refresh ? 1 : 0,
		                             0.0);
	}
	return isfinite(v) && v > 0.0 ? v : 0.0;
}

static void
host_refresh_mat(id w)
{
	mkd_panel_material_refresh(MID(w, "contentView"));
}
static BOOL
host_apply_panel_visibility(id self, id window, const SPT *target,
                            BOOL on_space, double reveal, BOOL defer_order,
                            id order_in, id order_out)
{
	HS *s = host_state(self);
	BOOL want = isfinite(reveal) && reveal > 0.0 &&
	            (!target || !target->fullscreen || on_space);
	BOOL visible;
	if (!window)
		return NO;
	mkd_panel_bg_set_visible(
		window, want && (on_space || !target || !target->fullscreen));
	visible = mkd_visible(window);
	if (!want) {
		if (s->unoccluded_windows)
			MV1(s->unoccluded_windows, "removeObject:", id,
			    window);
		if (!visible)
			return NO;
		return defer_order && order_out ? mkd_add(order_out, window) :
		                                  host_order_out(self, window),
		       YES;
	}
	if (visible)
		return NO;
	if (defer_order && order_in)
		mkd_add(order_in, window);
	else {
		host_refresh_mat(window);
		MV(window, "displayIfNeeded");
		MV(CLS("CATransaction"), "flush");
		MV(window, "orderFrontRegardless");
		if (on_space && s->unoccluded_windows)
			mkd_add(s->unoccluded_windows, window);
	}
	return YES;
}
#define host_set_vis(self, w, t, on, rv) \
        host_apply_panel_visibility((self), (w), (t), (on), (rv), NO, nil, nil)
static void
set_window_input_region(id window, CGRect body)
{
	long wnum = window ? mkd_winnum(window) : 0;
	CGRect wf;
	if (wnum <= 0)
		return;
	wf = mkd_frame(window);
	if (mkd_panel_input_region(
		    (uint32_t)wnum,
		    CGRectMake(CGRectGetMinX(body),
		               CGRectGetHeight(wf) - CGRectGetMaxY(body),
		               CGRectGetWidth(body), CGRectGetHeight(body))))
		fprintf(stderr,
		        "Panel: cannot set input region for window %ld\n",
		        wnum);
}
static void
ensure_display_link(id self, id *slot, SEL sel)
{
	if (!*slot) {
		id win = host_current_window(self, NULL),
		   screen = win ? MID(win, "screen") : nil;
		if (!screen && !(screen = MC("NSScreen", "mainScreen")) &&
		    !(screen = first_obj(mkd_screens())))
			return;
		mkd_assign(slot, MSG2(id, screen,
		                      "displayLinkWithTarget:selector:", id,
		                      self, SEL, sel));
		MV2(*slot, "addToRunLoop:forMode:", id,
		    MC("NSRunLoop", "mainRunLoop"), id, NSRunLoopCommonModes);
	}
	MV1((*slot), "setPaused:", BOOL, NO);
}
static void
host_update_occlusion(id self, id window)
{
	HS *s = host_state(self);
	SPT target;
	unsigned long idx;
	BOOL visible;
	if (!window)
		return;
	target = space_target(window);
	idx = IDX_OF(s->windows, window);
	if (target.fullscreen) {
		BOOL on_space = HOST_CUR(s, &target);
		double rv = s->panel_reveals && idx < s->panel_reveal_count ?
		                    s->panel_reveals[idx] :
		                    0.0;
		if (!on_space || !(isfinite(rv) && rv > 0.0)) {
			set_reveal(s, idx, 0.0);
			if (host_set_vis(self, window, &target, on_space,
			                 0.0)) {
				mkd_space_reveals_invalidate(&s->space_state);
				host_post_source_layouts(self);
			}
			return;
		}
	}
	visible = mkd_visible(window) &&
	          (MSG(unsigned long, window, "occlusionState") &
	           OCCLUSION_VISIBLE) != 0;
	if (visible == (mkd_has(s->unoccluded_windows, window) != 0))
		return;
	mkd_panel_bg_set_visible(
		window, target.fullscreen ? visible : mkd_visible(window));
	if (visible)
		mkd_add(s->unoccluded_windows, window);
	else
		MV1(s->unoccluded_windows, "removeObject:", id, window);
}
static id
host_fade_windows(id self, SEL cmd)
{
	HS *s = host_state(self);
	struct mkd_space_active act;
	id res = MC("NSMutableString", "string");
	uint64_t current = 0;
	unsigned long i, n = mkd_count(s->windows);
	mkd_space_active_init(&act, s->space_topology, s->space_targets,
	                       s->space_target_count);
	for ((void)cmd, i = 0; i < n; i++) {
		id window = mkd_at(s->windows, i);
		SPT target = space_target(window);
		if (s->space_target_count &&
		    target.display == s->space_targets[0].display &&
		    mkd_space_target_active(&target, &act))
			current = target.parent;
		appendf(res, "%u %llu\n", (uint32_t)mkd_winnum(window),
		        (unsigned long long)target.parent);
	}
	if (s->running)
		MV1(res, "appendString:", id,
		    mkd_fade_sources_windows(s->fade_sources, current));
	return res;
}
static void
host_publish_fade_windows(id self, SEL cmd)
{
	HS *s = host_state(self);
	id data;
	if ((void)cmd, !s->owns_session_endpoint)
		return;
	mkd_fade_sources_set_pending(s->fade_sources, 1);
	if ((data = mkd_ns_utf8(host_fade_windows(self, NULL))) &&
	    mkd_fade_channel_publish(MSG(const char *, data, "bytes"),
	                              MSG(size_t, data, "length")))
		mkd_fade_sources_set_pending(s->fade_sources, 0);
}
static id
host_primary_window_for_display(HS *s, uint32_t display)
{
	unsigned long i, n = mkd_count(s->windows);
	id first = nil;

	for (i = 0; i < n && i < s->space_target_count; i++) {
		id w = mkd_at(s->windows, i), v;
		if (s->space_targets[i].display != display)
			continue;
		if (!first)
			first = w;
		v = host_view_in(nil, NULL, w);
		if (v && !mkd_panel_preview_is_mirror(v))
			return w;
	}
	return first;
}

static void
host_bind_icon_task_manager(id self, id view)
{
	HS *s = host_state(self);
	MW *weak_host = s->weak_self;
	id ta = view ? MID(view, "iconTaskManager") : nil;

	if (!ta)
		return;
	host_bind_popup_open(ta, weak_host, MKD_PS_APP);
	MV1(ta, "setPopupPrepare:", void (^)(id), ^(id btn) {
	  (void)btn;
	  host_weak_run(weak_host, ^(id owner) {
	    mkd_panel_popup_record_click(&host_state(owner)->popup, 0.0);
	    mkd_panel_popup_dismiss(&host_state(owner)->popup);
	  });
	});
}

static id
host_tray_mirror_layer(id comp, BOOL create)
{
	id ml = mkd_assoc(comp, &tray_mirror_key);

	if (!ml && create) {
		id cl = MID(comp, "layer");
		if (cl) {
			ml = mkd_view_make_layer();
			MV1(cl, "addSublayer:", id, ml);
			mkd_setassoc(comp, &tray_mirror_key, ml);
		}
	}
	return ml;
}

struct display_primary {
	uint32_t display;
	id win;
};

static size_t
host_collect_primaries(HS *s, struct display_primary *out, size_t cap)
{
	unsigned long i, n = mkd_count(s->windows);
	size_t count = 0, j;

	for (i = 0; i < n && i < s->space_target_count; i++) {
		uint32_t disp = s->space_targets[i].display;
		id w = mkd_at(s->windows, i), v;
		int primary;

		if (!disp)
			continue;
		v = host_view_in(nil, NULL, w);
		primary = v && !mkd_panel_preview_is_mirror(v);
		for (j = 0; j < count && out[j].display != disp; j++)
			;
		if (j == count) {
			if (count < cap) {
				out[count].display = disp;
				out[count].win = w;
				count++;
			}
		} else if (primary) {
			out[j].win = w;
		}
	}
	return count;
}

static id
host_lookup_primary(HS *s, const struct display_primary *prims, size_t nprims,
                    uint32_t display)
{
	size_t i;

	if (!display)
		return nil;
	for (i = 0; i < nprims; i++)
		if (prims[i].display == display)
			return prims[i].win;
	return host_primary_window_for_display(s, display);
}

struct tray_mirror_snap {
	unsigned long gen;
	id primary;
	CGRect bounds;
	double right;
	uint8_t full_synced, hidden;
};

static void
host_sync_tray_mirror(id self, id window, id primary_window, BOOL anim_only)
{
	HS *s = host_state(self);
	id view = host_view_in(self, NULL, window);
	id comp = host_composition_in(window);
	id pcomp = primary_window ? host_composition_in(primary_window) : nil;
	id ml, dsubs, items;
	struct tray_mirror_snap *snap;
	Class rv_cls = mkd_tray_item_view_class();
	CGRect bounds;
	double right = view ? MD(view, "trayRight") : 0.0;
	unsigned long i, ni, have, need = 0;

	if (!view || !comp || !s->space_target_count ||
	    space_target(window).display != s->space_targets[0].display)
		return;
	snap = mkd_assoc_pod(comp, &tray_mirror_snap_key, sizeof(*snap), 1);
	if (!pcomp || primary_window == window) {
		if ((ml = host_tray_mirror_layer(comp, NO)) &&
		    !MB(ml, "isHidden"))
			MV1(ml, "setHidden:", BOOL, YES);
		if (snap) {
			snap->hidden = 1;
			snap->full_synced = 0;
		}
		return;
	}
	items = host_tray_layout(self);
	ni = mkd_count(items);
	ml = host_tray_mirror_layer(comp, ni > 0);
	if (!ml)
		return;
	if (!ni) {
		if (!MB(ml, "isHidden"))
			MV1(ml, "setHidden:", BOOL, YES);
		if (snap) {
			snap->hidden = 1;
			snap->full_synced = 0;
		}
		return;
	}
	bounds = mkd_bounds(comp);
	if (snap && !snap->hidden && snap->primary == primary_window &&
	    snap->gen == s->tray_mirror_gen &&
	    CGRectEqualToRect(snap->bounds, bounds) && snap->right == right &&
	    (anim_only || snap->full_synced))
		return;
	mkd_set_frame_if(ml, bounds);
	if (MB(ml, "isHidden"))
		MV1(ml, "setHidden:", BOOL, NO);
	dsubs = MID(ml, "sublayers");
	have = mkd_count(dsubs);
	for (i = 0; i < ni; i++) {
		id item = mkd_at(items, i), key = mkd_get(item, "key"), rv, dl;
		CGRect rf = dict_rect(item, right);

		rv = key ? mkd_panel_child(pcomp, key, NULL) : nil;
		if (!rv || object_getClass(rv) != rv_cls)
			continue;
		if (need < have) {
			dl = mkd_at(dsubs, need);
		} else {
			dl = mkd_view_make_layer();
			MV1(ml, "addSublayer:", id, dl);
			dsubs = MID(ml, "sublayers");
			have = mkd_count(dsubs);
		}
		if (anim_only)
			mkd_set_frame_if(dl, rf);
		else
			mkd_tray_item_view_mirror_to_layer(rv, dl, rf);
		need++;
	}
	while (have > need) {
		have--;
		MV(mkd_at(dsubs, have), "removeFromSuperlayer");
	}
	if (snap) {
		snap->gen = s->tray_mirror_gen;
		snap->primary = primary_window;
		snap->bounds = bounds;
		snap->right = right;
		snap->hidden = 0;
		snap->full_synced = anim_only ? 0 : 1;
	}
}

static void
host_refresh_tray_mirrors(id self)
{
	HS *s = host_state(self);
	uint32_t d0;
	id dp0;
	unsigned long i, n;

	if (!s->running || !s->space_target_count)
		return;
	d0 = s->space_targets[0].display;
	dp0 = d0 ? host_primary_window_for_display(s, d0) : nil;
	if (!dp0)
		return;
	n = mkd_count(s->windows);
	for (i = 0; i < n && i < s->space_target_count; i++) {
		id w = mkd_at(s->windows, i);
		if (w != dp0 && s->space_targets[i].display == d0)
			host_sync_tray_mirror(self, w, dp0, NO);
	}
}

static void
host_move_tray_views(id self, id from_win, id to_win)
{
	HS *s = host_state(self);
	id fcomp = host_composition_in(from_win);
	id tcomp = host_composition_in(to_win);
	id ml;

	if (!fcomp || !tcomp || fcomp == tcomp)
		return;
	if ((ml = host_tray_mirror_layer(tcomp, NO)))
		MV1(ml, "setHidden:", BOOL, YES);
	mkd_panel_transfer_children(fcomp, tcomp, "tray/");
	mkd_panel_tray_changed(fcomp, nil, CGRectZero, nil);
	mkd_panel_tray_changed(tcomp, nil, CGRectZero, nil);
	s->tray_mirror_gen++;
	host_sync_tray_highlight_win(self, from_win, 0);
	host_sync_tray_highlight_win(self, to_win, 0);
}

static void
host_ensure_primary_views(id self, const struct mkd_space_active *act,
                          id extra_pool)
{
	HS *s = host_state(self);
	unsigned long i, j, n = mkd_count(s->windows);
	uint32_t seen[16];
	size_t nseen = 0, si;

	for (i = 0; i < n && i < s->space_target_count; i++) {
		uint32_t disp = s->space_targets[i].display;
		id primary_win = nil, old_win = nil, pview, oview;

		for (si = 0; si < nseen && seen[si] != disp; si++)
			;
		if (si < nseen)
			continue;
		if (nseen < LEN(seen))
			seen[nseen++] = disp;
		for (j = 0; j < n && j < s->space_target_count; j++) {
			SPT t = s->space_targets[j];
			if (t.display != disp)
				continue;
			if (mkd_space_target_active(&t, act) &&
			    (!t.fullscreen || (j < s->panel_reveal_count &&
			                       s->panel_reveals[j] > 0.0))) {
				primary_win = mkd_at(s->windows, j);
				break;
			}
			if (!primary_win && !t.fullscreen)
				primary_win = mkd_at(s->windows, j);
		}
		if (!primary_win)
			primary_win = mkd_at(s->windows, i);
		for (j = 0; j < n && j < s->space_target_count; j++) {
			id w = mkd_at(s->windows, j), v;
			if (s->space_targets[j].display != disp)
				continue;
			v = host_view_in(self, NULL, w);
			if (v && !mkd_panel_preview_is_mirror(v)) {
				old_win = w;
				break;
			}
		}
		if (!old_win && extra_pool) {
			unsigned long ne = mkd_count(extra_pool);
			for (j = 0; j < ne; j++) {
				id w = mkd_at(extra_pool, j), v;
				if (space_target(w).display != disp)
					continue;
				v = host_view_in(self, NULL, w);
				if (v && !mkd_panel_preview_is_mirror(v)) {
					old_win = w;
					break;
				}
			}
		}
		pview = host_view_in(self, NULL, primary_win);
		if (old_win && old_win != primary_win) {
			oview = host_view_in(self, NULL, old_win);
			mkd_panel_preview_transfer_interactive(oview, pview);
			if (s->space_target_count &&
			    disp == s->space_targets[0].display)
				host_move_tray_views(self, old_win,
				                     primary_win);
		} else if (pview && mkd_panel_preview_is_mirror(pview)) {
			mkd_panel_preview_promote_interactive(pview, s->root);
			host_bind_icon_task_manager(self, pview);
		}
		if (s->space_target_count &&
		    disp == s->space_targets[0].display) {
			id ml = host_tray_mirror_layer(
				host_composition_in(primary_win), NO);
			if (ml)
				MV1(ml, "setHidden:", BOOL, YES);
		}
	}
}

static void
host_layout_primary_content(id self, id window, id view, CGRect cbounds,
                            uint32_t display, uint32_t d0, double status_total,
                            pid_t owner, double *content_time,
                            double *remote_time)
{
	HS *s = host_state(self);
	id ta, fb;
	double t0 = content_time ? host_now() : 0.0, menu_end = 0.0;

	if ((ta = MID(view, "iconTaskManager"))) {
		MV1(ta, "setActivePID:", id, mkd_integer(owner));
		MV1(ta, "setTopEdge:", BOOL, (!s->config.bottom));
	}
	fb = host_global_menu_in(window);
	MV1(view, "setMenuEnd:", CGFloat,
	    (mkd_host_menu_end_get(&s->host_state, owner, &menu_end) &&
	                     menu_end > 0.0 ?
	             menu_end :
	             (fb ? MD(fb, "menuEnd") : 0.0)));
	MV1(view, "setStatusWidth:", CGFloat,
	    display == d0 ? status_total : 0.0);
	MV(view, "layoutSubtreeIfNeeded");
	if (content_time)
		*content_time += host_now() - t0;
	if (remote_time)
		t0 = host_now();
	host_layout_remote_tray(self, window);
	host_layout_remote_menu(self, window, owner);
	if (remote_time)
		*remote_time += host_now() - t0;
	if ((fb = host_global_menu_in(window))) {
		CGRect ff = cbounds;
		ff.origin.x = MD(view, "menuStart") - MD(fb, "contentLeft");
		ff.size.width = fmax(0.0, (double)CGRectGetMaxX(cbounds) -
		                                  ff.origin.x);
		mkd_set_frame_if(fb, ff);
	}
}

static BOOL
host_needs_primary_promotion(id self, const struct mkd_space_active *act)
{
	HS *s = host_state(self);
	unsigned long i, nwin = mkd_count(s->windows);

	for (i = 0; i < nwin && i < s->space_target_count; i++) {
		SPT t = s->space_targets[i];
		id w, v;

		if (!mkd_space_target_active(&t, act))
			continue;
		if (t.fullscreen &&
		    !(s->panel_reveals && i < s->panel_reveal_count &&
		      s->panel_reveals[i] > 0.0))
			continue;
		w = mkd_at(s->windows, i);
		v = host_view_in(self, NULL, w);
		if (v && mkd_panel_preview_is_mirror(v))
			return YES;
	}
	return NO;
}

static void
host_promote_primary_views(id self, const struct mkd_space_active *act)
{
	HS *s = host_state(self);
	struct display_primary old_prims[16], new_prims[16];
	size_t nold, nnew, pi;
	unsigned long i, nwin = mkd_count(s->windows);
	uint32_t d0;
	id dp0;
	double status_total;
	int pass;

	nold = host_collect_primaries(s, old_prims, LEN(old_prims));
	for (pi = 0; pi < nold; pi++) {
		id ov = host_view_in(self, NULL, old_prims[pi].win);
		if (!ov || mkd_panel_preview_is_mirror(ov))
			old_prims[pi].win = nil;
	}
	mkd_tx_begin();
	host_ensure_primary_views(self, act, nil);
	nnew = host_collect_primaries(s, new_prims, LEN(new_prims));
	d0 = s->space_target_count ? s->space_targets[0].display : 0;
	dp0 = host_lookup_primary(s, new_prims, nnew, d0);
	status_total = host_status_total(self);
	for (pass = 0; pass < 2; pass++)
		for (i = 0; i < nwin && i < s->space_target_count; i++) {
			id w = mkd_at(s->windows, i), comp, view;
			id old_prim = nil;
			SPT t = s->space_targets[i];
			BOOL is_mirror;
			char target_key[48];
			pid_t owner;

			view = host_view_in(self, NULL, w);
			if (!view)
				continue;
			is_mirror = mkd_panel_preview_is_mirror(view) != 0;
			for (pi = 0; pi < nold; pi++)
				if (old_prims[pi].display == t.display) {
					old_prim = old_prims[pi].win;
					break;
				}
			if (pass == 0) {
				CGRect body, cbounds;

				if (is_mirror || w == old_prim)
					continue;
				if (!(comp = host_composition_in(w)))
					continue;
				body = mkd_panel_bg_panel_frame(s->background,
				                                i);
				if (!CGRectIsEmpty(body) &&
				    !CGRectEqualToRect(mkd_frame(comp), body))
					mkd_setframe(comp, body);
				set_window_input_region(w, mkd_frame(comp));
				cbounds = mkd_bounds(comp);
				mkd_set_frame_if(view, cbounds);
				mkd_space_key(&t, target_key);
				owner = mkd_space_owner(&s->space_state,
				                        target_key);
				host_layout_primary_content(
					self, w, view, cbounds, t.display, d0,
					status_total, owner, NULL, NULL);
				MV(MID(w, "contentView"), "displayIfNeeded");
			} else {
				id pw, pv;

				if (!is_mirror || w != old_prim)
					continue;
				pw = host_lookup_primary(s, new_prims, nnew,
				                         t.display);
				pv = pw ? host_view_in(self, NULL, pw) : nil;
				mkd_space_key(&t, target_key);
				owner = mkd_space_owner(&s->space_state,
				                        target_key);
				if (pv && pv != view)
					mkd_panel_preview_sync_mirror(view, pv,
					                              owner);
				host_sync_tray_mirror(self, w, dp0, NO);
			}
		}
	mkd_tx_commit();
}

static void
append_tray_report(id window, id trays, double top, unsigned long *tray_l,
                   unsigned long *raster_l, unsigned long *applet_l)
{
	host_foreach_win_rv(window, ^(id child) {
	  id cid = MID(child, "identifier");
	  if (PREFIX(cid, "tray/")) {
		  CGRect f = view_screen_rect(window, child);
		  const char *sh;
		  (*tray_l)++;
		  *raster_l += (MID(child, "pixels") != nil);
		  *applet_l += MB(child, "hasWidgetLayer") != 0;
		  appendf(trays, " %s={%g,%g %gx%g}", mkd_cstr(cid),
		          f.origin.x, top - CGRectGetMaxY(f), f.size.width,
		          f.size.height);
		  if (MID(child, "applet"))
			  sh = MSG(const char *, child, "appletShown"),
			  appendf(trays, "=%s", sh ? sh : "");
	  }
	});
}
static id
host_status(id self, SEL cmd)
{
	HS *s = host_state(self);
	id report = MC("NSMutableString", "string");
	double *poses = host_copy_poses_at(self, host_now());
	struct display_primary prims[16];
	size_t nprims = host_collect_primaries(s, prims, LEN(prims));
	id first_scr = first_obj(mkd_screens());
	CGFloat top = first_scr ? CGRectGetMaxY(mkd_frame(first_scr)) : 0.0;
	unsigned long i, nwin = mkd_count(s->windows),
			 nscr = mkd_count(s->screens);
	(void)cmd;
	appendf(report,
	        "PASS: panel host replies; pid=%d space=%llu front=%d "
	        "overview=%d\n",
	        getpid(), (unsigned long long)mkd_native_space(),
	        frontmost_pid(), mkd_overview_active(&s->overview));
	{
		id docks = MSG1(id, CLS("NSRunningApplication"),
		                "runningApplicationsWithBundleIdentifier:", id,
		                STR("com.apple.dock"));
		appendf(report,
		        "  nativeDock=%s pid=%d replacement=%s "
		        "appDockMenus=%zu\n",
		        mkd_count(docks) ? "running" : "stopped",
		        apppid(first_obj(docks)),
		        s->dock_ready ? "retired" : "pending",
		        mkd_app_menu_port_count());
	}
	appendf(report, "  animationFrames=%lu animationMaxMs=%.3f\n",
	        s->animation_frames, s->animation_max * 1000.0);
	for (i = 0; i < nwin && i < nscr && i < s->space_target_count; i++) {
		id window = mkd_at(s->windows, i),
		   scr = mkd_at(s->screens, i), view;
		uint32_t display = mkd_screen_display(scr);
		CGRect win_frame = mkd_frame(window);
		SPT t = s->space_targets[i];
		struct mkd_surface surf =
			mkd_surface_for(s->configuration, mkd_frame(scr),
			                 t.fullscreen, poses ? poses[i] : 0.0);
		unsigned long tray_l = 0, menu_l = 0, raster_l = 0,
			      applet_l = 0;
		id trays = MC("NSMutableString", "string");
		appendf(report,
		        "  display=%u space=%llu visible=%d onSpace=%d "
		        "fullscreen=%d wall=%llu frame=%s pose=%g\n"
		        "    panelHeight=%g nativeMenuHeight=%d docked=%d "
		        "dockings=%lu coverageNotices=%lu watchedApps=%zu "
		        "windowSnapshots=%lu\n",
		        display, (unsigned long long)t.parent,
		        (int)mkd_visible(window),
		        (int)MB(window, "isOnActiveSpace"), t.fullscreen,
		        (unsigned long long)(t.fullscreen ? t.space : 0),
		        mkd_cstr(NSStringFromRect(win_frame)),
		        poses ? poses[i] : -1.0, surf.thickness,
		        mkd_native_menubar_height(display), (int)s->docked,
		        s->dockings, s->coverage_notices,
		        mkd_window_moves_count(s->moves), s->snapshots);
		append_tray_report(window, trays, top, &tray_l, &raster_l,
		                   &applet_l);
		if ((view = host_global_menu_in(window)) &&
		    MB(view, "showsOwner"))
			menu_l = 1;
		view = host_view_in(self, NULL, window);
		if (!tray_l && view && mkd_panel_preview_is_mirror(view) &&
		    s->space_target_count &&
		    t.display == s->space_targets[0].display) {
			id pw = host_lookup_primary(s, prims, nprims,
			                            t.display);
			id comp = host_composition_in(window);
			id ml = comp ? host_tray_mirror_layer(comp, NO) : nil;
			if (pw && pw != window && ml && !MB(ml, "isHidden"))
				append_tray_report(pw, trays, top, &tray_l,
				                   &raster_l, &applet_l);
		}
		appendf(report,
		        "    trayLayers=%lu rasterLayers=%lu "
		        "widgetLayers=%lu pixelRejects=%lu menuLayers=%lu "
		        "popupEdge=%g%s\n    ",
		        tray_l, raster_l, applet_l, s->tray_pixel_rejects,
		        menu_l, top - mkd_panel_popup_edge(window),
		        mkd_cstr(trays));
		appendf(report, "tasks=%s ",
		        mkd_cstr(NSStringFromRect(
				view ? MRECT(view, "tasksFrame") :
				       CGRectZero)));
		appendf(report, "menuStart=%g statusWidth=%g trayRight=%g",
		        view ? MD(view, "menuStart") : 0.0,
		        host_status_total(self),
		        win_frame.origin.x +
		                (view ? MD(view, "trayRight") : 0.0));
		{
			id ta = view ? MID(view, "iconTaskManager") : nil;
			if (!ta && view && mkd_panel_preview_is_mirror(view)) {
				id pw = host_lookup_primary(s, prims, nprims,
				                            t.display);
				id pv = pw ? host_view_in(self, NULL, pw) :
				             nil;
				ta = pv ? MID(pv, "iconTaskManager") : nil;
			}
			id btns = ta ? MID(ta, "taskButtons") : nil;
			unsigned long k, nbtn = mkd_count(btns);
			for (k = 0; k < nbtn; k++) {
				id btn = mkd_at(btns, k);
				appendf(report, " [%s icon=%s]",
				        mkd_cstr(NSStringFromRect(
						mkd_frame(btn))),
				        mkd_cstr(NSStringFromRect(
						MRECT(btn, "iconRect"))));
			}
		}
		appendf(report, "\n");
	}
	free(poses);
	return report;
}
static id
host_snapshot(id self, SEL cmd, id directory)
{
	HS *s = host_state(self);
	id written = MC("NSMutableString", "string");
	id empty = MC("NSDictionary", "dictionary");
	unsigned long i, n = mkd_count(s->windows);
	char name[64];
	(void)cmd;
	MSG4(BOOL, MC("NSFileManager", "defaultManager"),
	     "createDirectoryAtPath:withIntermediateDirectories:"
	     "attributes:error:",
	     id, directory, BOOL, YES, id, nil, id *, NULL);
	for (i = 0; i < n; i++) {
		id content = MID(mkd_at(s->windows, i), "contentView"), path,
		   png;
		CGRect bounds = mkd_bounds(content);
		id rep = MSG1(id, content,
		              "bitmapImageRepForCachingDisplayInRect:", CGRect,
		              bounds);
		if (!rep)
			continue;
		snprintf(name, sizeof(name), "panel-%lu.png", i);
		path = mkd_path_join(directory, name);
		MV2(content, "cacheDisplayInRect:toBitmapImageRep:", CGRect,
		    bounds, id, rep);
		png = MSG2(id, rep, "representationUsingType:properties:",
		           unsigned long, IMG_TYPE_PNG, id, empty);
		if (png && MSG2(BOOL, png, "writeToFile:atomically:", id, path,
		                BOOL, YES))
			appendf(written, "%s %ldx%ld px for %s\n",
			        mkd_cstr(path), ML(rep, "pixelsWide"),
			        ML(rep, "pixelsHigh"),
			        mkd_cstr(NSStringFromSize(bounds.size)));
	}
	return written;
}

static void
host_display_reconfig_cb(CGDirectDisplayID display,
                         CGDisplayChangeSummaryFlags flags, void *ctx)
{
	if ((void)display, !(flags & kCGDisplayBeginConfigurationFlag))
		host_main_async(ctx, "displayReconfig", ^(id owner) {
		  if (host_state(owner)->running) {
			  mkd_panel_popup_dismiss(&host_state(owner)->popup);
			  host_schedule_build_windows(owner);
		  }
		});
}
static void
host_sync_current_panels(id self, BOOL apply_vis, pid_t front, pid_t finder)
{
	HS *s = host_state(self);
	struct mkd_space_active act;
	id cur = MC("NSMutableIndexSet", "new");
	unsigned long nwin = mkd_count(s->windows);
	size_t i;
	ensure_panel_reveals(s, s->space_target_count);
	mkd_space_active_init(&act, s->space_topology, s->space_targets,
	                      s->space_target_count);
	for (i = 0; i < s->space_target_count; i++) {
		BOOL active =
			mkd_space_target_active(&s->space_targets[i], &act);
		double rv = host_effective_reveal(s, i, active, 1);
		if (active)
			MV1(cur, "addIndex:", unsigned long, i);
		set_reveal(s, i, rv);
		if (apply_vis && i < nwin)
			host_set_vis(self, mkd_at(s->windows, i),
			             &s->space_targets[i], active, rv);
		else if (!apply_vis) {
			char key[48];
			mkd_space_key(&s->space_targets[i], key);
			mkd_space_select_owner(&s->space_state, key,
			                       active ? front : finder);
		}
	}
	assign_owned(&s->current_panels, cur);
}
static void early_start_ev(void);
static void early_send_transport(void);
static dispatch_group_t early_pa_done;
static id
host_make_panel_window(id self, SPT target, BOOL mirror)
{
	HS *s = host_state(self);
	struct mkd_surface surface = mkd_panel_bg_surface(
		s->configuration, target.screen, (target.fullscreen != 0));
	CGRect init_fr = mkd_panel_bg_initial_frame(
		s->configuration, target.screen, (target.fullscreen != 0));
	MW *weak_host = s->weak_self;
	id window, clip, comp, view, body_config;
	if (CGRectIsEmpty(init_fr))
		init_fr = surface.window;
	window = MSG4(id, MID(CLS("NSPanel"), "alloc"),
	              "initWithContentRect:styleMask:backing:defer:", CGRect,
	              init_fr, unsigned long,
	              STYLE_BORDERLESS | STYLE_NONACTIVATING, unsigned long,
	              BACKING_BUFFERED, BOOL, NO);
	MV1(window, "setIdentifier:", id, STR("makde.panel"));
	MV1(window, "setAnimationBehavior:", long, 2L);
	MV1(window, "setReleasedWhenClosed:", BOOL, NO);
	MV1(window, "setHidesOnDeactivate:", BOOL, NO);
	MV1(window, "setOpaque:", BOOL, NO);
	MV1(window, "setHasShadow:", BOOL, NO);
	MV1(window, "setIgnoresMouseEvents:", BOOL, NO);
	MV1(window, "setAcceptsMouseMovedEvents:", BOOL, YES);
	MV1(window, "setBackgroundColor:", id, MC("NSColor", "clearColor"));
	MV1(window, "setLevel:", long, MKD_PANEL_BG_LEVEL);
	mkd_space_bind(window, &target);
	milestone("panel window bound");
	early_send_transport();
	clip = make_layer_view(CGRectMake(0, 0, CGRectGetWidth(init_fr),
	                                  CGRectGetHeight(init_fr)),
	                       NULL);
	comp = make_layer_view(CGRectMake(0, 0, CGRectGetWidth(surface.frame),
	                                  surface.thickness),
	                       "makde.panel-body");
	MV1(clip, "addSubview:", id, comp);
	view = MSG3(id, MID((id)mkd_panel_preview_class(), "alloc"),
	            "initWithRoot:model:mirror:", id, s->root, id, s->model,
	            BOOL, mirror);
	milestone("panel preview initialized");
	mkd_view_enable_layer(view);
	MV1(view, "setDrawsChrome:", BOOL, YES);
	MV1(view, "setDrawsBackground:", BOOL, NO);
	mkd_set_frame_if(view, mkd_bounds(comp));
	MV1(view, "setAccessibilityLabel:", id, STR("Panel"));
	body_config = MID(s->configuration, "mutableCopy");
	mkd_put(body_config, "floating", mkd_boolean(0));
	MV1(view, "setSurfaceConfiguration:", id, body_config);
	CFRelease(body_config);
	MV1(view, "setTrayChanged:", void (^)(void), ^{
	  host_weak_run(weak_host, ^(id owner) {
	    if (!mkd_panel_motion_active(host_state(owner)->floating_animation,
			                 host_now()))
		    host_schedule_reveal_measure(owner);
	  });
	});
	MV1(view, "setAutoresizingMask:", unsigned long, AUTORESIZE_NONE);
	host_bind_icon_task_manager(self, view);
	mkd_setassoc(window, &global_menu_left_key,
	              mkd_number(surface.geometry.content.left -
	                          surface.geometry.frame.x));
	MV1(comp, "addSubview:", id, view);
	MV1(window, "setContentView:", id, clip);
	mkd_setassoc(window, &composition_key, comp);
	mkd_setassoc(window, &panel_view_key, view);
	host_update_popup_edge(self, window, target, surface,
	                       target.fullscreen ? 0.0 : 1.0);
	MV(view, "start");
	milestone("panel preview started");
	CFRelease(view);
	CFRelease(comp);
	CFRelease(clip);
	return window;
}
static void
host_sync_panel_visibility(id self, BOOL refresh_non_fs, BOOL refresh_mat,
                           BOOL zero_bot_fs)
{
	HS *s = host_state(self);
	struct mkd_space_active act;
	id cur_panels = MC("NSMutableIndexSet", "new");
	unsigned long i, n = mkd_count(s->windows);
	BOOL refreshed = NO;

	ensure_panel_reveals(s, s->space_target_count);
	mkd_space_active_init(&act, s->space_topology, s->space_targets,
	                       s->space_target_count);
	for (i = 0; i < n && i < s->space_target_count; i++) {
		id w = mkd_at(s->windows, i);
		SPT t = s->space_targets[i];
		BOOL active = mkd_space_target_active(&t, &act);
		BOOL want_mat = NO;

		if (active)
			MV1(cur_panels, "addIndex:", unsigned long, i);
		if (t.fullscreen) {
			double rv =
				zero_bot_fs ?
					0.0 :
					host_effective_reveal(s, i, active, 1);
			set_reveal(s, i, rv);
			host_position_reveal_window(self, i, w, t, rv);
			if (active && rv > 0.0 &&
			    host_needs_primary_promotion(self, &act))
				host_promote_primary_views(self, &act);
			host_set_vis(self, w, &t, active, rv);
			want_mat = active && rv > 0.0 && mkd_visible(w);
		} else if (refresh_non_fs && active) {
			BOOL was_vis = mkd_visible(w);
			set_reveal(s, i, 1.0);
			host_position_reveal_window(self, i, w, t, 1.0);
			if (host_needs_primary_promotion(self, &act))
				host_promote_primary_views(self, &act);
			host_set_vis(self, w, &t, YES, 1.0);
			want_mat = !was_vis && mkd_visible(w);
		} else {
			set_reveal(s, i, 1.0);
			mkd_panel_bg_set_visible(w, mkd_visible(w));
		}
		if (refresh_mat && want_mat) {
			host_refresh_mat(w);
			refreshed = YES;
		}
	}
	assign_owned(&s->current_panels, cur_panels);
	if (refreshed)
		MV(CLS("CATransaction"), "flush");
}

static void
host_build_windows_impl(id self, BOOL active_only, BOOL refresh_topo)
{
	HS *s = host_state(self);
	size_t ntargets = 0, i;
	SPT *targets;
	id previous, expanded, live_spaces;
	double *poses;
	BOOL deferred = NO, any_new = NO;
	if (!s->running)
		return;
	s->move_measure = s->last_layouts_valid = s->cov_mask_valid = NO;
	mkd_assign(&s->tray_layout, nil);
	if (refresh_topo || !s->space_topology)
		mkd_assign(&s->space_topology,
		            mkd_native_managed_displays());
	mkd_space_reveals_reset(&s->space_state);
	if (!(targets = mkd_space_copy_targets(s->space_topology, &ntargets,
	                                       active_only, &deferred))) {
		s->windows_dirty = YES;
		fprintf(stderr, "Panel: native menu-Space topology "
		                "unavailable; awaiting display update\n");
		return;
	}
	s->lazy_desktop_pending = active_only ? deferred : NO;
	host_clear_links(s);
	mkd_cancel_source(&s->reveal_settle_source);
	previous = s->windows ? MID(s->windows, "mutableCopy") :
	                        MC("NSMutableArray", "new");
	assign_owned(&s->windows, MC("NSMutableArray", "new"));
	s->poses_presented = NO;
	free(s->space_targets);
	s->space_targets = targets;
	s->space_target_count = ntargets;
	expanded = MC("NSMutableArray", "new");
	live_spaces = MC("NSMutableSet", "new");
	for (i = 0; i < ntargets; i++) {
		char key[48];
		mkd_add(expanded, s->space_targets[i].screen);
		mkd_space_key(&s->space_targets[i], key);
		mkd_add(live_spaces, STR(key));
	}
	mkd_space_retain(&s->space_state, &s->docking, (CFSetRef)live_spaces);
	CFRelease(live_spaces);
	if (!active_only && !s->fronts_seeded) {
		mkd_space_seed_fronts(&s->space_state, s->space_topology,
		                      targets, ntargets);
		s->fronts_seeded = YES;
	}
	assign_owned(&s->screens, expanded);
	{
		struct mkd_space_active act;
		uint32_t had_primary[16];
		size_t nhad = 0, hi;

		mkd_space_active_init(&act, s->space_topology,
		                      s->space_targets, ntargets);
		for (i = 0; i < ntargets; i++) {
			SPT target = s->space_targets[i];
			id existing = nil, window;
			unsigned long j, nprev = mkd_count(previous);
			BOOL want_mirror = YES;

			for (j = 0; j < nprev; j++) {
				id cand = mkd_at(previous, j);
				SPT bound = space_target(cand);
				if (mkd_space_targets_equal(&bound, 1, &target,
				                            1)) {
					existing = cand;
					break;
				}
			}
			if (existing) {
				id ev = host_view_in(self, NULL, existing);
				if (ev && !mkd_panel_preview_is_mirror(ev)) {
					for (hi = 0;
					     hi < nhad &&
					     had_primary[hi] != target.display;
					     hi++)
						;
					if (hi == nhad &&
					    nhad < LEN(had_primary))
						had_primary[nhad++] =
							target.display;
				}
				mkd_space_bind(existing, &target);
				mkd_add(s->windows, existing);
				MV1(previous, "removeObjectIdenticalTo:", id,
				    existing);
				continue;
			}
			for (hi = 0;
			     hi < nhad && had_primary[hi] != target.display;
			     hi++)
				;
			if (hi == nhad &&
			    mkd_space_target_active(&target, &act)) {
				want_mirror = NO;
				if (nhad < LEN(had_primary))
					had_primary[nhad++] = target.display;
			}
			window = host_make_panel_window(self, target,
			                                want_mirror);
			any_new = YES;
			mkd_add(s->windows, window);
			CFRelease(window);
		}
		host_ensure_primary_views(self, &act, previous);
	}
	if (early_pa_done) {
		dispatch_group_wait(early_pa_done, DISPATCH_TIME_FOREVER);
		dispatch_release(early_pa_done);
		early_pa_done = NULL;
	}
	if (s->bg_ready && !any_new && mkd_count(previous) == 0 &&
	    mkd_panel_bg_matches(s->background, s->space_targets, ntargets,
	                         s->windows)) {
		CFRelease(previous);
	} else {
		host_close_windows(self, previous, NO);
		CFRelease(previous);
		poses = host_copy_poses_at(self, host_now());
		if (!host_bg_update(s, poses, "background update")) {
			free(poses);
			s->bg_ready = NO;
			ensure_panel_reveals(s, ntargets);
			assign_owned(&s->current_panels,
			             MC("NSMutableIndexSet", "new"));
			return;
		}
		free(poses);
		s->bg_ready = YES;
		milestone("panel backgrounds updated");
	}
	s->input_regions_deferred = YES;
	host_sync_panel_visibility(self, NO, NO, NO);
	host_sync_reveal_settle(self);
	host_publish_fade_windows(self, NULL);
	s->appearance_switch = YES;
	if (!s->owns_session_endpoint || !active_only)
		host_schedule_measure(self);
}

static id
host_current_desktop(id self)
{
	HS *s = host_state(self);
	return desktop_key_in(s->space_targets, s->space_target_count,
	                      s->space_topology);
}

static BOOL
host_prefers_floating_applets(id self, id window)
{
	HS *s = host_state(self);
	SPT t = space_target(window);
	char key[48];
	mkd_space_key(&t, key);
	return !t.fullscreen && !mkd_docking_saved(&s->docking, key) &&
	       host_popup_cfg(s, &t).floating;
}
static void
host_adopt_desktop(id self, SEL cmd, id key)
{
	HS *s = host_state(self);
	const char *ks = mkd_cstr(key);
	BOOL empty = !ks || !*ks;
	double tgt;
	if ((void)cmd,
	    !mkd_docking_adopt(&s->docking, empty ? "" : ks) && !empty)
		return;
	s->docked = empty || s->docking.docked != 0;
	tgt = (empty || !host_cfg_floating(s) || s->docked) ? 0.0 : 1.0;
	s->floating_animation = (PM){ tgt, tgt, 0 },
	mkd_panel_bg_set_floatingness(tgt);
	disarm_floating_settle(s);
	pause_link(s->floating_display_link);
}
static void
host_apply_docking(id self, BOOL touching)
{
	HS *s = host_state(self);
	s->docked = s->docking.docked != 0;
	s->dockings++;
	s->floating_link_ticked = NO;
	mkd_panel_motion_retarget(&s->floating_animation, touching,
	                          host_now());
	if (s->appearance_switch)
		mkd_panel_motion_settle(&s->floating_animation, touching);
}

static double
host_reveal_shift(struct mkd_panel_config config, double thickness,
                  double reveal)
{
	double tr = mkd_reveal_travel(
		isfinite(reveal) && reveal > 0.0 ? reveal : 0.0, thickness, 0,
		0, 0);
	return config.location == MKD_PANEL_LOCATION_BOTTOM ? -tr : tr;
}
static void
host_update_popup_edge_rect(id self, id window, SPT target, CGRect panel_frame,
                            double thickness, double reveal)
{
	HS *s = host_state(self);
	struct mkd_panel_config cfg;
	BOOL fl;
	double shift, sp;
	CGFloat edge;

	if (!window || !target.screen)
		return;
	cfg = host_popup_cfg(s, &target);
	fl = host_prefers_floating_applets(self, window);
	sp = fl ? (double)MKD_PANEL_LARGE_SPACING : 0.0;
	shift = target.fullscreen || reveal < 1.0 ?
	                host_reveal_shift(cfg, thickness, reveal) :
	                0.0;
	edge = (cfg.location == MKD_PANEL_LOCATION_BOTTOM ?
	                CGRectGetMaxY(panel_frame) :
	                CGRectGetMinY(panel_frame)) +
	       shift;
	mkd_panel_popup_set(window, edge, sp);
}
static void
host_update_popup_edge(id self, id window, SPT target,
                       struct mkd_surface surface, double reveal)
{
	host_update_popup_edge_rect(self, window, target, surface.frame,
	                            surface.thickness, reveal);
}
static BOOL
host_position_reveal_window(id self, size_t i, id win, SPT target,
                            double amount)
{
	HS *s = host_state(self);
	CGRect frame = mkd_panel_bg_base_frame(s->background, i);
	CGRect body = mkd_panel_bg_panel_frame(s->background, i);
	CGRect pframe;
	double thickness;

	if (!CGRectIsEmpty(body)) {
		pframe = CGRectOffset(body, frame.origin.x, frame.origin.y);
		thickness = body.size.height;
	} else {
		struct mkd_surface surface =
			mkd_panel_bg_surface(s->configuration, target.screen,
			                     (target.fullscreen != 0));
		pframe = surface.frame;
		thickness = surface.thickness;
	}
	if (!target.fullscreen)
		amount = 1.0;
	host_update_popup_edge_rect(self, win, target, pframe, thickness,
	                            amount);
	frame.origin.y += host_reveal_shift(host_popup_cfg(s, &target),
	                                    thickness, amount);
	if (!CGRectEqualToRect(mkd_frame(win), frame)) {
		MV2(win, "setFrame:display:", CGRect, frame, BOOL, NO);
		return YES;
	}
	return NO;
}
static void
host_reposition_remote_tray(id self, id window)
{
	HS *s = host_state(self);
	id view = host_view_in(self, NULL, window),
	   comp = host_composition_in(window), items;
	Class rv_cls = mkd_tray_item_view_class();
	double right;
	unsigned long i, n;

	if (!view || !comp || !s->space_target_count ||
	    space_target(window).display != s->space_targets[0].display)
		return;
	items = host_tray_layout(self);
	n = mkd_count(items);
	if (!n)
		return;
	right = MD(view, "trayRight");
	for (i = 0; i < n; i++) {
		id item = mkd_at(items, i), key = mkd_get(item, "key"), child;

		child = key ? mkd_panel_child(comp, key, NULL) : nil;
		if (child && object_getClass(child) == rv_cls)
			mkd_set_frame_if(child, dict_rect(item, right));
	}
	host_sync_tray_highlight_win(self, window, 0);
}
static void
host_flush_deferred_input_regions(id self)
{
	HS *s = host_state(self);
	unsigned long i, n = mkd_count(s->windows);
	if (!s->input_regions_deferred)
		return;
	for (s->input_regions_deferred = NO, i = 0;
	     i < n && i < s->space_target_count; i++) {
		id w = mkd_at(s->windows, i), comp = host_composition_in(w);
		if (comp)
			set_window_input_region(w, mkd_frame(comp));
	}
}
static BOOL
host_layouts_changed(HS *s, unsigned long nwin)
{
	BOOL changed = !s->last_layouts_valid || s->last_layout_count != nwin;
	unsigned long i;
	if (nwin > s->last_layout_cap) {
		struct panel_layout_snap *p =
			realloc(s->last_layouts, nwin * sizeof(*p));
		if (!p)
			return YES;
		s->last_layouts = p;
		s->last_layout_cap = nwin;
		changed = YES;
	}
	for (i = 0; i < nwin; i++) {
		id w = mkd_at(s->windows, i);
		uint8_t vis = mkd_visible(w) ? 1 : 0;
		CGRect f = vis ? mkd_frame(w) : CGRectZero;
		double pe = vis ? mkd_panel_popup_edge(w) : 0.0;
		double ps = vis ? mkd_panel_popup_spacing(w) : 0.0;
		struct panel_layout_snap *sl = &s->last_layouts[i];
		if (!changed &&
		    (sl->visible != vis ||
		     (vis && (!CGRectEqualToRect(sl->frame, f) ||
		              fabs(sl->popup_edge - pe) > 1e-6 ||
		              fabs(sl->popup_spacing - ps) > 1e-6))))
			changed = YES;
		*sl = (struct panel_layout_snap){ f, pe, ps, vis };
	}
	s->last_layout_count = nwin;
	s->last_layouts_valid = YES;
	return changed;
}
static void
host_layout_panels_impl(id self, double now, BOOL anim_only)
{
	static int profile_panel = -1;
	HS *s = host_state(self);
	struct mkd_space_active act;
	double started = now, display_time = 0, content_time = 0,
	       remote_time = 0;
	double *poses =
		host_poses_into(self, started, &s->anim_poses,
		                &s->anim_poses_cap);
	double current = mkd_panel_bg_floatingness(), bg_end, commit_start;
	double status_total = 0.0;
	BOOL animating =
		anim_only ||
		mkd_panel_motion_active(s->floating_animation, started) != 0;
	BOOL active_only = !anim_only && s->move_measure;
	id order_in = anim_only ? nil : mkd_arr();
	id order_out = anim_only ? nil : mkd_arr();
	unsigned long i, nwin = mkd_count(s->windows),
			 nscr = mkd_count(s->screens);
	uint32_t d0;
	id dp0;
	struct display_primary prims[16];
	size_t nprims;
	int pass;
	if (profile_panel < 0)
		profile_panel = getenv("MKD_PROFILE_PANEL") != NULL;
	if (anim_only && (!poses || !nwin)) {
		s->source_layouts_deferred = YES;
		return;
	}
	mkd_tx_begin();
	if (anim_only ||
	    !host_poses_presented(s, poses, s->space_target_count)) {
		if (!mkd_panel_bg_update_poses(s->background, poses,
		                               s->space_target_count)) {
			if (anim_only) {
				mkd_tx_commit();
				host_layout_panels_impl(self, host_now(), NO);
				return;
			}
			if (!host_bg_update(s, poses,
			                    "layout background update")) {
				mkd_panel_bg_set_floatingness(current);
				return mkd_tx_commit();
			}
		}
		host_remember_poses(s, poses, s->space_target_count);
	}
	bg_end = host_now();
	if (!anim_only)
		status_total = host_status_total(self);
	mkd_space_active_init(&act, s->space_topology, s->space_targets,
	                      s->space_target_count);
	if (!anim_only)
		host_ensure_primary_views(self, &act, nil);
	nprims = host_collect_primaries(s, prims, LEN(prims));
	d0 = s->space_target_count ? s->space_targets[0].display : 0;
	dp0 = host_lookup_primary(s, prims, nprims, d0);
	for (pass = 0; pass < 2; pass++)
		for (i = 0; i < nwin && i < nscr && i < s->space_target_count;
		     i++) {
			id window = mkd_at(s->windows, i), comp, view, fb;
			SPT target = s->space_targets[i];
			double reveal, t0;
			CGRect body, cbounds, ff;
			BOOL input_changed = NO, comp_changed, on_space,
			     is_mirror;
			char target_key[48];
			pid_t owner;
			if (!target.screen || (anim_only && target.fullscreen))
				continue;
			view = host_view_in(self, NULL, window);
			is_mirror = view && mkd_panel_preview_is_mirror(view);
			if ((pass == 0 && is_mirror) ||
			    (pass == 1 && !is_mirror))
				continue;
			on_space = mkd_space_target_active(&target, &act);
			reveal = !target.fullscreen ? 1.0 :
			         !on_space          ? 0.0 :
			         i < s->panel_reveal_count ?
			                     s->panel_reveals[i] :
			                     0.0;
			if (!target.fullscreen)
				set_reveal(s, i, 1.0);
			else if (!on_space)
				set_reveal(s, i, 0.0);
			if (active_only && !on_space) {
				if (target.fullscreen)
					host_apply_panel_visibility(
						self, window, &target, NO, 0.0,
						YES, order_in, order_out);
				continue;
			}
			mkd_panel_bg_set_floatingness(target.fullscreen ? 0.0 :
			                              poses ? poses[i] :
			                                      current);
			if (!anim_only)
				input_changed = host_position_reveal_window(
					self, i, window, target, reveal);
			if (!(comp = host_composition_in(window)))
				goto apply_vis;
			t0 = host_now();
			body = mkd_panel_bg_panel_frame(s->background, i);
			if (CGRectIsEmpty(body)) {
				struct mkd_surface sf;
				CGRect bf;
				if (anim_only)
					continue;
				sf = mkd_panel_bg_surface(
					s->configuration,
					mkd_at(s->screens, i),
					(target.fullscreen != 0));
				bf = mkd_panel_bg_base_frame(s->background, i);
				body = CGRectMake(
					sf.frame.origin.x - bf.origin.x,
					sf.frame.origin.y - bf.origin.y,
					sf.frame.size.width, sf.thickness);
			}
			comp_changed =
				!CGRectEqualToRect(mkd_frame(comp), body);
			if (comp_changed)
				mkd_setframe(comp, body);
			if (anim_only) {
				CGRect bf = mkd_panel_bg_base_frame(
					s->background, i);
				if (comp_changed)
					s->input_regions_deferred = YES;
				host_update_popup_edge_rect(
					self, window, target,
					CGRectOffset(body, bf.origin.x,
					             bf.origin.y),
					body.size.height, reveal);
			} else if (input_changed || comp_changed ||
			           s->input_regions_deferred) {
				if (animating && !input_changed)
					s->input_regions_deferred = YES;
				else
					set_window_input_region(window, body);
			}
			if (!view)
				goto apply_vis;
			cbounds = mkd_bounds(comp);
			mkd_set_frame_if(view, cbounds);
			mkd_space_key(&target, target_key);
			owner = mkd_space_owner(&s->space_state, target_key);
			if (is_mirror) {
				id pw = host_lookup_primary(s, prims, nprims,
				                            target.display);
				id pv = pw ? host_view_in(self, NULL, pw) :
				             nil;
				if (!anim_only && pv && pv != view)
					mkd_panel_preview_sync_mirror(view, pv,
					                              owner);
				content_time += host_now() - t0;
				t0 = host_now();
				host_sync_tray_mirror(self, window, dp0,
				                      anim_only);
				if (!anim_only || comp_changed)
					host_layout_remote_menu(self, window,
					                        owner);
				remote_time += host_now() - t0;
			} else if (!anim_only) {
				host_layout_primary_content(
					self, window, view, cbounds,
					target.display, d0, status_total,
					owner, &content_time, &remote_time);
			} else {
				if (comp_changed)
					MV(view, "layoutSubtreeIfNeeded");
				content_time += host_now() - t0;
				t0 = host_now();
				host_reposition_remote_tray(self, window);
				if (comp_changed)
					host_layout_remote_menu(self, window,
					                        owner);
				remote_time += host_now() - t0;
			}
			if ((is_mirror || anim_only) &&
			    (!anim_only || comp_changed) &&
			    (fb = host_global_menu_in(window))) {
				ff = cbounds;
				ff.origin.x = MD(view, "menuStart") -
				              MD(fb, "contentLeft");
				ff.size.width = fmax(
					0.0, (double)CGRectGetMaxX(cbounds) -
						     ff.origin.x);
				mkd_set_frame_if(fb, ff);
			}
			if (anim_only)
				continue;
			t0 = host_now();
			if ((!animating || !mkd_visible(window)) &&
			    (!is_mirror || on_space) && isfinite(reveal) &&
			    reveal > 0.0)
				MV(MID(window, "contentView"),
				   "displayIfNeeded");
			display_time += host_now() - t0;
apply_vis:
			if (!anim_only)
				host_apply_panel_visibility(
					self, window, &target, on_space,
					reveal, YES, order_in, order_out);
		}
	mkd_panel_bg_set_floatingness(current);
	commit_start = host_now();
	mkd_tx_commit();
	if (anim_only) {
		s->source_layouts_deferred = YES;
		return;
	}
	if (mkd_count(order_in)) {
		unsigned long nin = mkd_count(order_in);
		for (i = 0; i < nin; i++)
			host_refresh_mat(mkd_at(order_in, i));
		for (MV(CLS("CATransaction"), "flush"), i = 0; i < nin; i++)
			MV(mkd_at(order_in, i), "orderFrontRegardless");
	} else if (!animating)
		MV(CLS("CATransaction"), "flush");
	for (i = 0; i < mkd_count(order_out); i++)
		host_order_out(self, mkd_at(order_out, i));
	if (!animating)
		s->input_regions_deferred = NO;
	{
		BOOL changed = host_layouts_changed(s, nwin),
		     has_ord = mkd_count(order_in) || mkd_count(order_out);
		if (animating && !has_ord)
			s->source_layouts_deferred = YES;
		else if (!active_only || changed ||
		         s->source_layouts_deferred || has_ord)
			host_post_source_layouts(self);
	}
	if (profile_panel)
		fprintf(stderr,
		        "panel geometry: background %.3f content %.3f "
		        "remote %.3f display %.3f commit %.3f total %.3f ms\n",
		        (bg_end - started) * 1000.0, content_time * 1000.0,
		        remote_time * 1000.0, display_time * 1000.0,
		        (host_now() - commit_start) * 1000.0,
		        (host_now() - started) * 1000.0);
}

static void
host_layout_panels(id self, SEL cmd)
{
	(void)cmd;
	host_layout_panels_impl(self, host_now(), NO);
}
static void
host_animate_panel(id self)
{
	HS *s = host_state(self);
	double started, prev, next, el;
	BOOL active;
	if (!s->running || mkd_overview_active(&s->overview))
		return;
	started = host_now();
	prev = mkd_panel_bg_floatingness();
	next = mkd_panel_motion_value(s->floating_animation, started);
	active = mkd_panel_motion_active(s->floating_animation, started) != 0;
	mkd_panel_bg_set_floatingness(next);
	if (fabs(next - prev) > 1e-6 ||
	    (!active && s->input_regions_deferred) ||
	    !host_poses_current(self, started)) {
		host_layout_panels_impl(self, started, active);
		s->animation_frames++;
		if ((el = host_now() - started) > s->animation_max)
			s->animation_max = el;
	}
	host_schedule_floating_frame(self);
}
static id
host_windows_for_space(HS *s, uint64_t space)
{
	id key, list;
	CFArrayRef arr;
	if (!space)
		return nil;
	if (!s->space_coverage)
		assign_owned(&s->space_coverage,
		             MC("NSMutableDictionary", "new"));
	key = mkd_u64(space);
	if (!(list = dget(s->space_coverage, key)) &&
	    (arr = mkd_space_coverage_windows(space)))
		dset(s->space_coverage, key, (list = mkd_ar((id)arr)));
	return list;
}
struct touching_windows {
	uint32_t local[16], *ids;
	size_t count, capacity;
	int failed;
};

static void
remember_window(struct touching_windows *windows, uint32_t window)
{
	if (windows->failed || !window)
		return;
	if (windows->count == windows->capacity) {
		size_t size = windows->capacity * 2 * sizeof(*windows->ids);
		uint32_t *ids;

		if (windows->ids == windows->local) {
			ids = malloc(size);
			if (ids)
				memcpy(ids, windows->local,
				       sizeof(windows->local));
		} else {
			ids = realloc(windows->ids, size);
		}
		if (!ids) {
			windows->failed = 1;
			return;
		}
		windows->ids = ids;
		windows->capacity *= 2;
	}
	windows->ids[windows->count++] = window;
}

/* Watch eligible owners even when none of their windows touch the panel yet.
 */
static BOOL
host_scan_windows(HS *s, id list, CGRect region,
                  struct touching_windows *windows)
{
	double reference = mkd_coverage_primary_height();
	BOOL covered = NO;
	unsigned long i, n = mkd_count(list);

	for (i = 0; i < n; i++) {
		id info = mkd_at(list, i);
		id window, owner;
		pid_t pid;
		BOOL watch = NO;
		BOOL covers = mkd_window_covers((CFDictionaryRef)info, region,
		                                 reference);

		if (windows && s->moves) {
			id layer = mkd_get_key(info, kCGWindowLayer);

			watch = layer && nsint(layer) == 0;
		}
		if (!covers && !watch)
			continue;
		owner = mkd_get_key(info, kCGWindowOwnerPID);
		pid = nsint(owner);
		if (owner && !host_coverage_eligible(s, pid))
			continue;
		if (watch && owner)
			mkd_window_moves_watch(s->moves, pid);
		if (!covers)
			continue;
		if (!windows)
			return YES;
		window = mkd_get_key(info, kCGWindowNumber);
		covered = YES;
		remember_window(windows,
		                MSG(uint32_t, window, "unsignedIntValue"));
	}
	return covered;
}

static BOOL
host_covered(HS *s, struct mkd_coverage_pass *pass, uint64_t space,
             CGRect region, struct touching_windows *windows)
{
	id list = host_windows_for_space(s, space);
	const struct mkd_coverage_result *result;
	BOOL covered;

	if (!list)
		return NO;
	if (!windows) {
		result = mkd_host_find_coverage(pass, space, region, list);
		if (result)
			return result->covered;
		return host_scan_windows(s, list, region, NULL);
	}
	covered = host_scan_windows(s, list, region, windows);
	mkd_host_record_coverage(pass, space, region, list, covered);
	return covered;
}

static BOOL
host_update_touching(id self, struct mkd_coverage_pass *pass)
{
	HS *s = host_state(self);
	BOOL need_dock = s->config.integrated && host_cfg_floating(s);
	BOOL need_op = s->config.coverage_needed;
	BOOL changed = NO;
	struct touching_windows windows = { 0 };
	struct mkd_space_active act;
	size_t i;
	id regions;
	unsigned long nreg;
	if (!need_dock && !need_op) {
		mkd_window_events_watch(s->window_events, NULL, 0);
		return NO;
	}
	windows.ids = windows.local;
	windows.capacity = sizeof(windows.local) / sizeof(*windows.local);
	regions = mkd_panel_bg_regions(s->background);
	nreg = mkd_count(regions);
	if (s->move_measure)
		mkd_space_active_init(&act, s->space_topology,
			               s->space_targets,
			               s->space_target_count);
	for (i = 0; i < s->space_target_count; i++) {
		SPT target = s->space_targets[i];
		CGRect region;
		BOOL touching;
		char key[48];
		if (target.fullscreen || !target.screen ||
		    (s->move_measure &&
		     !mkd_space_target_active(&target, &act)))
			continue;
		region = i < nreg ?
		                 MRECT(mkd_at(regions, i), "rectValue") :
		                 mkd_panel_bg_coverage_region(
					 s->configuration, target.screen, NO);
		touching =
			host_covered(s, pass, target.space, region, &windows);
		if (!need_dock)
			continue;
		mkd_space_key(&target, key);
		if (mkd_docking_set(&s->docking, key, touching)) {
			changed = YES;
			if (mkd_docking_current(&s->docking, key))
				host_apply_docking(self, touching);
		}
	}
	if (!windows.failed)
		mkd_window_events_watch(s->window_events, windows.ids,
		                         windows.count);
	if (windows.ids != windows.local)
		free(windows.ids);
	return changed;
}

static BOOL
host_apply_appearance(HS *s, struct mkd_coverage_pass *pass, BOOL move_only)
{
	double previous = mkd_panel_bg_panel_opacity(s->background);
	BOOL adaptive = s->config.coverage_needed;
	BOOL changed;
	__block uint64_t mask = 0;
	__block unsigned bit = 0;
	BOOL (^covered)(CGRect, uint64_t) =
		^BOOL(CGRect region, uint64_t space) {
		  BOOL hit;

		  if (!adaptive)
			  return NO;
		  hit = host_covered(s, pass, space, region, NULL);
		  if (hit && bit < 64)
			  mask |= 1ULL << bit;
		  bit++;
		  return hit;
		};
	void (^apply)(id, BOOL) = ^(id indices, BOOL animate) {
	  mkd_panel_bg_apply_appearance_full(s->background, s->configuration,
	                                      nil, indices, covered, animate);
	};

	/* Only current panels contribute to the visible coverage mask. */
	apply(s->current_panels, !s->appearance_switch);
	changed = s->appearance_switch || !s->cov_mask_valid ||
	          mask != s->cov_mask ||
	          fabs(mkd_panel_bg_panel_opacity(s->background) - previous) >
	                  1e-6;
	s->cov_mask = mask;
	s->cov_mask_valid = YES;
	if (!move_only &&
	    mkd_count(s->current_panels) < mkd_count(s->windows)) {
		struct ns_range range = { 0, mkd_count(s->windows) };
		id inactive = MSG1(
			id, CLS("NSMutableIndexSet"),
			"indexSetWithIndexesInRange:", struct ns_range, range);

		MV1(inactive, "removeIndexes:", id, s->current_panels);
		apply(inactive, NO);
	}
	return changed;
}

static void
host_measure(id self, SEL cmd)
{
	HS *s = host_state(self);
	struct mkd_coverage_pass pass;
	BOOL move_only, coverage_ran, touch_changed = NO, opacity_changed = NO;
	pid_t front;
	(void)cmd;
	mkd_update_begin(&s->updates, MKD_UPDATE_MEASURE, 0);
	if (!s->running || mkd_overview_active(&s->overview))
		return;
	move_only = s->move_measure;
	if (!s->owns_session_endpoint || s->post_ready_done || s->moves)
		host_sync_moves(s, NO);
	if (!s->lazy_desktop_pending &&
	    (!move_only || !s->space_targets || !s->space_target_count) &&
	    host_targets_changed(s, NULL, NULL)) {
		host_build_windows_impl(self, NO, YES);
		move_only = NO;
	}
	host_adopt_desktop(self, NULL, host_current_desktop(self));
	pass.count = 0;
	coverage_ran = mkd_update_coverage(&s->updates) != 0;
	if (coverage_ran) {
		s->snapshots++;
		mkd_assign(&s->space_coverage, nil);
		touch_changed = host_update_touching(self, &pass);
	}
	mkd_panel_bg_set_floatingness(
		mkd_panel_motion_value(s->floating_animation, host_now()));
	host_schedule_floating_frame(self);
	if (!move_only || !s->current_panels ||
	    s->panel_reveal_count != s->space_target_count ||
	    s->appearance_switch) {
		front = frontmost_pid();
		if (front > 0 && front != s->last_front_pid)
			host_record_front(self, NO);
		host_sync_current_panels(self, NO, front, host_finder_pid(s));
		sync_bottom_reveal_timer(self);
		host_sync_reveal_settle(self);
	}
	if (coverage_ran || s->appearance_switch)
		opacity_changed = host_apply_appearance(s, &pass, move_only);
	s->appearance_switch = NO;
	if (move_only && !touch_changed && !opacity_changed &&
	    !host_has_active_float_anim(s) &&
	    host_poses_current(self, host_now())) {
		s->move_measure = NO;
		return;
	}
	host_layout_panels(self, NULL);
	s->move_measure = NO;
	host_post_status_layout(self);
	host_schedule_floating_frame(self);
}

void
mkd_panel_host_fire_floating_watchdog(id host)
{
	HS *hs;

	if (!host)
		return;
	hs = host_state(host);
	if (!hs->running || mkd_overview_active(&hs->overview)) {
		disarm_floating_settle(hs);
		return;
	}
	clear_link(&hs->floating_display_link);
	hs->floating_link_ticked = NO;
	host_animate_panel(host);
}

static void
host_schedule_floating_frame(id self)
{
	HS *s = host_state(self);
	double now = host_now();
	BOOL active = mkd_panel_motion_active(s->floating_animation, now) != 0;
	BOOL stale = s->poses_presented && s->space_target_count &&
	             !host_poses_current(self, now);
	if (s->running && !mkd_overview_active(&s->overview) &&
	    (active || stale)) {
		double rem = (s->floating_animation.started +
		              MKD_PANEL_LONG_DURATION / 1000.0) -
		             now;
		double wait = s->floating_link_ticked ?
		                      fmax(rem, 0.0) + 0.04 :
		                      fmin(fmax(rem, 0.0) + 0.04, 0.05);
		int64_t ns = (int64_t)(wait * (double)NSEC_PER_SEC);
		ensure_display_link(self, &s->floating_display_link,
		                    MKD_SEL("floatingFrame:"));
		if (!s->floating_display_link)
			ns = 16 * NSEC_PER_MSEC;
		arm_timer(&s->floating_settle_source, s->weak_self,
		          "floatingSettle", ns, 8 * NSEC_PER_MSEC, ^(id o) {
			    mkd_panel_host_fire_floating_watchdog(o);
			  });
		return;
	}
	disarm_floating_settle(s);
	pause_link(s->floating_display_link);
	if (s->running && !mkd_overview_active(&s->overview)) {
		if (s->input_regions_deferred)
			host_flush_deferred_input_regions(self);
		if (s->source_layouts_deferred)
			host_post_source_layouts(self);
	}
}
static void host_step_bottom_reveal(id, double);
static void
host_link_cb(id self, SEL cmd, id link)
{
	BOOL fl = sel_isEqual(cmd, MKD_SEL("floatingFrame:"));
	host_link_frame(self, link, fl ? "floatingFrame" : "bottomRevealFrame",
	                ^{
			  if (fl) {
				  host_state(self)->floating_link_ticked = YES;
				  host_animate_panel(self);
			  } else
				  host_step_bottom_reveal(self, host_now());
			});
}
static void
host_seed_fronts(HS *s, SPT *targets, size_t count)
{
	__block struct mkd_space_state seeded = { 0 };
	id topology;
	size_t i, remaining = 0;

	/* The worker only needs unresolved Space IDs, never NSScreen objects.
	 */
	for (i = 0; i < count; i++) {
		char key[48];

		mkd_space_key(&targets[i], key);
		if (!mkd_space_front(&s->space_state, key))
			targets[remaining++] = targets[i];
	}
	if (!remaining) {
		free(targets);
		return;
	}
	topology = (id)CFRetain(s->space_topology);
	host_bg_work(
		s, QOS_CLASS_USER_INITIATED, "seedFronts", "seedFronts main",
		^{
		  mkd_space_seed_fronts(&seeded, topology, targets,
		                         remaining);
		},
		^(id owner) {
		  HS *os = host_state(owner);
		  if (os->running &&
		      mkd_space_merge_fronts(&os->space_state, &seeded))
			  host_schedule_measure(owner);
		},
		^{
		  free(targets);
		  CFRelease(topology);
		  mkd_space_clear(&seeded);
		});
}

static void
host_record_front(id self, BOOL seed)
{
	HS *s = host_state(self);
	pid_t pid = frontmost_pid(), finder;
	size_t count, i, first_active = SIZE_MAX;
	int found_on_any = 0;
	SPT *targets;
	struct mkd_space_active act;

	if (pid <= 0 && !seed)
		return;
	if (!s->space_topology)
		mkd_assign(&s->space_topology, mkd_native_managed_displays());
	if (!s->space_topology)
		return;
	targets =
		mkd_space_copy_targets(s->space_topology, &count, !seed, NULL);
	if (!targets)
		return;
	mkd_space_active_init(&act, s->space_topology, targets, count);
	finder = host_finder_pid(s);
	if (pid > 0)
		s->last_front_pid = pid;
	if (s->moves && host_coverage_eligible(s, pid))
		mkd_window_moves_watch(s->moves, pid);
	for (i = 0; pid > 0 && i < count; i++) {
		char key[48];
		int on_space = 0;
		pid_t owner;

		if (!mkd_space_target_active(&targets[i], &act))
			continue;
		if (first_active == SIZE_MAX)
			first_active = i;
		mkd_space_key(&targets[i], key);
		owner = mkd_space_window_owner(s->space_topology, &targets[i],
		                               pid, &on_space);
		if (on_space) {
			found_on_any = 1;
			owner = pid;
		} else if (!owner &&
		           (pid == finder ||
		            !mkd_space_front(&s->space_state, key))) {
			owner = pid;
		}
		if (owner > 0)
			mkd_space_set_front(&s->space_state, key, owner);
	}
	/* Desktop clicks (Finder) and windowless frontmost apps have no
	 * layer-0 window on any active Space; keep the primary active Space
	 * aligned with frontmostApplication rather than a background window.
	 */
	if (pid > 0 && !found_on_any && first_active != SIZE_MAX) {
		char key[48];

		mkd_space_key(&targets[first_active], key);
		mkd_space_set_front(&s->space_state, key, pid);
	}
	if (seed) {
		s->fronts_seeded = YES;
		host_seed_fronts(s, targets, count);
	} else {
		free(targets);
	}
}

static int
host_tray_thickness(HS *s, const SPT *target)
{
	if (!target)
		return s->config.panel.thickness;
	return (int)lround(mkd_panel_bg_surface(s->configuration,
	                                         target->screen,
	                                         (target->fullscreen != 0))
	                           .thickness);
}
static id
host_tray_layout(id self)
{
	HS *s = host_state(self);
	SPT target = { 0 };
	int thickness;
	id groups, g, surf;
	size_t i;
	if (s->tray_layout)
		return s->tray_layout;
	thickness = host_tray_thickness(
		s, host_current_window(self, &target) ? &target : NULL);
	s->tray_thickness = thickness;
	groups = mkd_arr();
	for (i = 0; i < s->host_state.status_count; i++) {
		id key = mkd_integer(s->host_state.statuses[i].pid);
		surf = dget(s->tray_surfaces, key);
		if (!mkd_count(surf))
			continue;
		g = mkd_dict();
		mkd_put(g, "pid", key);
		mkd_put(g, "surfaces", surf);
		mkd_add(groups, g);
	}
	if (s->running)
		mkd_tray_add_keyboard(groups, s->keyboard_active);
	mkd_assign(&s->tray_layout,
	           mkd_tray_layout(groups, thickness, &s->tray_width));
	return s->tray_layout;
}

static double
host_status_total(id self)
{
	host_tray_layout(self);
	return host_state(self)->tray_width;
}

static BOOL
host_send_status_command(id self, id port, const char *verb, id argument)
{
	HS *s = host_state(self);
	int direct = mkd_length(port) ?
	                     mkd_status_host_command(s->tray_transport,
	                                              mkd_cstr(port), verb,
	                                              mkd_cstr(argument)) :
	                     -1;
	return direct >= 0 ? direct != 0 :
	                     mkd_remote_command(port, verb, argument) != 0;
}

static int
host_popup_can_interact(void *ctx)
{
	HS *s = host_state((id)ctx);
	return s->running && !mkd_overview_active(&s->overview);
}

static id
host_panel_hit(CGPoint pt, id *win_out, id *comp_out, void *ctx)
{
	HS *s = host_state((id)ctx);
	unsigned long i, n = mkd_count(s->windows);
	for (i = 0; i < n; i++) {
		id w = mkd_at(s->windows, i), comp, cv, sup;
		SPT target;
		CGPoint wpt, hpt;
		if (!mkd_visible(w) ||
		    ((target = space_target(w)).space &&
		     !(s->current_panels ?
		               MSG1(BOOL, s->current_panels,
		                    "containsIndex:", unsigned long, i) :
		               HOST_CUR(s, &target))) ||
		    !CGRectContainsPoint(mkd_frame(w), pt) ||
		    ((comp = host_composition_in(w)) &&
		     !CGRectContainsPoint(view_screen_rect(w, comp), pt)))
			continue;
		wpt = MSG1(CGPoint, w, "convertPointFromScreen:", CGPoint, pt);
		cv = MID(w, "contentView");
		sup = cv ? MID(cv, "superview") : nil;
		hpt = sup ? MSG2(CGPoint, sup,
		                 "convertPoint:fromView:", CGPoint, wpt, id,
		                 nil) :
		            wpt;
		*win_out = w;
		*comp_out = comp;
		return cv ? MSG1(id, cv, "hitTest:", CGPoint, hpt) : nil;
	}
	return nil;
}

static int
host_owns_popup_view(int kind, id view, void *ctx)
{
	HS *s = host_state((id)ctx);
	unsigned long i, n = mkd_count(s->windows);
	if (!view || (kind == MKD_PS_TRAY_LOCAL &&
	              (!MSG1(BOOL, view, "isKindOfClass:", id,
	                     (id)mkd_tray_item_view_class()) ||
	               !mkd_tray_item_is_local_keyboard(view))))
		return 0;
	for (i = 0; i < n; i++) {
		id w = mkd_at(s->windows, i), p, list = nil;
		if (!mkd_visible(w))
			continue;
		if (kind == MKD_PS_APP) {
			p = host_view_in(nil, NULL, w);
			p = p ? MID(p, "iconTaskManager") : nil;
			list = p ? MID(p, "taskButtons") : nil;
		} else if (kind == MKD_PS_TRAY_LOCAL) {
			p = host_composition_in(w);
			list = p ? MID(p, "subviews") : nil;
		}
		if (IDX_OF(list, view) != (unsigned long)LONG_MAX)
			return 1;
	}
	return 0;
}

static void
host_popup_dismiss_remote(enum mkd_popup_surface kind, pid_t pid, id port,
                          void *ctx)
{
	id self = (id)ctx, tp;
	HS *s = host_state(self);
	if (kind == MKD_PS_MENU) {
		if (mkd_length((tp = mkd_length(port) ?
		                              port :
		                              host_surface_port(
						      s->menu_surfaces, pid))))
			mkd_remote_command(tp, "remote-close", STR(""));
	} else if (kind == MKD_PS_TRAY) {
		if ((pid <= 0 || mkd_status_host_command_pid(
					 s->tray_transport, pid,
					 "remote-popup-close", "") < 0) &&
		    mkd_length((tp = mkd_length(port) ?
		                              port :
		                              host_surface_port(
						      s->tray_surfaces, pid))))
			host_send_status_command(
				self, tp, "remote-popup-close", STR(""));
	}
}

static void
host_popup_schedule_main(const char *tag, void (^work)(void),
                         void (^cleanup)(void), void *ctx)
{
	HS *s = host_state((id)ctx);
	MW *w = mkd_weak_retain(s->weak_self);
	dispatch_async(dispatch_get_main_queue(), ^{
	  host_weak_try_rel(w, tag, ^(id owner) {
	    (void)owner;
	    if (work)
		    work();
	  });
	  if (cleanup)
		  cleanup();
	});
}

static void
host_popup_retain(void *ctx)
{
	CFRetain((id)ctx);
}

static void
host_popup_release(void *ctx)
{
	CFRelease((id)ctx);
}

static void
host_popup_on_active_changed(const struct mkd_active_popup *active, void *ctx)
{
	id self = (id)ctx;
	HS *s = host_state(self);
	id menu_btn = (active && active->kind == MKD_PS_APP) ?
	                      (id)(uintptr_t)active->id :
	                      nil;
	unsigned long i, n = mkd_count(s->windows);

	for (i = 0; i < n; i++) {
		id w = mkd_at(s->windows, i);
		id view = host_view_in(self, NULL, w);
		id ta = view ? MID(view, "iconTaskManager") : nil;

		if (ta)
			MV1(ta, "setMenuOpenButton:", id, menu_btn);
		if (mkd_visible(w))
			host_sync_tray_highlight_win(self, w, 1);
	}
}

static const struct mkd_panel_popup_ops host_popup_ops = {
	host_popup_can_interact,  host_panel_hit,
	host_owns_popup_view,     host_popup_dismiss_remote,
	host_popup_schedule_main, host_popup_retain,
	host_popup_release,       host_popup_on_active_changed
};
static BOOL
host_apply_menu_end(id self, double end, pid_t pid, id surfaces,
                    BOOL update_menus)
{
	HS *s = host_state(self);
	id key = mkd_integer(pid);
	if (end < 0) {
		BOOL changed =
			mkd_host_menu_end_erase(&s->host_state, pid) != 0;
		ddel(s->menu_surfaces, key);
		host_release_idle_owner(self, pid);
		return changed;
	}
	if (update_menus)
		dset(s->menu_surfaces, key, surfaces);
	host_watch_owner(self, pid);
	return mkd_host_menu_end_set(&s->host_state, pid, end) != 0;
}

static void
host_refresh_fade(id self, HS *s)
{
	if (mkd_fade_sources_update(s->fade_sources, s->tray_surfaces))
		host_publish_fade_windows(self, NULL);
}

static void
host_dirty_measure(id self)
{
	HS *s = host_state(self);
	s->move_measure = s->last_layouts_valid = NO;
	host_schedule_reveal_measure(self);
}

static void
host_attach_pid(id self, pid_t pid)
{
	host_attach_status_owners(self,
	                          MSG1(id, CLS("NSSet"), "setWithObject:", id,
	                               mkd_integer(pid)));
}
static void
host_remote_changed(id self, SEL cmd, id message, id kind)
{
	HS *s = host_state(self);
	id data = mkd_remote_decode(message), pid_obj, surfaces, end_obj;
	pid_t pid;
	if ((void)cmd, !mkd_kind(data, "NSDictionary"))
		return;
	pid_obj = mkd_get(data, "pid");
	surfaces = mkd_get(data, "surfaces");
	if (!mkd_kind(pid_obj, "NSNumber") ||
	    !mkd_kind(surfaces, "NSArray") || (pid = nsint(pid_obj)) <= 0)
		return;
	if (mkd_eqs(kind, "tray")) {
		if (!s->receiving_status_capability &&
		    mkd_status_host_has_pid(s->tray_transport, pid))
			return;
		if (s->coordinates_status) {
			id wanted = MC("NSMutableSet", "set"),
			   pkey = mkd_integer(pid), pixels;
			CFArrayRef retired;
			unsigned long i, n = mkd_count(surfaces);
			BOOL hosted = dget(s->tray_surfaces, pkey) != nil ||
			              mkd_status_host_has_pid(
					      s->tray_transport, pid);
			dset(s->tray_surfaces, pkey, surfaces);
			host_watch_owner(self, pid);
			host_refresh_fade(self, s);
			mkd_assign(&s->tray_layout, nil);
			for (i = 0; i < n; i++) {
				id item = mkd_at(surfaces, i), port, win;
				if (!mkd_kind(item, "NSDictionary"))
					continue;
				if (mkd_kind((port = mkd_get(item, "port")),
				              "NSString"))
					MV1(s->source_layouts,
					    "forgetPort:", id, port);
				if (mkd_flag(mkd_get(item, "raster")) &&
				    (win = mkd_get(item, "window")))
					mkd_add(wanted, win);
			}
			pixels = dget(s->tray_pixels, pkey);
			if ((retired = mkd_retired_set_keys(
				     (CFDictionaryRef)pixels,
				     (CFSetRef)wanted))) {
				if (CFArrayGetCount(retired) && pixels)
					MV1(pixels,
					    "removeObjectsForKeys:", id,
					    ((id)retired));
				CFRelease(retired);
			}
			if (!hosted && s->owns_session_endpoint)
				host_attach_pid(self, pid);
		}
	} else if (mkd_eqs(kind, "menu") &&
	           mkd_kind((end_obj = mkd_get(data, "end")), "NSNumber"))
		host_apply_menu_end(self, mkd_double(end_obj), pid, surfaces,
		                    YES);
	else
		return;
	host_dirty_measure(self);
}
static void
host_layout_remote_menu(id self, id window, pid_t pid)
{
	HS *s = host_state(self);
	SPT target = space_target(window);
	char target_key[48];
	id list = dget(s->menu_surfaces, mkd_integer(pid)), selected = nil,
	   comp, titles, view, port, titles_arr;
	unsigned long i, n = mkd_count(list);
	mkd_space_key(&target, target_key);
	for (i = 0; i < n && !selected; i++)
		if (mkd_eq_cstr(mkd_get(mkd_at(list, i), "target"),
		                target_key))
			selected = mkd_at(list, i);
	if (!selected)
		selected = first_obj(list);
	comp = host_composition_in(window);
	titles = host_global_menu_in(window);
	view = host_view_in(self, NULL, window);
	if (!view || !MB(view, "contentFits") || !selected) {
		if (titles) {
			if (!view || !MB(view, "contentFits"))
				MV(titles, "removeFromSuperview");
			else {
				if (!MID(titles, "superview"))
					MV1(comp, "addSubview:", id, titles);
				if (MB(titles, "showsOwner"))
					MV(titles, "clear");
			}
		}
		return;
	}
	if (!titles)
		titles = host_ensure_global_menu_in(self, window);
	else if (!MID(titles, "superview"))
		MV1(comp, "addSubview:", id, titles);
	port = mkd_get(selected, "port");
	if (!mkd_kind(port, "NSString"))
		port = nil;
	titles_arr = mkd_get(selected, "titles");
	if (titles) {
		MV1(titles, "setOwner:", pid_t, pid);
		MSG5(void, titles,
		     "showOwnerTitles:port:window:open:offset:", id,
		     mkd_kind(titles_arr, "NSArray") ? titles_arr :
		                                       MC("NSArray", "array"),
		     id, port, long, 0, long,
		     mkd_int(mkd_get(selected, "open")), CGFloat,
		     MSG(CGFloat, titles, "contentLeft") -
		             mkd_double(mkd_get(selected, "inset")));
		{
			double end = 0.0;

			if (!mkd_host_menu_end_get(&s->host_state, pid,
			                           &end) ||
			    end <= 0.0) {
				double mend = MD(titles, "menuEnd");

				if (mend > 0.0) {
					MV1(view, "setMenuEnd:", CGFloat,
					    mend);
					MV(view, "layoutSubtreeIfNeeded");
				}
			}
		}
	}
}
static void
host_layout_remote_tray(id self, id window)
{
	HS *s = host_state(self);
	id view = host_view_in(self, NULL, window),
	   comp = host_composition_in(window), color = host_text_color(s),
	   wanted;
	double right = view ? MD(view, "trayRight") : 0.0;
	SPT target = space_target(window);
	id items =
		s->space_target_count &&
				target.display == s->space_targets[0].display ?
			host_tray_layout(self) :
			MC("NSArray", "array");
	CGRect vb = view ? mkd_bounds(view) : CGRectZero;
	MW *w = s->weak_self;
	Class rv_cls = mkd_tray_item_view_class();
	unsigned long i, n;
	if (!view || !comp ||
	    !mkd_panel_tray_changed(comp, items,
	                             CGRectMake(right, 0, CGRectGetWidth(vb),
	                                        CGRectGetHeight(vb)),
	                             color))
		return;
	for (wanted = MC("NSMutableSet", "set"), i = 0, n = mkd_count(items);
	     i < n; i++) {
		id item = mkd_at(items, i), key = mkd_get(item, "key"),
		   win_key = mkd_get(item, "window");
		id pdict = dget(s->tray_pixels,
		                mkd_integer(nsint(mkd_get(item, "pid")))),
		   pix = dget(pdict, win_key);
		id remote = mkd_panel_child(comp, key, ^id {
		  return mkd_ar(new_obj(rv_cls));
		});
		id ap;
		mkd_add(wanted, key);
		MV2(remote, "configureTrayItem:pixels:", id, item, id, pix);
		if (!MID(remote, "statusCommand")) {
			id rr = remote;
			MV1(remote,
			    "setStatusCommand:", BOOL(^)(const char *, id),
			    ^BOOL(const char *verb, id argument) {
			      __block BOOL ok = NO;
			      host_weak_run(w, ^(id owner) {
				ok = host_send_status_command(owner,
					                      MID(rr, "port"),
					                      verb, argument);
			      });
			      return ok;
			    });
		}
		ap = MID(remote, "applet");
		if (!MID(remote, "popupPrepare"))
			host_bind_popup_prepare(remote, w, MKD_PS_TRAY);
		if (!MID(remote, "popupOpen"))
			host_bind_popup_open(remote, w, MKD_PS_TRAY_LOCAL);
		if (ap && pix)
			ddel(pdict, win_key);
		mkd_set_frame_if(remote, dict_rect(item, right));
		if (ap) {
			MV1(remote, "setTopEdge:", BOOL, (!s->config.bottom));
			MV1(remote, "setAppletColor:", id, color);
			MV(remote, "drawApplet");
		}
	}
	mkd_panel_remove_children(comp, wanted);
	s->tray_mirror_gen++;
	host_sync_tray_highlight_win(self, window, 0);
}
static void
host_post_source_layouts(id self)
{
	HS *s = host_state(self);
	struct display_primary prims[16];
	size_t nprims;
	id layouts = mkd_dict(), tray_ports = MC("NSMutableSet", "set"),
	   hidden_scale = nil;
	id groups[2] = { s->tray_surfaces, s->menu_surfaces };
	size_t gi;
	unsigned long wi, nwin;
	__block BOOL ok = YES;
	s->source_layouts_deferred = NO;
	for (gi = 0; gi < 2; gi++) {
		id keys = groups[gi] ? MID(groups[gi], "allKeys") : nil;
		unsigned long ki, nk = mkd_count(keys), ii, ni;
		for (ki = 0; ki < nk; ki++) {
			id list = dget(groups[gi], mkd_at(keys, ki));
			for (ii = 0, ni = mkd_count(list); ii < ni; ii++) {
				id port = mkd_get(mkd_at(list, ii), "port");
				if (!mkd_kind(port, "NSString") ||
				    !mkd_length(port))
					continue;
				if (!dget(layouts, port))
					dset(layouts, port, mkd_arr());
				if (gi == 0)
					mkd_add(tray_ports, port);
			}
		}
	}
	if (s->running && !mkd_overview_active(&s->overview)) {
		nprims = host_collect_primaries(s, prims, LEN(prims));
		for (wi = 0, nwin = mkd_count(s->windows); wi < nwin && ok;
		     wi++) {
			id window = mkd_at(s->windows, wi), src_win = window;
			id view = host_view_in(self, NULL, window);
			SPT target;
			BOOL vis;
			__block id scale = nil, spacing = nil, popup = nil;
			vis = mkd_visible(window);
			target = space_target(window);
			if (!vis && !target.fullscreen)
				continue;
			if (target.space &&
			    !(s->current_panels ? MSG1(BOOL, s->current_panels,
			                               "containsIndex:",
			                               unsigned long, wi) :
			                          HOST_CUR(s, &target)))
				continue;
			if (view && mkd_panel_preview_is_mirror(view)) {
				id pw = host_lookup_primary(s, prims, nprims,
				                            target.display);
				if (pw)
					src_win = pw;
			}
			host_foreach_win_rv(src_win, ^(id child) {
			  id cid, rport, plist, cell;
			  CGRect sr;
			  BOOL is_tray;
			  if (!ok)
				  return;
			  cid = MID(child, "identifier");
			  is_tray = PREFIX(cid, "tray/");
			  rport = MID(child, "port");
			  plist = dget(layouts, rport);
			  if (!is_tray || !mkd_length(rport) || !plist ||
			      MB(child, "isHidden"))
				  return;
			  if (!scale) {
				  CGFloat edge = mkd_panel_popup_edge(window);
				  double sp = vis ? mkd_panel_popup_spacing(
							    window) :
					            MKD_PANEL_LARGE_SPACING;
				  if (!isfinite(edge) && !vis &&
				      target.screen) {
					  CGRect scr =
						  mkd_frame(target.screen);
					  int bot = host_popup_cfg(s, &target)
						            .location ==
						    MKD_PANEL_LOCATION_BOTTOM;
					  edge = bot ? CGRectGetMinY(scr) :
						       CGRectGetMaxY(scr);
				  }
				  scale = mkd_number(
					  MD(window, "backingScaleFactor"));
				  spacing = mkd_number(sp);
				  popup = isfinite(edge) ? mkd_number(edge) :
					                   nil;
			  }
			  sr = view_screen_rect(src_win, child);
			  if (src_win != window)
				  sr.origin.y += mkd_frame(window).origin.y -
					         mkd_frame(src_win).origin.y;
			  if (!vis && target.screen) {
				  CGRect scr = mkd_frame(target.screen);
				  int bot = host_popup_cfg(s, &target)
					            .location ==
					    MKD_PANEL_LOCATION_BOTTOM;
				  sr.origin.y = bot ? CGRectGetMinY(scr) :
					              CGRectGetMaxY(scr) -
					                        sr.size.height;
			  }
			  cell = (MB(child, "raster") ||
				  MB(child, "interactive")) &&
				                 is_tray ?
				         MSG1(id, CLS("NSValue"),
				              "valueWithSize:", CGSize,
				              mkd_bounds(child).size) :
				         nil;
			  if (!append_placement(
				      plist,
				      mkd_integer(ML(child, "sourceWindow")),
				      sr, scale, spacing, popup, cell,
				      vis ? 1 : 0,
				      MID(child, "applet") != nil))
				  ok = NO;
			});
		}
		if (!ok)
			return;
	}
	if (s->running) {
		id tlayout = s->tray_layout ? s->tray_layout :
		                              host_tray_layout(self);
		unsigned long ti, nt = mkd_count(tlayout);
		for (ti = 0; ti < nt; ti++) {
			id item = mkd_at(tlayout, ti),
			   port = mkd_get(item, "port");
			id plist = dget(layouts, port),
			   win = mkd_get(item, "window");
			if (!mkd_flag(mkd_get(item, "raster")) ||
			    !mkd_kind(port, "NSString") || !plist ||
			    mkd_layout_has_window((CFArrayRef)plist,
			                           (CFTypeRef)win))
				continue;
			if (!hidden_scale) {
				id src = mkd_count(s->windows) ?
				                 first_obj(s->windows) :
				                 MC("NSScreen", "mainScreen");
				hidden_scale = mkd_number(
					src ? MD(src, "backingScaleFactor") :
					      1.0);
			}
			if (!append_placement(
				    plist, win, CGRectZero, hidden_scale, nil,
				    nil,
				    MSG1(id, CLS("NSValue"), "valueWithSize:",
				         CGSize, dict_rect(item, 0.0).size),
				    0, mkd_panel_tray_widget(item) != nil))
				return;
		}
	}
	MV2(s->source_layouts, "publish:sender:", id, layouts, BOOL(^)(id, id),
	    ^BOOL(id port, id frames) {
	      id payload;
	      if (host_send_status_command(self, port, "remote-layout",
		                           mkd_remote_encode(frames)))
		      return YES;
	      if (mkd_status_host_has(s->tray_transport, mkd_cstr(port)) ||
		  !mkd_has(tray_ports, port))
		      return NO;
	      payload = mkd_dict();
	      mkd_put(payload, "port", port);
	      mkd_put(payload, "frames", frames);
	      mkd_dnc_post(
		      mkd_remote_channel("org.makde.panel.source-layout"),
		      mkd_remote_encode(payload), nil);
	      return YES;
	    });
}
static void
host_post_status_layout(id self)
{
	HS *s = host_state(self);
	struct mkd_host_state *state = &s->host_state;
	struct mkd_status_layout layout;
	SPT target = { 0 };
	id window;
	size_t i;

	if (!s->coordinates_status || !state->status_count ||
	    !(window = host_current_window(self, &target)))
		return;
	layout.parent = target.parent;
	layout.thickness = host_tray_thickness(s, &target);
	layout.visible = !!mkd_visible(window);
	layout.overview = !!mkd_overview_active(&s->overview);
	for (i = 0; i < state->status_count; i++) {
		pid_t pid = state->statuses[i].pid;
		char msg[160];
		int direct;

		if (!mkd_host_status_message(&state->statuses[i], layout, msg,
		                              sizeof(msg)))
			continue;
		direct = mkd_status_host_command_pid(
			s->tray_transport, pid, "remote-status-layout", msg);
		if (direct < 0 &&
		    !host_send_status_command(
			    self, host_surface_port(s->tray_surfaces, pid),
			    "remote-status-layout", STR(msg)))
			mkd_dnc_post(STR("org.makde.panel.status-layout"),
			              STR(msg), nil);
		/* Zero means the direct send failed and needs a retry. */
		if (direct != 0)
			mkd_host_status_mark_sent(state, i, pid, layout);
	}
}

static id
host_status_state(id self)
{
	char buf[PATH_MAX];
	(void)self;
	mkd_host_status_state_dir_for("panel", buf, sizeof(buf));
	return STR(buf);
}

static void
host_stop_owner_watch(HS *s, id key)
{
	id w = dget(s->owner_exits, key);
	if (w)
		mkd_owner_watch_stop(nsptr(w));
	ddel(s->owner_exits, key);
}
static void
host_owner_exited(id self, pid_t pid)
{
	HS *s = host_state(self);
	char path[PATH_MAX], msg[32];
	id key = mkd_integer(pid), mstr;
	if (pid == s->finder_pid)
		s->finder_pid_valid = NO;
	mkd_panel_popup_owner_exited(&s->popup, pid);
	host_stop_owner_watch(s, key);
	mkd_window_moves_forget(s->moves, pid);
	mkd_space_forget_pid(&s->space_state, pid);
	if (host_apply_menu_end(self, -1.0, pid, nil, NO) &&
	    pid == frontmost_pid())
		host_dirty_measure(self);
	snprintf(msg, sizeof(msg), "%d -1", pid);
	mstr = STR(msg);
	ddel(s->status_rebinds, key);
	mkd_status_host_forget(s->tray_transport, pid);
	snprintf(path, sizeof(path), "%s/status.pids",
	         mkd_fsrep(host_status_state(self)));
	mkd_status_record_forget(path, pid);
	host_status_changed(self, mstr);
	host_schedule_frame_refresh(self);
}
static void
host_watch_owner(id self, pid_t pid)
{
	HS *s = host_state(self);
	id key = mkd_integer(pid);
	struct mkd_owner_watch *prev = nsptr(dget(s->owner_exits, key)), *w;
	MW *wk = s->weak_self;
	w = mkd_owner_watch_update(
		prev, pid, ^(const struct mkd_owner_watch *tok) {
		  host_weak_run(wk, ^(id owner) {
		    if (nsptr(dget(host_state(owner)->owner_exits,
			           mkd_integer(pid))) == tok)
			    host_owner_exited(owner, pid);
		  });
		});
	if (!w)
		ddel(s->owner_exits, key);
	else if (w != prev)
		dset(s->owner_exits, key,
		     MSG1(id, CLS("NSValue"),
		          "valueWithPointer:", const void *, w));
}

static void
host_release_idle_owner(id self, pid_t pid)
{
	HS *s = host_state(self);
	id key = mkd_integer(pid);
	if (!mkd_host_menu_end_has(&s->host_state, pid) &&
	    !dget(s->menu_surfaces, key) && !dget(s->tray_surfaces, key) &&
	    !dget(s->tray_pixels, key) &&
	    !mkd_host_status_has(&s->host_state, pid))
		host_stop_owner_watch(s, key);
}
static void
host_status_changed(id self, id object)
{
	HS *s = host_state(self);
	id parts = object ?
	                   MSG1(id, object, "componentsSeparatedByString:", id,
	                        STR(" ")) :
	                   nil;
	pid_t pid;
	double width;
	if (mkd_count(parts) != 2)
		return;
	pid = (pid_t)nsint(mkd_at(parts, 0));
	width = mkd_double(mkd_at(parts, 1));
	if (pid <= 0 || !isfinite(width) ||
	    (!s->receiving_status_capability &&
	     mkd_status_host_has_pid(s->tray_transport, pid)))
		return;
	mkd_assign(&s->tray_layout, nil);
	if (width < 0) {
		id key = mkd_integer(pid);
		ddel(s->status_rebinds, key);
		mkd_host_status_remove(&s->host_state, pid);
		ddel(s->tray_surfaces, key);
		ddel(s->tray_pixels, key);
		host_refresh_fade(self, s);
		host_release_idle_owner(self, pid);
	} else {
		mkd_host_status_register(&s->host_state, pid);
		host_watch_owner(self, pid);
	}
	host_dirty_measure(self);
}
static void
host_schedule_update(id self, int kind, BOOL changed, void (^block)(id))
{
	HS *s = host_state(self);
	uint64_t ticket = mkd_update_request(&s->updates, kind, changed);
	MW *w;
	if (!ticket)
		return;
	w = mkd_weak_retain(s->weak_self);
	CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
	  char label[48];
	  snprintf(label, sizeof(label), "scheduled update %d", kind);
	  host_weak_try_rel(w, label, ^(id owner) {
	    if (mkd_update_begin(&host_state(owner)->updates, kind, ticket))
		    block(owner);
	  });
	});
	CFRunLoopWakeUp(CFRunLoopGetMain());
}

static void
host_schedule_reveal_measure(id self)
{
	host_state(self)->move_measure = NO;
	host_schedule_update(self, MKD_UPDATE_MEASURE, NO, ^(id o) {
	  host_measure(o, NULL);
	});
}

static void
host_schedule_measure(id self)
{
	mkd_update_invalidate(&host_state(self)->updates);
	host_schedule_reveal_measure(self);
}

static void
host_schedule_frame_refresh_cov(id self, BOOL changed)
{
	host_state(self)->move_measure = NO;
	host_schedule_update(self, MKD_UPDATE_FRAMES, changed, ^(id owner) {
	  HS *os = host_state(owner);
	  if (!os->running)
		  return;
	  os->move_measure = NO;
	  if (os->windows_dirty) {
		  os->windows_dirty = NO;
		  host_build_windows_impl(owner, os->lazy_desktop_pending,
			                  YES);
	  } else {
		  mkd_assign(&os->space_topology,
			      mkd_native_managed_displays());
	  }
	  if (os->front_dirty) {
		  os->front_dirty = NO;
		  mkd_space_reveals_invalidate(&os->space_state);
		  host_record_front(owner, NO);
	  }
	  host_schedule_reveal_measure(owner);
	});
}

static void
host_schedule_frame_refresh(id self)
{
	host_schedule_frame_refresh_cov(self, YES);
}

static void
host_schedule_build_windows(id self)
{
	host_state(self)->windows_dirty = YES;
	host_schedule_frame_refresh(self);
}
static void
schedule_reveal_settle(id self)
{
	HS *s = host_state(self);
	if (!s->running || s->reveal_settle_source)
		return;
	arm_timer(&s->reveal_settle_source, s->weak_self, "revealSettle",
	          (int64_t)(220 * NSEC_PER_MSEC), 20 * NSEC_PER_MSEC, ^(id o) {
		    HS *hs = host_state(o);
		    mkd_cancel_source(&hs->reveal_settle_source);
		    if (hs->running)
			    host_reveal_space(o, NULL, 0);
		  });
}
static void
host_sync_reveal_settle(id self)
{
	HS *s = host_state(self);
	size_t i;
	if (!s->running || s->config.bottom ||
	    mkd_overview_active(&s->overview) || !s->space_targets ||
	    !s->panel_reveals || !s->current_panels) {
		mkd_cancel_source(&s->reveal_settle_source);
		return;
	}
	for (i = 0; i < s->space_target_count && i < s->panel_reveal_count;
	     i++) {
		double rv = s->panel_reveals[i];
		if (s->space_targets[i].fullscreen &&
		    MSG1(BOOL, s->current_panels,
		         "containsIndex:", unsigned long, i) &&
		    rv > 0.0 && rv < 1.0) {
			schedule_reveal_settle(self);
			return;
		}
	}
	mkd_cancel_source(&s->reveal_settle_source);
}
static void
host_reveal_space(id self, SEL cmd, uint64_t space)
{
	HS *s = host_state(self);
	struct mkd_space_active act;
	BOOL changed = NO, vis_changed = NO, partial_fs = NO;
	int bot = s->config.bottom;
	size_t i, matched = 0;
	unsigned long nwin = mkd_count(s->windows);
	(void)cmd;
	if (!s->running)
		return;
	if (s->panel_reveal_count != s->space_target_count ||
	    (s->space_target_count && !s->panel_reveals)) {
		mkd_space_reveals_invalidate(&s->space_state);
		host_schedule_reveal_measure(self);
		return;
	}
	mkd_space_active_init(&act, s->space_topology, s->space_targets,
		               s->space_target_count);
	for (i = 0; i < s->space_target_count && i < nwin; i++) {
		SPT target = s->space_targets[i];
		id win = mkd_at(s->windows, i);
		BOOL is_cur = s->current_panels &&
			      MSG1(BOOL, s->current_panels,
			           "containsIndex:", unsigned long, i);
		BOOL on_space, want;
		double amount;
		if (!target.fullscreen) {
			s->panel_reveals[i] = 1.0;
			continue;
		}
		if (!is_cur) {
			s->panel_reveals[i] = 0.0;
			if (target.screen)
				host_position_reveal_window(self, i, win,
					                    target, 0.0);
			if (host_set_vis(self, win, &target, NO, 0.0))
				vis_changed = changed = YES;
			continue;
		}
		if (!target.screen ||
		    (space && target.space != space && target.parent != space))
			continue;
		matched++;
		on_space = mkd_space_target_active(&target, &act);
		amount = host_effective_reveal(s, i, on_space, 1);
		if (mkd_overview_active(&s->overview))
			continue;
		s->panel_reveals[i] = amount;
		if (!bot && amount > 0.0 && amount < 1.0)
			partial_fs = YES;
		if (host_position_reveal_window(self, i, win, target,
		                                amount)) {
			changed = YES;
			s->input_regions_deferred = YES;
		}
		want = isfinite(amount) && amount > 0.0 && on_space;
		if (want && host_needs_primary_promotion(self, &act)) {
			host_promote_primary_views(self, &act);
			changed = YES;
		}
		if (want != (mkd_visible(win) != 0) &&
		    host_set_vis(self, win, &target, on_space, amount))
			vis_changed = changed = YES;
	}
	host_sync_reveal_settle(self);
	if (!mkd_overview_active(&s->overview) &&
	    ((space && !matched) || (!space && !changed && !partial_fs))) {
		id topo = mkd_native_managed_displays();
		size_t nt = 0, j;
		SPT *tg = mkd_space_copy_targets(topo, &nt, NO, NULL);
		BOOL found = NO, same_t = NO, same_c = NO;
		if (topo && tg) {
			for (j = 0; space && !found && j < nt; j++)
				found = tg[j].space == space ||
				        tg[j].parent == space;
			same_c = same_t = nt == s->space_target_count &&
			                  mkd_space_targets_equal(
						  tg, nt, s->space_targets,
						  s->space_target_count);
			for (j = 0; !space && same_c && j < nt; j++)
				if ((s->current_panels &&
				     MSG1(BOOL, s->current_panels,
				          "containsIndex:", unsigned long,
				          j)) !=
				    (mkd_space_current(&tg[j], topo) != 0))
					same_c = NO;
		}
		free(tg);
		if (topo && (space ? found : (!same_t || !same_c))) {
			mkd_assign(&s->space_topology, topo);
			mkd_space_reveals_invalidate(&s->space_state);
			if (!same_t)
				host_schedule_build_windows(self);
			else
				host_schedule_reveal_measure(self);
			changed = NO;
		}
	}
	if (!partial_fs && s->input_regions_deferred)
		host_flush_deferred_input_regions(self);
	if (partial_fs) {
		if (changed || vis_changed)
			s->source_layouts_deferred = YES;
	} else if (vis_changed || changed || s->source_layouts_deferred)
		host_post_source_layouts(self);
}
static void
host_step_bottom_reveal(id self, double now)
{
	HS *s = host_state(self);
	struct mkd_space_active act;
	double amount, show_reveal;
	size_t i;
	unsigned long nwin;
	BOOL vis_changed = NO, settled;
	if (!s->running || mkd_overview_active(&s->overview) ||
	    !s->panel_reveals ||
	    s->panel_reveal_count != s->space_target_count) {
		pause_link(s->bottom_reveal_link);
		return;
	}
	amount =
		fmin(fmax(mkd_panel_motion_value(s->bottom_reveal_motion, now),
		          0.0),
		     1.0);
	show_reveal = s->bottom_reveal_motion.target > 0.0 ?
	                      fmax(amount, 1e-6) :
	                      amount;
	nwin = mkd_count(s->windows);
	mkd_space_active_init(&act, s->space_topology, s->space_targets,
	                      s->space_target_count);
	for (i = 0; i < s->space_target_count && i < nwin; i++) {
		SPT target = s->space_targets[i];
		id win;
		BOOL on_space;
		if (!target.screen || !target.fullscreen ||
		    !MSG1(BOOL, s->current_panels,
		          "containsIndex:", unsigned long, i))
			continue;
		s->panel_reveals[i] = show_reveal;
		win = mkd_at(s->windows, i);
		if (host_position_reveal_window(self, i, win, target, amount))
			s->input_regions_deferred = YES;
		on_space = mkd_space_target_active(&target, &act);
		if (on_space && show_reveal > 0.0 &&
		    host_needs_primary_promotion(self, &act)) {
			host_promote_primary_views(self, &act);
			vis_changed = YES;
		}
		if (host_set_vis(self, win, &target, on_space, show_reveal))
			vis_changed = YES;
	}
	settled = !mkd_panel_motion_active(s->bottom_reveal_motion, now);
	if (settled) {
		pause_link(s->bottom_reveal_link);
		if (s->input_regions_deferred)
			host_flush_deferred_input_regions(self);
	}
	if (vis_changed || settled)
		host_post_source_layouts(self);
}
static void
host_tick_bottom_reveal(id self)
{
	HS *s = host_state(self);
	CGPoint pt;
	unsigned long nwin, buttons;
	size_t i;
	int want;
	double now;
	BOOL found = NO;
	if (!s->running || mkd_overview_active(&s->overview) ||
	    !s->panel_reveals ||
	    s->panel_reveal_count != s->space_target_count)
		return;
	pt = MSG(CGPoint, CLS("NSEvent"), "mouseLocation");
	buttons = MSG(unsigned long, CLS("NSEvent"), "pressedMouseButtons");
	nwin = mkd_count(s->windows);
	want = s->bottom_reveal_motion.target > 0.0 ? 1 : 0;
	for (i = 0; i < s->space_target_count && i < nwin; i++) {
		SPT target = s->space_targets[i];
		CGRect sf;
		BOOL in_x;
		if (!target.screen || !target.fullscreen ||
		    !MSG1(BOOL, s->current_panels,
		          "containsIndex:", unsigned long, i))
			continue;
		found = YES;
		sf = mkd_frame(target.screen);
		in_x = pt.x >= CGRectGetMinX(sf) && pt.x <= CGRectGetMaxX(sf);
		if (in_x && pt.y <= CGRectGetMinY(sf) + 2.0)
			want = 1;
		else if (want && !buttons &&
		         (!in_x || pt.y > CGRectGetMinY(sf) +
		                                   fmin(s->config.panel
		                                                .thickness,
		                                        sf.size.height) +
		                                   16.0))
			want = 0;
	}
	if (!found || (double)want == s->bottom_reveal_motion.target)
		return;
	now = host_now();
	mkd_panel_motion_retarget(&s->bottom_reveal_motion, !want, now);
	ensure_display_link(self, &s->bottom_reveal_link,
	                    MKD_SEL("bottomRevealFrame:"));
	host_step_bottom_reveal(self, now);
}

void
mkd_panel_host_tick_bottom_reveal(id host)
{
	if (host)
		host_tick_bottom_reveal(host);
}
static void
sync_bottom_reveal_timer(id self)
{
	HS *s = host_state(self);
	MW *w = s->weak_self;
	unsigned long mask = (1UL << 5) | (1UL << 2) | (1UL << 4) |
	                     (1UL << 6) | (1UL << 7) | (1UL << 26) |
	                     (1UL << 27);
	id frv, mon;
	size_t i;
	int need = 0;
	if (s->running && s->config.bottom && s->current_panels &&
	    (!(frv = mkd_get(s->configuration, "fullscreenReveal")) ||
	     mkd_flag(frv)))
		for (i = 0; i < s->space_target_count && !need; i++)
			need = s->space_targets[i].screen &&
			       s->space_targets[i].fullscreen &&
			       MSG1(BOOL, s->current_panels,
			            "containsIndex:", unsigned long, i);
	if (!need)
		return clear_bottom_reveal_timer(s);
	if (!s->bottom_global_monitor &&
	    (mon = MSG2(id, CLS("NSEvent"),
	                "addGlobalMonitorForEventsMatchingMask:handler:",
	                unsigned long, mask, void (^)(id), ^(id ev) {
			  (void)ev;
			  host_weak_try(w, "bottomRevealGlobal", ^(id o) {
			    host_tick_bottom_reveal(o);
			  });
			})))
		assign_owned(&s->bottom_global_monitor, (id)CFRetain(mon));
	if (!s->bottom_local_monitor &&
	    (mon = MSG2(id, CLS("NSEvent"),
	                "addLocalMonitorForEventsMatchingMask:handler:",
	                unsigned long, mask, id (^)(id), ^id(id ev) {
			  host_weak_try(w, "bottomRevealLocal", ^(id o) {
			    host_tick_bottom_reveal(o);
			  });
			  return ev;
			})))
		assign_owned(&s->bottom_local_monitor, (id)CFRetain(mon));
	host_tick_bottom_reveal(self);
}

static BOOL
host_can_attach_status(HS *s)
{
	return s->running && s->owns_session_endpoint &&
	       s->coordinates_status &&
	       !mkd_status_startup_pending(&s->status_startup);
}
static id
host_hosted_status_owners(id self, BOOL with_tray)
{
	id record = mkd_path_join(host_status_state(self), "status.pids");
	id hosted = MC("NSMutableSet", "set");
	id contents = MSG3(id, CLS("NSString"),
	                   "stringWithContentsOfFile:encoding:error:", id,
	                   record, unsigned long, UTF8_ENCODING, id *, NULL);
	id lines = contents ? MSG1(id, contents,
	                           "componentsSeparatedByString:", id,
	                           STR("\n")) :
	                      nil;
	unsigned long i, n = mkd_count(lines);
	for (i = 0; i < n; i++) {
		int v = nsint(mkd_at(lines, i));
		if (v > 0)
			mkd_add(hosted, mkd_integer(v));
	}
	if (with_tray)
		MV1(hosted, "addObjectsFromArray:", id,
		    MID(host_state(self)->tray_surfaces, "allKeys"));
	return hosted;
}
static void
host_attach_status_owners(id self, id discovered)
{
	HS *s = host_state(self);
	id state = host_status_state(self);
	id hosted = host_hosted_status_owners(self, NO);
	id owners = discovered ? MID(discovered, "mutableCopy") :
	                         MC("NSMutableSet", "new");
	id list;
	unsigned long i, n;
	MW *w = s->weak_self;
	MV1(owners, "addObjectsFromArray:", id,
	    MID(s->tray_surfaces, "allKeys"));
	if (!s->status_pending)
		assign_owned(&s->status_pending, MC("NSMutableSet", "new"));
	list = MID(owners, "allObjects");
	for (i = 0, n = mkd_count(list); i < n; i++) {
		id pid_obj = mkd_at(list, i);
		pid_t pid = nsint(pid_obj);
		id port = host_surface_port(s->tray_surfaces, pid), rebind;
		char path[PROC_PIDPATHINFO_MAXSIZE] = { 0 };
		uint64_t birth;
		if ((mkd_length(port) &&
		     mkd_status_host_has(s->tray_transport,
		                          mkd_cstr(port))) ||
		    (mkd_has(hosted, pid_obj) && !mkd_length(port)) ||
		    mkd_has(s->status_pending, pid_obj) || pid == getpid() ||
		    proc_pidpath(pid, path, sizeof(path)) <= 0 ||
		    strstr(path, "WindowServer") ||
		    mkd_host_disposable_owner(pid))
			continue;
		birth = mkd_status_owner_birth(pid);
		rebind = dget(s->status_rebinds, pid_obj);
		if (!birth || (mkd_length(port) && rebind &&
		               mkd_u64v(rebind) == birth))
			continue;
		if (mkd_length(port))
			dset(s->status_rebinds, pid_obj, mkd_u64(birth));
		mkd_add(s->status_pending, pid_obj);
		host_watch_owner(self, pid);
		if (!mkd_status_launch(
			    s->status_launches, s->root, state, pid,
			    ^(int success) {
			      host_weak_run(w, ^(id owner) {
				id key = mkd_integer(pid);
				MV1(host_state(owner)->status_pending,
				    "removeObject:", id, key);
				if (!success)
					ddel(host_state(owner)->status_rebinds,
					     key);
			      });
			    })) {
			MV1(s->status_pending, "removeObject:", id, pid_obj);
			ddel(s->status_rebinds, pid_obj);
		}
	}
	CFRelease(owners);
}
static void
host_status_items_changed(id self)
{
	HS *s = host_state(self);
	unsigned long gen;
	CFSetRef hosted_ref;
	__block CFSetRef owners = NULL;
	if (!host_can_attach_status(s))
		return;
	if (s->status_scan_pending) {
		s->status_scan_queued = YES;
		return;
	}
	s->status_scan_pending = YES;
	s->status_scan_queued = NO;
	gen = s->generation;
	hosted_ref = (CFSetRef)CFRetain(host_hosted_status_owners(self, YES));
	host_bg_work(
		s, QOS_CLASS_UTILITY, "statusItemsChanged",
		"statusItemsChanged main",
		^{
		  owners = mkd_status_discover(hosted_ref);
		  CFRelease(hosted_ref);
		},
		^(id host) {
		  HS *hs = host_state(host);
		  if (!hs->running || hs->generation != gen)
			  return;
		  hs->status_scan_pending = NO;
		  if (owners)
			  host_attach_status_owners(host, (id)owners);
		  if (hs->status_scan_queued)
			  hs->status_scan_queued = NO,
			  host_status_items_changed(host);
		},
		^{
		  if (owners)
			  CFRelease(owners);
		});
}
static void
notify_released_frames(id host, CFDataRef batch)
{
	HS *hs = host_state(host);
	const struct released_frame *items =
		(const struct released_frame *)CFDataGetBytePtr(batch);
	size_t j, n = (size_t)CFDataGetLength(batch) / sizeof(*items);
	if (!hs->tray_transport)
		return;
	for (j = 0; j < n; j++) {
		char arg[64];
		snprintf(arg, sizeof(arg), "%llu %u",
		         (unsigned long long)items[j].identity,
		         items[j].surface);
		mkd_status_host_command_pid(hs->tray_transport,
		                             items[j].owner,
		                             "remote-pixels-released", arg);
	}
}
struct updated_frame {
	pid_t pid;
	uint64_t identity;
	IOSurfaceRef surface;
};

static void
host_read_tray_pixels(id self)
{
	mkd_tx_begin();
	mkd_try_log("readTrayPixels", ^{
	  HS *s = host_state(self);
	  struct released_frame released[32];
	  struct updated_frame updated[32];
	  size_t nreleased = 0, nupdated = 0;
	  unsigned i;
	  for (i = 0; i < 32 && MACH_PORT_VALID(s->tray_pixel_port); i++) {
		  pid_t pid = 0;
		  uint64_t identity = 0;
		  IOSurfaceRef surface = NULL;
		  mach_port_t control = MACH_PORT_NULL;
		  kern_return_t res = mkd_status_receive_pixels(
			  s->tray_pixel_port, 0, &pid, &identity, &surface,
			  &control);
		  BOOL admitted, known = NO, drawn = NO;
		  id tlist, pkey;
		  unsigned long ti, nt;
		  if (res == MACH_RCV_TIMED_OUT)
			  break;
		  if (res != KERN_SUCCESS)
			  continue;
		  admitted = !control ||
			     mkd_status_host_accepts(s->tray_transport, pid,
			                             control);
		  pkey = mkd_integer(pid);
		  tlist = dget(s->tray_surfaces, pkey);
		  for (ti = 0, nt = mkd_count(tlist); ti < nt; ti++) {
			  id item = mkd_at(tlist, ti);
			  if (mkd_flag(mkd_get(item, "raster")) &&
			      mkd_u64v(mkd_get(item, "window")) == identity) {
				  known = YES;
				  drawn = mkd_panel_tray_widget(item) != nil;
				  break;
			  }
		  }
		  if (!admitted || !known) {
			  s->tray_pixel_rejects++;
			  if (admitted && !known && control)
				  mkd_status_host_retry(s->tray_transport, pid,
					                control, identity);
		  }
		  if (MACH_PORT_VALID(control))
			  mach_port_deallocate(mach_task_self(), control);
		  if (admitted && known && !drawn) {
			  id pdict = dget(s->tray_pixels, pkey),
			     id_key = mkd_u64(identity);
			  IOSurfaceRef old;
			  size_t ui;
			  if (!pdict) {
				  pdict = mkd_dict();
				  dset(s->tray_pixels, pkey, pdict);
			  }
			  old = (IOSurfaceRef)dget(pdict, id_key);
			  if (old && old != surface && nreleased < 32)
				  released[nreleased++] =
					  (struct released_frame){
						  pid, identity,
						  IOSurfaceGetID(old)
					  };
			  dset(pdict, id_key, (id)surface);
			  for (ui = 0; ui < nupdated; ui++) {
				  if (updated[ui].pid == pid &&
				      updated[ui].identity == identity) {
					  updated[ui].surface = surface;
					  break;
				  }
			  }
			  if (ui == nupdated && nupdated < 32)
				  updated[nupdated++] = (struct updated_frame){
					  pid, identity, surface
				  };
		  }
		  CFRelease(surface);
	  }
	  if (nupdated) {
		  const struct updated_frame *up = updated;
		  size_t nu = nupdated;
		  host_foreach_rv(s, ^(id v) {
		    pid_t vp = MSG(pid_t, v, "owner");
		    long vw = ML(v, "sourceWindow");
		    size_t ui;
		    for (ui = 0; ui < nu; ui++) {
			    if (up[ui].pid == vp &&
				(long)up[ui].identity == vw) {
				    MV1(v, "setPixels:", id,
					(id)up[ui].surface);
				    break;
			    }
		    }
		  });
		  s->tray_mirror_gen++;
		  host_refresh_tray_mirrors(self);
	  }
	  if (nreleased) {
		  MW *w = mkd_weak_retain(s->weak_self);
		  CFDataRef batch = CFDataCreate(
			  NULL, (const UInt8 *)released,
			  (CFIndex)(nreleased * sizeof(*released)));
		  MV1(CLS("CATransaction"),
		      "setCompletionBlock:", void (^)(void), ^{
			host_weak_run(w, ^(id host) {
			  if (batch)
				  notify_released_frames(host, batch);
			});
			mkd_weak_release(w);
			mkd_rel((id)batch);
		      });
	  }
	});
	mkd_tx_commit();
}
static void
host_reset_status_port(id host, pid_t pid, id port, BOOL watch)
{
	HS *hs = host_state(host);
	mkd_host_status_invalidate(&hs->host_state, pid);
	MV1(hs->source_layouts, "forgetPort:", id, port);
	if (watch)
		host_watch_owner(host, pid);
	host_schedule_reveal_measure(host);
}
static void host_finish_status_startup(id);

static id early_host_ref;
static MW *early_host_weak;
static int early_status_hold_rel;
static struct mkd_status_notice *early_status_notice;
static struct mkd_window_events *early_window_events;
static dispatch_group_t early_tx_done, early_ev_done;
static char early_mask_dir[PATH_MAX];
static const char *early_mask_loc;
static struct mkd_panel_config early_mask_cfg;
static int early_ev_armed;
static struct early_tx_state {
	struct mkd_status_launches *status_launches;
	struct mkd_status_startup status_startup;
	struct mkd_owner_watch *status_startup_watch;
	int status_startup_token;
	BOOL status_startup_watched;
	mach_port_t tray_pixel_port;
	dispatch_source_t tray_pixel_source;
	struct mkd_status_host *tray_transport;
	int active, adopted, tx_sent;
} early_tx;

static void
early_send_transport(void)
{
	early_start_ev();
	if (early_tx.active &&
	    !__atomic_exchange_n(&early_tx.tx_sent, 1, __ATOMIC_ACQ_REL)) {
		if (early_tx_done) {
			dispatch_group_wait(early_tx_done,
			                    DISPATCH_TIME_FOREVER);
			dispatch_release(early_tx_done);
			early_tx_done = NULL;
		}
		mkd_panel_transport();
	}
}

static void
early_release_status_hold(void)
{
	if (!__atomic_exchange_n(&early_status_hold_rel, 1,
	                         __ATOMIC_ACQ_REL)) {
		mkd_panel_ready_release();
	}
}

static MW *
early_host_get(void)
{
	return __atomic_load_n(&early_host_weak, __ATOMIC_ACQUIRE);
}

static void
early_host_set(MW *w)
{
	MW *next = w ? mkd_weak_retain(w) : NULL;
	MW *prev =
		__atomic_exchange_n(&early_host_weak, next, __ATOMIC_ACQ_REL);
	if (prev)
		mkd_weak_release(prev);
}

static void host_release_status_hold(HS *s);

static void
host_handle_status_control(id host, pid_t pid, const char *verb,
                           const char *argument)
{
	HS *hs = host_state(host);
	id arg_str = STR(argument);

	hs->receiving_status_capability = YES;
	if (!strcmp(verb, "retry"))
		host_reset_status_port(host, pid, arg_str, NO);
	else if (!strcmp(verb, "status") && nsint(arg_str) == pid)
		host_status_changed(host, arg_str);
	else if (!strcmp(verb, "tray")) {
		id data = mkd_remote_decode(arg_str);
		if (mkd_kind(data, "NSDictionary") &&
		    nsint(mkd_get(data, "pid")) == pid)
			host_remote_changed(host, NULL, arg_str, STR("tray"));
	} else if (!strcmp(verb, "popup"))
		mkd_panel_popup_handle_state(&hs->popup, arg_str, pid);
	hs->receiving_status_capability = NO;
}

static void
host_setup_status_startup(MW *w, int use_early, struct mkd_status_startup *st,
                          int *token_out, BOOL *watched_out,
                          struct mkd_owner_watch **watch_out, int *hold_rel)
{
	host_need(mkd_status_startup_begin(st, getenv("MKD_STATUS_SETUP")),
	          "Invalid status-startup token");
	if (!mkd_status_startup_pending(st))
		return;
	__atomic_store_n(hold_rel, 0, __ATOMIC_RELEASE);
	mkd_panel_ready_hold();
	*watched_out =
		notify_register_dispatch(
			st->notice, token_out,
			dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
			^(int token) {
			  (void)token;
			  if (use_early) {
				  early_release_status_hold();
			  } else {
				  id owner = mkd_weak_load(w);
				  if (owner) {
					  host_release_status_hold(
						  host_state(owner));
					  CFRelease(owner);
				  }
			  }
			  dispatch_async(dispatch_get_main_queue(), ^{
			    MW *hw = use_early ? early_host_get() : w;
			    if (hw)
				    host_weak_run(hw, ^(id o) {
				      host_finish_status_startup(o);
				    });
			  });
			}) == NOTIFY_STATUS_OK;
	host_need(*watched_out, "Cannot watch initial status setup");
	*watch_out = mkd_owner_watch_update(
		NULL, st->controller, ^(const struct mkd_owner_watch *watch) {
		  MW *hw = use_early ? early_host_get() : w;
		  if (hw)
			  host_weak_run(hw, ^(id owner) {
			    if (host_state(owner)->status_startup_watch ==
				watch)
				    host_finish_status_startup(owner);
			  });
		});
	host_need(*watch_out != NULL,
	          "Cannot watch status-startup controller");
}

static void
host_start_tray_transport(MW *w, int use_early, mach_port_t *port_out,
                          dispatch_source_t *src_out,
                          struct mkd_status_host **tx_out)
{
	id name = mkd_remote_channel("org.makde.panel.status-pixels");
	mach_port_t port;

	host_need(mkd_status_pixels_listen(mkd_cstr(name), port_out) ==
	                  KERN_SUCCESS,
	          "Cannot register status-pixel receiver");
	*src_out = dispatch_source_create(DISPATCH_SOURCE_TYPE_MACH_RECV,
	                                  *port_out, 0,
	                                  dispatch_get_main_queue());
	host_need(*src_out != NULL, "Cannot create status-pixel event source");
	*tx_out = mkd_status_host_start(
		mkd_cstr(mkd_remote_channel("org.makde.panel.status-control")),
		*port_out,
		^(pid_t pid, const char *port_name) {
		  MW *hw = use_early ? early_host_get() : w;
		  if (hw)
			  host_weak_try(hw, "status peer", ^(id host) {
			    host_reset_status_port(host, pid, STR(port_name),
				                   YES);
			  });
		},
		^(pid_t pid, const char *verb, const char *argument) {
		  MW *hw = use_early ? early_host_get() : w;
		  if (hw)
			  host_weak_try(hw, "status control", ^(id host) {
			    host_handle_status_control(host, pid, verb,
				                       argument);
			  });
		});
	host_need(*tx_out != NULL, "Cannot register status-control receiver");
	dispatch_source_set_event_handler(*src_out, ^{
	  MW *hw = use_early ? early_host_get() : w;
	  if (hw)
		  host_weak_run(hw, ^(id host) {
		    host_read_tray_pixels(host);
		  });
	});
	port = *port_out;
	dispatch_source_set_cancel_handler(*src_out, ^{
	  mkd_status_pixels_close(port);
	});
	dispatch_resume(*src_out);
}

static void
early_tx_start(void)
{
	memset(&early_tx, 0, sizeof(early_tx));
	early_tx.status_launches = mkd_status_launches_create();
	host_need(early_tx.status_launches != NULL,
	          "Cannot create status-launch session");
	host_setup_status_startup(NULL, 1, &early_tx.status_startup,
	                          &early_tx.status_startup_token,
	                          &early_tx.status_startup_watched,
	                          &early_tx.status_startup_watch,
	                          &early_status_hold_rel);
	host_start_tray_transport(NULL, 1, &early_tx.tray_pixel_port,
	                          &early_tx.tray_pixel_source,
	                          &early_tx.tray_transport);
	early_tx.active = 1;
}

static void
host_start_tray_pixels(id self)
{
	HS *s = host_state(self);

	host_start_tray_transport(s->weak_self, 0, &s->tray_pixel_port,
	                          &s->tray_pixel_source, &s->tray_transport);
}

static void
host_run_post_ready(id self)
{
	HS *hs = host_state(self);
	if (!hs->running || hs->post_ready_done)
		return;
	hs->post_ready_done = YES;
	mkd_cancel_source(&hs->post_ready_source);
	if (hs->dock_ready) {
		host_watch_applets(self);
		host_serve_dock(self);
	}
	if (!hs->fronts_seeded)
		host_record_front(self, YES);
	host_sync_moves(hs, NO);
	host_compact_memory(self, 300);
}
static void
host_schedule_post_ready(id self)
{
	HS *s = host_state(self);
	if (!s->running || s->post_ready_scheduled)
		return;
	if (s->owns_session_endpoint &&
	    (!s->dock_ready ||
	     mkd_status_startup_pending(&s->status_startup)))
		return;
	s->post_ready_scheduled = YES;
	if (s->lazy_desktop_pending) {
		MW *w = s->weak_self;
		s->lazy_desktop_pending = NO;
		host_main_async(w, "lazyDesktopPanels", ^(id owner) {
		  HS *os = host_state(owner);
		  if (!os->running)
			  return;
		  os->fronts_seeded = YES;
		  host_build_windows_impl(owner, NO, NO);
		  os->fronts_seeded = NO;
		});
	} else {
		host_schedule_measure(self);
	}
	arm_timer(&s->post_ready_source, s->weak_self, "postReadySetup",
	          (int64_t)(250 * NSEC_PER_MSEC), 20 * NSEC_PER_MSEC, ^(id o) {
		    host_run_post_ready(o);
		  });
}
static struct mkd_dock_session *early_dock_session;
static pid_t early_dock_pid;
static int early_dock_done, early_dock_ok;
static MW *early_dock_host;

static void
dock_ready_signal(int ok)
{
	(void)ok;
	mkd_panel_ready_dock(0);
}
static void
host_dock_session_done(id owner, pid_t pid, int success)
{
	HS *os = host_state(owner);

	if (!os->running || os->dock_pid != pid)
		return;
	os->dock_ready = success != 0;
	mkd_overview_refresh(&os->overview, 0);
	if (success)
		host_publish_fade_windows(owner, NULL);
	if (success) {
		milestone("dock ready");
		host_schedule_post_ready(owner);
	} else {
		fprintf(stderr,
		        "Panel: Dock %d retirement and fade setup failed\n",
		        pid);
	}
}
static void
host_repair_dock(id self, SEL cmd, id app)
{
	HS *s = host_state(self);
	(void)cmd;
	if (!s->owns_session_endpoint || !s->running)
		return;
	mkd_try_log("repairDock", ^{
	  id target_app =
		  app ? app :
			first_obj(MSG1(
				id, CLS("NSRunningApplication"),
				"runningApplicationsWithBundleIdentifier:", id,
				STR("com.apple.dock")));
	  pid_t pid;
	  MW *w;
	  int adopt;
	  if (!target_app) {
		  if (early_dock_session) {
			  STOP_PTR(mkd_dock_session_stop, early_dock_session);
			  early_dock_pid = 0;
			  STOP_PTR(mkd_weak_release, early_dock_host);
		  }
		  mkd_panel_ready_dock(0);
		  fprintf(stderr, "Panel: Dock is absent; applets await Dock "
			          "readiness\n");
		  return;
	  }
	  pid = apppid(target_app);
	  if (!mkd_eqs(MID(target_app, "bundleIdentifier"),
		       "com.apple.dock") ||
	      MB(target_app, "isTerminated") || pid == s->dock_pid)
		  return;
	  adopt = early_dock_session && early_dock_pid == pid;
	  if (!adopt) {
		  if (early_dock_session) {
			  STOP_PTR(mkd_dock_session_stop, early_dock_session);
			  early_dock_pid = 0;
			  STOP_PTR(mkd_weak_release, early_dock_host);
		  }
		  mkd_panel_ready_dock(1);
	  }
	  STOP_PTR(mkd_dock_session_stop, s->dock_session);
	  s->dock_ready = NO;
	  s->dock_pid = pid;
	  w = s->weak_self;
	  s->dock_watch = mkd_owner_watch_update(
		  s->dock_watch, pid, ^(const struct mkd_owner_watch *watch) {
		    host_weak_try(w, "dock exit", ^(id owner) {
		      HS *os = host_state(owner);
		      if (os->dock_watch != watch)
			      return;
		      host_stop_dock_session(os);
		      if (os->badges)
			      mkd_dock_badges_stop(os->badges);
		      mkd_overview_refresh(&os->overview, 0);
		      host_repair_dock(owner, NULL, nil);
		    });
		  });
	  if (adopt) {
		  s->dock_session = early_dock_session;
		  early_dock_session = NULL;
		  early_dock_pid = 0;
		  if (early_dock_done)
			  host_dock_session_done(self, pid, early_dock_ok);
		  else
			  early_dock_host = mkd_weak_retain(w);
		  return;
	  }
	  s->dock_session = mkd_dock_session_start(
		  mkd_fsrep(s->root),
		  mkd_fsrep(mkd_path_join(NSTemporaryDirectory(), "makde")),
		  pid, dock_ready_signal, ^(int success) {
		    host_weak_try(w, "dock session", ^(id owner) {
		      host_dock_session_done(owner, pid, success);
		    });
		  });
	});
}
static void
host_probe_status(id self, id app, BOOL accessory)
{
	HS *s = host_state(self);
	unsigned long generation = s->generation;
	pid_t pid = apppid(app);
	MW *w;

	if (!s->running || !s->owns_session_endpoint ||
	    !s->coordinates_status || pid <= 0 || pid == getpid() ||
	    pid == s->dock_pid || MB(app, "isTerminated"))
		return;
	w = mkd_weak_retain(s->weak_self);
	mkd_status_probe_launch(pid, accessory, ^(int found) {
	  host_weak_try_rel(w, "appLaunched probe", ^(id host) {
	    HS *hs = host_state(host);
	    if (found && hs->generation == generation &&
		host_can_attach_status(hs))
		    host_attach_pid(host, pid);
	  });
	});
}

static void
host_observe_kvo(id self, SEL cmd, id key, id object, id change, void *context)
{
	struct objc_super super = { self, objc_getClass("NSObject") };
	if (object == mkd_ws() && mkd_eqs(key, "runningApplications"))
		return (void)mkd_try_log("KVO runningApplications", ^{
		  id added = dget(change, NSKeyValueChangeNewKey);
		  unsigned long i, n;

		  if (!mkd_kind(added, "NSArray"))
			  return;
		  for (i = 0, n = mkd_count(added); i < n; i++) {
			  id app = mkd_at(added, i);

			  if (!host_state(self)->dock_pid)
				  host_repair_dock(self, NULL, app);
			  /* LSUIElement apps don't send DidLaunch. */
			  if (ML(app, "activationPolicy") == POLICY_ACCESSORY)
				  host_probe_status(self, app, YES);
		  }
		});
	((void (*)(struct objc_super *, SEL, id, id, id,
	           void *))objc_msgSendSuper)(&super, cmd, key, object, change,
	                                      context);
}
static void
applets_changed(void *context)
{
	id host = context;
	mkd_try_log("appletsChanged", ^{
	  HS *s = host_state(host);
	  BOOL keyboard = tray_applets_active("keyboard") != 0;
	  __block int redrew = 0;
	  if (keyboard != s->keyboard_active) {
		  s->keyboard_active = keyboard;
		  mkd_assign(&s->tray_layout, nil);
		  host_schedule_reveal_measure(host);
	  }
	  host_foreach_rv(s, ^(id v) {
	    if (MID(v, "applet")) {
		    MV(v, "drawApplet");
		    redrew = 1;
	    }
	  });
	  if (redrew) {
		  s->tray_mirror_gen++;
		  mkd_tx_begin();
		  host_refresh_tray_mirrors(host);
		  mkd_tx_commit();
	  }
	});
}

static void
badges_changed_cb(id badges, void *ctx)
{
	host_weak_run(ctx, ^(id owner) {
	  if (host_state(owner)->model)
		  MV1(host_state(owner)->model, "setBadges:", id, badges);
	});
}
static void
host_serve_dock(id self)
{
	HS *s = host_state(self);
	id err = nil;
	if (!s->running)
		return;
	if (!s->badges) {
		char svc[64];
		snprintf(svc, sizeof(svc), "org.makde.dockd.%u", getuid());
		mkd_assign(&s->badges, mkd_dock_badges_create(svc));
		mkd_dock_badges_set_changed(s->badges, badges_changed_cb,
		                            s->weak_self);
	}
	if (!mkd_dock_badges_running(s->badges) &&
	    !mkd_dock_badges_start(s->badges, &err))
		fprintf(stderr, "Panel: cannot start dock server: %s\n",
		        mkd_cstr(MID(err, "localizedDescription")));
}
static void
host_watch_applets(id self)
{
	HS *s = host_state(self);
	char tray_dir[PATH_MAX];
	const char *root_fs = mkd_fsrep(s->root);
	if (s->watching_applets || !s->running)
		return;
	s->watching_applets = YES;
	if (!mkd_asset_dir(root_fs, "tray", tray_dir, sizeof(tray_dir)))
		snprintf(tray_dir, sizeof(tray_dir), "%s/build/assets/tray",
		         root_fs);
	tray_applets_watch(tray_dir, applets_changed, self);
}

static void
host_cancel_status_startup_watch(id self)
{
	HS *s = host_state(self);
	STOP_PTR(mkd_owner_watch_stop, s->status_startup_watch);
	if (s->status_startup_watched) {
		notify_cancel(s->status_startup_token);
		s->status_startup_watched = NO;
	}
}

static void
host_release_status_hold(HS *s)
{
	if (early_tx.adopted) {
		early_release_status_hold();
		return;
	}
	if (!__atomic_exchange_n(&s->status_hold_released, 1,
	                         __ATOMIC_ACQ_REL))
		mkd_panel_ready_release();
}

static void
host_finish_status_startup(id self)
{
	HS *s = host_state(self);
	if (!mkd_status_startup_finish(&s->status_startup))
		return;
	host_cancel_status_startup_watch(self);
	milestone("status ready");
	host_release_status_hold(s);
	host_schedule_post_ready(self);
	host_main_async(s->weak_self, "finishStatusStartup", ^(id owner) {
	  host_status_items_changed(owner);
	});
}
static void
host_begin_status_startup(id self)
{
	HS *s = host_state(self);

	host_setup_status_startup(
		s->weak_self, 0, &s->status_startup, &s->status_startup_token,
		&s->status_startup_watched, &s->status_startup_watch,
		&s->status_hold_released);
}

static void
host_cancel_menus(HS *s)
{
	unsigned long i, n = mkd_count(s->windows);
	id fb;
	for (i = 0; i < n; i++)
		if ((fb = host_global_menu_in(mkd_at(s->windows, i))))
			MV(fb, "cancelMenu");
}
static void
host_handle_active_space_changed(id self)
{
	HS *s = host_state(self);
	int bot = s->config.bottom;
	SPT *wanted;
	size_t nwanted = 0;
	if (!s->running)
		return;
	mkd_panel_popup_dismiss(&s->popup);
	s->move_measure = s->last_layouts_valid = NO;
	mkd_cancel_source(&s->reveal_settle_source);
	mkd_assign(&s->space_topology, mkd_native_managed_displays());
	mkd_space_reveals_reset(&s->space_state);
	if (host_targets_changed(s, &wanted, &nwanted)) {
		host_adopt_desktop(
			self, NULL,
			desktop_key_in(wanted, nwanted, s->space_topology));
		free(wanted);
		host_build_windows_impl(self, s->lazy_desktop_pending, NO);
	} else {
		if (bot) {
			pause_link(s->bottom_reveal_link);
			s->bottom_reveal_motion = (PM){ 0, 0, 0 };
		}
		free(wanted);
		host_adopt_desktop(self, NULL, host_current_desktop(self));
		host_publish_fade_windows(self, NULL);
		host_sync_panel_visibility(self, YES, YES, bot != 0);
		host_sync_reveal_settle(self);
	}
	host_cancel_menus(s);
	s->front_dirty = YES;
	host_schedule_frame_refresh_cov(self, NO);
}
static void
host_handle_app_launched(id self, id app)
{
	HS *s = host_state(self);
	s->finder_pid_valid = NO;
	mkd_overview_refresh(&s->overview, 0);
	host_repair_dock(self, NULL, app);
	if (ML(app, "activationPolicy") != POLICY_ACCESSORY)
		host_probe_status(self, app, NO);
	host_schedule_frame_refresh(self);
}
static void host_on_note(id, int, id);
static void
host_observe(id self, id center, id name, int kind)
{
	HS *s = host_state(self);
	MW *w = s->weak_self;
	struct {
		char s[128];
	} label;
	const char *nm = mkd_cstr(name);
	id tok;

	snprintf(label.s, sizeof(label.s), "observer %s", nm ? nm : "unknown");
	tok = mkd_addobs(center, name, nil,
	                 MC("NSOperationQueue", "mainQueue"), ^(id n) {
			   host_weak_try(w, label.s, ^(id owner) {
			     host_on_note(owner, kind, n);
			   });
			 });
	if (tok) {
		id pair[2] = { center, tok };
		if (!s->observers)
			assign_owned(&s->observers,
			             MC("NSMutableArray", "new"));
		mkd_add(s->observers, MSG2(id, CLS("NSArray"),
		                           "arrayWithObjects:count:", id *,
		                           pair, unsigned long, 2));
	}
}
static void
host_watch_running_apps(HS *s)
{
	id apps = s->moves ? MID(mkd_ws(), "runningApplications") : nil;
	unsigned long i, n = mkd_count(apps);
	for (i = 0; i < n; i++) {
		pid_t pid = apppid(mkd_at(apps, i));
		if (mkd_coverage_owner_eligible(pid))
			mkd_window_moves_watch(s->moves, pid);
	}
}
static void host_clear_elig(HS *);
static void host_restart_window_events(id);
static void
host_handle_sleep(id self)
{
	HS *s = host_state(self);
	if (!s->running)
		return;
	mkd_panel_popup_dismiss(&s->popup);
	host_clear_links(s);
	disarm_measure_throttle(s);
	mkd_cancel_source(&s->wake_resync_source);
	s->measure_last_time = 0.0;
	if (mkd_panel_motion_active(s->floating_animation, host_now())) {
		mkd_panel_motion_settle(&s->floating_animation, s->docked);
		mkd_panel_bg_set_floatingness(s->floating_animation.target);
		s->poses_presented = NO;
	}
}
static void
host_handle_wake(id self)
{
	HS *s = host_state(self);
	if (!s->running)
		return;
	mkd_panel_popup_dismiss(&s->popup);
	host_clear_links(s);
	disarm_measure_throttle(s);
	s->measure_last_time = 0.0;
	s->poses_presented = NO;
	s->bg_ready = NO;
	s->cov_mask_valid = NO;
	s->last_layouts_valid = NO;
	s->appearance_switch = YES;
	if (mkd_panel_motion_active(s->floating_animation, host_now())) {
		mkd_panel_motion_settle(&s->floating_animation, s->docked);
		mkd_panel_bg_set_floatingness(s->floating_animation.target);
	}
	mkd_space_clear_display_cache();
	mkd_overview_reattach(&s->overview, 0);
	host_restart_window_events(self);
	STOP_PTR(mkd_window_moves_destroy, s->moves);
	host_sync_moves(s, YES);
	s->front_dirty = YES;
	host_schedule_build_windows(self);
	arm_timer(&s->wake_resync_source, s->weak_self, "wakeResync",
	          (int64_t)(1500 * NSEC_PER_MSEC), 100 * NSEC_PER_MSEC,
	          ^(id o) {
		    HS *hs = host_state(o);
		    mkd_cancel_source(&hs->wake_resync_source);
		    if (!hs->running)
			    return;
		    host_clear_elig(hs);
		    host_sync_moves(hs, YES);
		    host_schedule_measure(o);
		  });
}

static void
host_clear_elig(HS *s)
{
	if (s->elig_cache)
		MV(s->elig_cache, "removeAllObjects");
}
enum host_note_kind {
	HOST_NOTE_OCCLUSION = 0,
	HOST_NOTE_STATUS = 1,
	HOST_NOTE_TRAY_SURFACES = 2,
	HOST_NOTE_MENU_SURFACES = 3,
	HOST_NOTE_APP_ACTIVATE = 5,
	HOST_NOTE_APP_VISIBILITY = 6,
	HOST_NOTE_ACTIVE_SPACE = 7,
	HOST_NOTE_APP_LAUNCH = 8,
	HOST_NOTE_APP_TERMINATE = 9,
	HOST_NOTE_WAKE = 10,
	HOST_NOTE_SCREENS = 11,
	HOST_NOTE_POPUP_STATE = 12,
	HOST_NOTE_SLEEP = 13
};

enum host_port_msg {
	HOST_MSG_STATUS = 1,
	HOST_MSG_SNAPSHOT = 2,
	HOST_MSG_REMOTE_CHANGED = 4,
	HOST_MSG_MINIMIZE_TARGETS = 8,
	HOST_MSG_POPUP_STATE = 9
};

static void
host_handle_window_event(MW *w, uint32_t type)
{
	if (!w)
		return;
	host_weak_try(w, "windowEvents", ^(id owner) {
	  HS *os = host_state(owner);
	  if (!os->running)
		  return;
	  if (type == MKD_WIN_EVENT_REFRESH) {
		  os->front_dirty = YES;
		  host_schedule_frame_refresh_cov(owner, NO);
	  } else if (type == MKD_WIN_EVENT_DESTROYED ||
		     type == MKD_WIN_EVENT_MOVED ||
		     type == MKD_WIN_EVENT_OFFSCREEN) {
		  os->coverage_notices++;
		  host_window_moves(owner);
	  }
	});
}
static void
host_restart_window_events(id self)
{
	HS *s = host_state(self);
	MW *w = s->weak_self;
	STOP_PTR(mkd_window_events_stop, s->window_events);
	s->window_events =
		mkd_window_events_start(^(uint32_t type, uint32_t win) {
		  (void)win;
		  host_handle_window_event(w, type);
		});
}

static void
host_on_note(id o, int kind, id n)
{
	HS *os = host_state(o);
	id obj = MID(n, "object"),
	   app = dget(MID(n, "userInfo"), NSWorkspaceApplicationKey);
	if (kind == HOST_NOTE_WAKE) {
		host_clear_elig(os);
	} else if (kind == HOST_NOTE_APP_ACTIVATE) {
		pid_t pid = apppid(app);
		if (pid > 0 && os->elig_cache)
			ddel(os->elig_cache, mkd_integer(pid));
	} else if (kind == HOST_NOTE_APP_VISIBILITY ||
	           kind == HOST_NOTE_APP_LAUNCH ||
	           kind == HOST_NOTE_APP_TERMINATE) {
		pid_t pid = apppid(app);
		if (pid > 0 && os->elig_cache)
			ddel(os->elig_cache, mkd_integer(pid));
		else
			host_clear_elig(os);
	}
	switch (kind) {
	case HOST_NOTE_OCCLUSION:
		if (os->running && mkd_kind(obj, "NSPanel") &&
		    IDX_OF(os->windows, obj) != (unsigned long)LONG_MAX)
			host_update_occlusion(o, obj);
		break;
	case HOST_NOTE_STATUS:
		if (mkd_kind(obj, "NSString"))
			host_status_changed(o, obj);
		break;
	case HOST_NOTE_TRAY_SURFACES:
	case HOST_NOTE_MENU_SURFACES:
		host_remote_changed(o, NULL, obj,
		                    STR(kind == HOST_NOTE_TRAY_SURFACES ?
		                                "tray" :
		                                "menu"));
		break;
	case HOST_NOTE_APP_ACTIVATE:
	case HOST_NOTE_APP_VISIBILITY:
		os->front_dirty = YES;
		host_schedule_frame_refresh_cov(
			o, kind == HOST_NOTE_APP_VISIBILITY);
		break;
	case HOST_NOTE_ACTIVE_SPACE:
		host_handle_active_space_changed(o);
		if (os->post_ready_done)
			host_compact_memory(o, 5000);
		break;
	case HOST_NOTE_APP_LAUNCH:
		host_handle_app_launched(o, app);
		break;
	case HOST_NOTE_APP_TERMINATE:
		os->finder_pid_valid = NO;
		host_owner_exited(o, apppid(app));
		if (os->post_ready_done)
			host_compact_memory(o, 5000);
		break;
	case HOST_NOTE_SLEEP:
		host_handle_sleep(o);
		break;
	case HOST_NOTE_WAKE:
		host_handle_wake(o);
		if (os->post_ready_done)
			host_compact_memory(o, 5000);
		break;
	case HOST_NOTE_POPUP_STATE:
		mkd_panel_popup_handle_state(&os->popup, obj, 0);
		if (os->post_ready_done)
			host_compact_memory(o, 5000);
		break;
	default:
		mkd_panel_popup_dismiss(&os->popup);
		host_schedule_build_windows(o);
		if (os->post_ready_done)
			host_compact_memory(o, 5000);
		break;
	}
}
static void
host_start(id self, SEL cmd)
{
	HS *s = host_state(self);
	MW *w = s->weak_self;
	id centers[3] = { mkd_nc(), mkd_dnc(), mkd_ws_nc() };
	struct {
		int ctr;
		id name;
		int kind;
		BOOL status_only;
	} obs[] = {
		{ 0, NSWindowDidChangeOcclusionStateNotification,
		  HOST_NOTE_OCCLUSION, NO },
		{ 1, STR("org.makde.panel.status"), HOST_NOTE_STATUS, YES },
		{ 1, STR("org.makde.panel.tray-surfaces"),
		  HOST_NOTE_TRAY_SURFACES, YES },
		{ 1, STR("org.makde.panel.menu-surfaces"),
		  HOST_NOTE_MENU_SURFACES, NO },
		{ 1, mkd_remote_channel("org.makde.panel.popup-state"),
		  HOST_NOTE_POPUP_STATE, NO },
		{ 2, NSWorkspaceDidActivateApplicationNotification,
		  HOST_NOTE_APP_ACTIVATE, NO },
		{ 2, NSWorkspaceDidHideApplicationNotification,
		  HOST_NOTE_APP_VISIBILITY, NO },
		{ 2, NSWorkspaceDidUnhideApplicationNotification,
		  HOST_NOTE_APP_VISIBILITY, NO },
		{ 2, NSWorkspaceActiveSpaceDidChangeNotification,
		  HOST_NOTE_ACTIVE_SPACE, NO },
		{ 2, NSWorkspaceDidLaunchApplicationNotification,
		  HOST_NOTE_APP_LAUNCH, NO },
		{ 2, NSWorkspaceDidTerminateApplicationNotification,
		  HOST_NOTE_APP_TERMINATE, NO },
		{ 2, NSWorkspaceWillSleepNotification, HOST_NOTE_SLEEP, NO },
		{ 2, NSWorkspaceScreensDidSleepNotification, HOST_NOTE_SLEEP,
		  NO },
		{ 2, NSWorkspaceSessionDidResignActiveNotification,
		  HOST_NOTE_SLEEP, NO },
		{ 1, STR("com.apple.screenIsLocked"), HOST_NOTE_SLEEP, NO },
		{ 2, NSWorkspaceDidWakeNotification, HOST_NOTE_WAKE, NO },
		{ 2, NSWorkspaceScreensDidWakeNotification, HOST_NOTE_WAKE,
		  NO },
		{ 2, NSWorkspaceSessionDidBecomeActiveNotification,
		  HOST_NOTE_WAKE, NO },
		{ 1, STR("com.apple.screenIsUnlocked"), HOST_NOTE_WAKE, NO },
		{ 0, NSApplicationDidChangeScreenParametersNotification,
		  HOST_NOTE_SCREENS, NO },
	};
	size_t oi;
	(void)cmd;
	if (s->owns_session_endpoint) {
		if (early_tx.active && !early_tx.adopted) {
			s->status_launches = early_tx.status_launches;
			s->status_startup = early_tx.status_startup;
			s->status_startup_watch =
				early_tx.status_startup_watch;
			s->status_startup_token =
				early_tx.status_startup_token;
			s->status_startup_watched =
				early_tx.status_startup_watched;
			s->tray_pixel_port = early_tx.tray_pixel_port;
			s->tray_pixel_source = early_tx.tray_pixel_source;
			s->tray_transport = early_tx.tray_transport;
			early_tx.adopted = 1;
			milestone("start");
		} else {
			s->status_launches = mkd_status_launches_create();
			host_need(s->status_launches != NULL,
			          "Cannot create status-launch session");
			host_begin_status_startup(self);
			milestone("start");
			host_start_tray_pixels(self);
			mkd_panel_transport();
		}
	} else {
		milestone("start");
	}
	milestone("tray pixels");
	s->running = YES;
	milestone("applets");
	if (s->owns_session_endpoint) {
		MSG4(void, mkd_ws(),
		     "addObserver:forKeyPath:options:context:", id, self, id,
		     STR("runningApplications"), unsigned long, KVO_NEW,
		     void *, NULL);
		s->watching_apps = YES;
	}
	host_repair_dock(self, NULL, nil);
	milestone("Dock session");
	if (early_status_notice) {
		s->status_registrations = early_status_notice;
		early_status_notice = NULL;
	} else {
		s->status_registrations = mkd_status_notice_start(^{
		  host_weak_try(w, "statusNotice", ^(id owner) {
		    host_status_items_changed(owner);
		  });
		});
	}
	if (host_can_attach_status(s))
		host_main_async(w, "statusStartup", ^(id owner) {
		  host_status_items_changed(owner);
		});
	milestone("visibility");
	milestone("before windows");
	host_build_windows_impl(self, YES, s->space_topology == nil);
	milestone("windows built");
	{
		const char *gate = getenv("MKD_PANEL_APP_READY");
		if (gate && *gate)
			(void)mkd_write_text(gate, "1\n");
	}
	mkd_overview_start(&s->overview, 0, ^(int active) {
	  host_weak_try(w, "overview", ^(id owner) {
	    HS *os = host_state(owner);
	    if (active) {
		    mkd_cancel_source(&os->reveal_settle_source);
		    mkd_panel_popup_dismiss(&os->popup);
		    host_cancel_menus(os);
	    } else {
		    unsigned long i, n = mkd_count(os->windows);
		    for (i = 0; i < n; i++)
			    host_refresh_mat(mkd_at(os->windows, i));
	    }
	    mkd_dnc_post(STR("org.makde.panel.overview"),
			 STR(active ? "1" : "0"), nil);
	    if (!active) {
		    mkd_assign(&os->space_topology,
			       mkd_native_managed_displays());
		    os->appearance_switch = YES;
	    }
	    os->last_layouts_valid = NO;
	    mkd_space_reveals_invalidate(&os->space_state);
	    mkd_update_invalidate(&os->updates);
	    host_measure(owner, NULL);
	    host_post_source_layouts(owner);
	  });
	});
	assign_owned(&s->observers, MC("NSMutableArray", "new"));
	for (oi = 0; oi < LEN(obs); oi++)
		if (!obs[oi].status_only || s->coordinates_status)
			host_observe(self, centers[obs[oi].ctr], obs[oi].name,
			             obs[oi].kind);
	s->reveal_events = mkd_reveal_events_start("org.makde.panel.reveal", ^{
	  host_weak_try(w, "revealEvents", ^(id o) {
	    if (host_state(o)->running)
		    host_reveal_space(o, NULL, 0);
	  });
	});
	sync_bottom_reveal_timer(self);
	milestone("observers");
	STOP_PTR(mkd_window_moves_destroy, s->moves);
	clear_display_reconfig(s);
	s->display_reconfig_ctx = mkd_weak_retain(w);
	if (s->display_reconfig_ctx &&
	    CGDisplayRegisterReconfigurationCallback(
		    host_display_reconfig_cb, s->display_reconfig_ctx) ==
	            kCGErrorSuccess)
		s->display_reconfig_registered = YES;
	else
		STOP_PTR(mkd_weak_release, s->display_reconfig_ctx);
	if (early_ev_done) {
		dispatch_group_wait(early_ev_done, DISPATCH_TIME_FOREVER);
		dispatch_release(early_ev_done);
		early_ev_done = NULL;
	}
	if (early_window_events) {
		STOP_PTR(mkd_window_events_stop, s->window_events);
		s->window_events = early_window_events;
		early_window_events = NULL;
	} else {
		host_restart_window_events(self);
	}
	if (s->owns_session_endpoint) {
		early_send_transport();
		mkd_panel_serving();
	}
	mkd_panel_ready();
	host_schedule_post_ready(self);
	if (s->coordinates_status)
		mkd_dnc_post(STR("org.makde.panel.status-request"), nil, nil);
}
static void
host_stop(id self, SEL cmd)
{
	HS *s = host_state(self);
	id colls[] = { s->status_pending,     s->status_rebinds,
	               s->tray_pixels,        s->tray_surfaces,
	               s->menu_surfaces,      s->windows,
	               s->unoccluded_windows, s->elig_cache };
	size_t i;
	(void)cmd, host_clear_links(s);
	mkd_panel_popup_teardown(&host_state(self)->popup);
	if (s->owns_session_endpoint && !s->watching_applets)
		fprintf(stderr, "Panel: stopped before Dock readiness; "
		                "applets were not started\n");
	s->running = s->windows_dirty = s->front_dirty = NO;
	s->status_scan_pending = s->status_scan_queued = NO;
	s->source_layouts_deferred = s->input_regions_deferred = NO;
	s->move_measure = s->finder_pid_valid = s->last_layouts_valid = NO;
	s->lazy_desktop_pending = s->fronts_seeded = s->cov_mask_valid =
		s->post_ready_scheduled = s->post_ready_done = s->bg_ready =
			NO;
	mkd_status_startup_finish(&s->status_startup);
	host_cancel_status_startup_watch(self);
	host_stop_badges(s);
	s->keyboard_active = NO;
	s->tray_pixel_port = MACH_PORT_NULL;
	host_stop_handles(self, YES);
	if (s->owns_session_endpoint)
		early_host_set(NULL);
	s->docked = NO;
	reset_floating_motion(s);
	mkd_update_cancel(&s->updates);
	s->generation++;
	mkd_dnc_post(STR("org.makde.panel.overview"), STR("0"), nil);
	clear_observers(s);
	mkd_assign(&s->tray_layout, nil);
	if (s->source_layouts)
		MV(s->source_layouts, "clear");
	host_close_windows(self, s->windows, YES);
	for (i = 0; i < LEN(colls); i++)
		if (colls[i])
			MV(colls[i], "removeAllObjects");
	if (s->fade_sources)
		mkd_fade_sources_update(s->fade_sources, s->tray_surfaces);
	mkd_assign(&s->space_coverage, nil);
	host_publish_fade_windows(self, NULL);
	if (s->background)
		mkd_panel_bg_clear(s->background);
}
Class
mkd_panel_host_class(void)
{
	static const struct mkd_method_desc methods[] = {
		{ "dealloc", (IMP)host_dealloc, "v@:" },
		{ "initWithRoot:configuration:", (IMP)host_init_root_cfg,
		  "@@:@@" },
		{ "adoptDesktop:", (IMP)host_adopt_desktop, "v@:@" },
		{ "layoutPanels", (IMP)host_layout_panels, "v@:" },
		{ "measure", (IMP)host_measure, "v@:" },
		{ "floatingFrame:", (IMP)host_link_cb, "v@:@" },
		{ "bottomRevealFrame:", (IMP)host_link_cb, "v@:@" },
		{ "revealSpace:", (IMP)host_reveal_space, "v@:Q" },
		{ "viewIn:", (IMP)host_view_in, "@@:@" },
		{ "observeValueForKeyPath:ofObject:change:context:",
		  (IMP)host_observe_kvo, "v@:@@@^v" },
	};
	static dispatch_once_t once;
	static Class cls;

	dispatch_once(&once, ^{
	  cls = mkd_define_class("NSObject", "MKDPanelHost",
		                  sizeof(struct host_state), methods,
		                  LEN(methods), &host_offset);
	});
	return cls;
}

/* State fields by name, for tests that set up or inspect a host. */
void *
mkd_panel_host_field(id host, const char *name)
{
	static const struct {
		const char *name;
		size_t offset;
	} fields[] = {
		{ "docked", offsetof(struct host_state, docked) },
		{ "running", offsetof(struct host_state, running) },
		{ "floating_animation",
		  offsetof(struct host_state, floating_animation) },
		{ "floating_display_link",
		  offsetof(struct host_state, floating_display_link) },
		{ "space_topology",
		  offsetof(struct host_state, space_topology) },
		{ "windows", offsetof(struct host_state, windows) },
		{ "screens", offsetof(struct host_state, screens) },
		{ "current_panels",
		  offsetof(struct host_state, current_panels) },
		{ "space_targets",
		  offsetof(struct host_state, space_targets) },
		{ "space_target_count",
		  offsetof(struct host_state, space_target_count) },
		{ "panel_reveals",
		  offsetof(struct host_state, panel_reveals) },
		{ "panel_reveal_count",
		  offsetof(struct host_state, panel_reveal_count) },
		{ "background", offsetof(struct host_state, background) },
		{ "bottom_reveal_motion",
		  offsetof(struct host_state, bottom_reveal_motion) },
		{ "move_measure", offsetof(struct host_state, move_measure) },
		{ "poses_presented",
		  offsetof(struct host_state, poses_presented) },
		{ "floating_link_ticked",
		  offsetof(struct host_state, floating_link_ticked) },
		{ "source_layouts_deferred",
		  offsetof(struct host_state, source_layouts_deferred) },
		{ "reveal_settle_source",
		  offsetof(struct host_state, reveal_settle_source) },
		{ "bottom_reveal_link",
		  offsetof(struct host_state, bottom_reveal_link) },
		{ "model", offsetof(struct host_state, model) },
		{ "host_state", offsetof(struct host_state, host_state) },
		{ "tray_surfaces",
		  offsetof(struct host_state, tray_surfaces) },
		{ "source_layouts",
		  offsetof(struct host_state, source_layouts) },
		{ "input_regions_deferred",
		  offsetof(struct host_state, input_regions_deferred) },
	};
	size_t i;

	for (i = 0; host && i < LEN(fields); i++)
		if (!strcmp(fields[i].name, name))
			return (char *)host_state(host) + fields[i].offset;
	return NULL;
}
static id
panel_configuration(id root)
{
	const char *env = getenv("MKD_MENU_CONFIG"), *err;
	char msg[PATH_MAX + 64];
	id parsed = mkd_surface_configuration(root, 0);
	if (!mkd_kind(parsed, "NSDictionary")) {
		snprintf(msg, sizeof(msg), "%s is missing or invalid",
		         env && *env ? env : "config/panel.json");
		host_need(0, msg);
	}
	err = mkd_surface_validate(parsed);
	host_need(!err, err);
	return parsed;
}
static pid_t check_ws_pid, check_ag_pid;
static void
host_prewarm_check_pids(void)
{
	size_t pn = 0;
	struct kinfo_proc *ps = mkd_processes(&pn);
	pid_t wp = mkd_find_proc_in(ps, pn, "WindowServer", 0, 0);
	pid_t ap = mkd_find_proc_in(ps, pn, "MenuBarAgent", 3, 0);
	free(ps);
	if (wp > 1)
		__atomic_store_n(&check_ws_pid, wp, __ATOMIC_RELEASE);
	if (ap > 1)
		__atomic_store_n(&check_ag_pid, ap, __ATOMIC_RELEASE);
}
static CFDataRef
host_menubar_check(int do_notify)
{
	static const unsigned backoff_ms[] = { 10, 25, 50, 100 };
	char nm[64], buf[64];
	pid_t wp = __atomic_load_n(&check_ws_pid, __ATOMIC_ACQUIRE);
	pid_t ap = __atomic_load_n(&check_ag_pid, __ATOMIC_ACQUIRE);
	int need = 0, ws_c = 0, ub_c = 0, ag_c = 0, len;
	size_t step_idx = 0;
	uint64_t end = mkd_now_ms() + 1000;
	if (!(wp > 1 && proc_name((int)wp, nm, sizeof(nm)) > 0 &&
	      !strcmp(nm, "WindowServer"))) {
		wp = 0;
		need = 1;
	}
	if (!(ap > 1 && proc_name((int)ap, nm, sizeof(nm)) > 0 &&
	      !strcmp(nm, "MenuBarAgent"))) {
		ap = 0;
		need = 1;
	}
	if (need) {
		size_t pn = 0;
		struct kinfo_proc *ps = mkd_processes(&pn);
		if (!wp) {
			wp = mkd_find_proc_in(ps, pn, "WindowServer", 0, 0);
			__atomic_store_n(&check_ws_pid, wp, __ATOMIC_RELEASE);
		}
		if (!ap) {
			ap = mkd_find_proc_in(ps, pn, "MenuBarAgent", 3, 0);
			__atomic_store_n(&check_ag_pid, ap, __ATOMIC_RELEASE);
		}
		free(ps);
	}
	for (;;) {
		CFArrayRef wins =
			CGWindowListCopyWindowInfo(kCGWindowListOptionAll, 0);
		CFIndex i, n;
		uint64_t now;
		unsigned delay_ms;
		struct timespec ts;
		if (!wins)
			break;
		ws_c = ub_c = ag_c = 0;
		for (i = 0, n = CFArrayGetCount(wins); i < n; i++) {
			CFDictionaryRef w = CFArrayGetValueAtIndex(wins, i);
			CFNumberRef ly =
				CFDictionaryGetValue(w, kCGWindowLayer);
			CFNumberRef ow =
				CFDictionaryGetValue(w, kCGWindowOwnerPID);
			CFStringRef wn =
				CFDictionaryGetValue(w, kCGWindowName);
			int layer = 0, owner = 0, fw;
			if (ly)
				CFNumberGetValue(ly, kCFNumberIntType, &layer);
			if (ow)
				CFNumberGetValue(ow, kCFNumberIntType, &owner);
			fw = wp > 0 ? owner == (int)wp : 0;
			if (fw && wn && CFEqual(wn, CFSTR("underbelly")))
				ub_c++;
			if (layer == 24) {
				if (ap > 0 && owner == (int)ap)
					ag_c++;
				if (fw && wn && CFEqual(wn, CFSTR("Menubar")))
					ws_c++;
			}
		}
		CFRelease(wins);
		now = mkd_now_ms();
		if ((!ws_c && !ub_c && !ag_c) || now >= end)
			break;
		delay_ms = backoff_ms[step_idx];
		if (step_idx + 1 < LEN(backoff_ms))
			step_idx++;
		if (end - now < delay_ms)
			delay_ms = (unsigned)(end - now);
		ts.tv_sec = delay_ms / 1000;
		ts.tv_nsec = (long)(delay_ms % 1000) * 1000000L;
		nanosleep(&ts, NULL);
	}
	if (!ws_c && !ub_c && !ag_c && do_notify)
		CFNotificationCenterPostNotification(
			CFNotificationCenterGetDistributedCenter(),
			CFSTR("AppleInterfaceMenuBarHidingChanged"
			      "Notification"),
			0, 0, 1);
	len = snprintf(buf, sizeof(buf), "%d %d %d\n", ws_c, ub_c, ag_c);
	return len > 0 ? CFDataCreate(NULL, (const UInt8 *)buf, len) : NULL;
}
static CFDataRef
host_check_reply(CFMessagePortRef local, SInt32 message, CFDataRef request,
                 void *context)
{
	UInt8 flag = request && CFDataGetLength(request) > 0 ?
	                     CFDataGetBytePtr(request)[0] :
	                     '0';
	(void)local;
	(void)message;
	(void)context;
	if (flag == '2') {
		dispatch_async(
			dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE,
			                          0),
			^{
			  CFNotificationCenterPostNotification(
				  CFNotificationCenterGetDistributedCenter(),
				  CFSTR("AppleInterfaceMenuBarHidingChanged"
				        "Notification"),
				  0, 0, 1);
			});
		return CFDataCreate(NULL, (const UInt8 *)"ok\n", 3);
	}
	return host_menubar_check(flag == '1');
}
static CFDataRef
host_status_reply(CFMessagePortRef local, SInt32 message, CFDataRef request,
                  void *context)
{
	id host = *(id *)context, data;
	id arg = request && message != HOST_MSG_MINIMIZE_TARGETS ?
	                 MSG2(id, MID(CLS("NSString"), "alloc"),
	                      "initWithData:encoding:", id, (id)request,
	                      unsigned long, UTF8_ENCODING) :
	                 nil;
	__block id text = nil;
	__block CFDataRef raw = NULL;
	char label[48];
	CFDataRef out = NULL;
	(void)local;
	snprintf(label, sizeof(label), "hostStatusReply %d", (int)message);
	if (!mkd_try_log(label, ^{
	      if (message == HOST_MSG_STATUS) {
		      HS *hs = host_state(host);
		      text = host_status(host, NULL);
		      if (hs->post_ready_scheduled && !hs->post_ready_done) {
			      mkd_cancel_source(&hs->post_ready_source);
			      host_main_async(hs->weak_self, "postReadySetup",
				              ^(id o) {
						host_run_post_ready(o);
					      });
		      }
	      } else if (message == HOST_MSG_MINIMIZE_TARGETS) {
		      size_t nbf = 0;
		      const CGRect *bf = mkd_panel_bg_base_frames(
			      host_state(host)->background, &nbf);
		      raw = mkd_minimize_targets_query(
			      host, host_state(host)->windows, bf, nbf,
			      host_state(host)->current_panels, request);
	      } else if (message == HOST_MSG_POPUP_STATE && arg)
		      mkd_panel_popup_handle_state(&host_state(host)->popup,
			                           arg, 0);
	      else if (message == HOST_MSG_REMOTE_CHANGED && arg) {
		      id d = mkd_remote_decode(arg);
		      if (mkd_kind(d, "NSDictionary"))
			      host_remote_changed(host, NULL,
				                  mkd_get(d, "message"),
				                  mkd_get(d, "kind"));
	      } else if (message == HOST_MSG_SNAPSHOT && arg)
		      text = host_snapshot(host, NULL, arg);
	    })) {
		if (raw) {
			mkd_rel(arg);
			return raw;
		}
		if (text && (data = mkd_ns_utf8(text)))
			out = CFDataCreate(
				NULL, MSG(const UInt8 *, data, "bytes"),
				(CFIndex)MSG(unsigned long, data, "length"));
	}
	mkd_rel(arg);
	return out;
}
int
panelHostStatus(int message, id argument)
{
	CFMessagePortRef remote =
		CFMessagePortCreateRemote(NULL, host_port_name);
	CFDataRef reply = NULL;
	SInt32 result;
	if (!remote) {
		fputs("ERROR: panel host endpoint unavailable; restart "
		      "with mkd -p 1.\n",
		      stderr);
		return 1;
	}
	result = CFMessagePortSendRequest(remote, message,
	                                  (CFDataRef)mkd_ns_utf8(argument), 1,
	                                  5, kCFRunLoopDefaultMode, &reply);
	CFRelease(remote);
	if (result != kCFMessagePortSuccess || !reply) {
		mkd_rel((id)reply);
		fputs("ERROR: panel host is not responding.\n", stderr);
		return 1;
	}
	fwrite(CFDataGetBytePtr(reply), 1, (size_t)CFDataGetLength(reply),
	       stdout);
	CFRelease(reply);
	return 0;
}
static void
write_pid_cb(const void *val, void *ctx)
{
	int pid = 0;
	if (val &&
	    CFNumberGetValue((CFNumberRef)val, kCFNumberIntType, &pid) &&
	    pid > 0)
		fprintf((FILE *)ctx, "%d\n", pid);
}
static void
collect_layer25_owners(CFMutableSetRef ow)
{
	CFArrayRef ws;
	CFIndex i, n;
	if (!ow)
		return;
	if ((ws = CGWindowListCopyWindowInfo(kCGWindowListOptionAll, 0))) {
		for (i = 0, n = CFArrayGetCount(ws); i < n; i++) {
			CFDictionaryRef w = CFArrayGetValueAtIndex(ws, i);
			CFNumberRef ly =
				CFDictionaryGetValue(w, kCGWindowLayer);
			CFNumberRef pn =
				CFDictionaryGetValue(w, kCGWindowOwnerPID);
			int layer = 0;
			if (ly &&
			    CFNumberGetValue(ly, kCFNumberIntType, &layer) &&
			    layer == 25 && pn)
				CFSetAddValue(ow, pn);
		}
		CFRelease(ws);
	}
}
static void
merge_pid_cb(const void *val, void *ctx)
{
	if (val)
		CFSetAddValue((CFMutableSetRef)ctx, val);
}
static void
write_fast_status_owners(const char *path, CFMutableSetRef pre,
                         CFMutableSetRef win_ow, int skip_l25)
{
	CFMutableSetRef ow =
		pre ? pre : CFSetCreateMutable(0, 0, &kCFTypeSetCallBacks);
	FILE *f;
	int ok = 0;

	if (!ow) {
		if (win_ow)
			CFRelease(win_ow);
		return;
	}
	if (!pre)
		mkd_status_image_owners(ow);
	if (win_ow) {
		CFSetApplyFunction(win_ow, merge_pid_cb, ow);
		CFRelease(win_ow);
	} else if (!skip_l25) {
		collect_layer25_owners(ow);
	}
	if ((f = fopen(path, "w"))) {
		CFSetApplyFunction(ow, write_pid_cb, f);
		ok = !ferror(f) && !fclose(f);
	}
	CFRelease(ow);
	if (!ok)
		unlink(path);
}
static void
prewarm_panel_masks(const char *dir, const char *loc,
                    struct mkd_panel_config config)
{
	double fm[4], sc = 2.0;
	CGDirectDisplayID did = CGMainDisplayID();
	CGRect sfr = did ? CGDisplayBounds(did) : CGRectZero;
	CGDisplayModeRef dm;
	struct mkd_panel_insets fxm;
	struct mkd_panel_config pc;
	struct mkd_surface sf;
	CGImageRef img;

	if (!did || CGRectIsEmpty(sfr) ||
	    !mkd_panel_margins_err(dir, loc, fm, NULL, 0))
		return;
	dm = CGDisplayCopyDisplayMode(did);
	if (dm && sfr.size.width > 0) {
		double r = round((double)CGDisplayModeGetPixelWidth(dm) /
		                 sfr.size.width);
		if (r >= 1.0 && r <= 3.0)
			sc = r;
	}
	if (dm)
		CGDisplayModeRelease(dm);
	fxm = (struct mkd_panel_insets){ (int)lround(fm[0]),
	                                 (int)lround(fm[1]),
	                                 (int)lround(fm[2]),
	                                 (int)lround(fm[3]) };
	sfr.origin = CGPointZero;
	pc = config;
	pc.floating = 0;
	pc.floatingness = 0.0;
	sf = mkd_surface_lcfg(pc, sfr, fxm);
	img = mkd_panel_stretch_mask(dir, loc, sf.borders, sf.frame.size.width,
	                             sf.frame.size.height, sc, NULL, 0);
	if (img)
		CGImageRelease(img);
	if (!config.floating)
		return;
	pc = config;
	pc.floatingness = 1.0;
	sf = mkd_surface_lcfg(pc, sfr, fxm);
	img = mkd_panel_stretch_mask(dir, loc, sf.borders, sf.frame.size.width,
	                             sf.frame.size.height, sc, NULL, 0);
	if (img)
		CGImageRelease(img);
}
static void
early_start_ev(void)
{
	dispatch_queue_t q;

	if (!__atomic_exchange_n(&early_ev_armed, 0, __ATOMIC_ACQ_REL))
		return;
	q = dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0);
	early_ev_done = dispatch_group_create();
	if (!early_ev_done)
		return;
	dispatch_group_async(early_ev_done, q, ^{
	  early_window_events =
		  mkd_window_events_start(^(uint32_t type, uint32_t win) {
		    (void)win;
		    host_handle_window_event(early_host_get(), type);
		  });
	});
	if (early_mask_dir[0]) {
		char *dup = strdup(early_mask_dir);
		const char *loc = early_mask_loc;
		struct mkd_panel_config cfg = early_mask_cfg;
		if (dup)
			dispatch_group_async(early_ev_done, q, ^{
			  prewarm_panel_masks(dup, loc, cfg);
			  free(dup);
			});
	}
}
int
runIntegratedPanel(id root, double duration, int thickness)
{
	id app, configuration, host;
	struct mkd_panel_config config;
	CFMessagePortContext context;
	CFMessagePortRef port, check_port = NULL;
	CFRunLoopSourceRef source;
	const char *so_out = getenv("MKD_STATUS_OWNERS_OUT");
	const char *ss_out = getenv("MKD_SERVER_SETTINGS_OUT");
	CFMutableSetRef pre_ow = NULL, win_ow = NULL;
	dispatch_group_t pre_grp = NULL, tx_grp = NULL, topo_grp = NULL;
	__block struct mkd_panel_assets *pre_pa = NULL, *pre_sh = NULL;
	__block id pre_topo = nil;
	char adir[PATH_MAX] = "";
	const char *aloc;
	int early_owners_sent = 0;
	dispatch_queue_t q =
		dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0);
	host_started = mkd_uptime();
	pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
	configuration = panel_configuration(root);
	if (thickness) {
		id ov = MID(configuration, "mutableCopy");
		mkd_put(ov, "thickness", mkd_integer(thickness));
		configuration = mkd_ar(ov);
	}
	config = mkd_surface_config(configuration);
	aloc = config.location == MKD_PANEL_LOCATION_BOTTOM ? "bottom" : "top";
	host_need((config.location == MKD_PANEL_LOCATION_TOP ||
	           config.location == MKD_PANEL_LOCATION_BOTTOM) &&
	                  config.length == MKD_PANEL_FILL,
	          "The replacement panel uses the full-width top or bottom "
	          "edge");
	early_host_ref = nil;
	early_host_set(NULL);
	context =
		(CFMessagePortContext){ 0, &early_host_ref, NULL, NULL, NULL };
	port = CFMessagePortCreateLocal(NULL, host_port_name,
	                                host_status_reply, &context, NULL);
	host_need(port != NULL,
	          "Another panel host already owns the session endpoint");
	if ((check_port = CFMessagePortCreateLocal(
		     NULL, CFSTR("org.makde.panel.check"), host_check_reply,
		     NULL, NULL)))
		CFMessagePortSetDispatchQueue(
			check_port, dispatch_get_global_queue(
					    QOS_CLASS_USER_INTERACTIVE, 0));
	early_tx_start();
	{
		pid_t dpid = mkd_user_process_named("Dock");
		char tb[PATH_MAX], sd[PATH_MAX];
		if (dpid > 0 &&
		    snprintf(sd, sizeof(sd), "%s/makde",
		             mkd_tmpdir(tb, sizeof(tb))) < (int)sizeof(sd)) {
			early_dock_pid = dpid;
			early_dock_done = 0;
			early_dock_ok = 0;
			early_dock_host = NULL;
			mkd_panel_ready_dock(1);
			early_dock_session = mkd_dock_session_start(
				mkd_fsrep(root), sd, dpid, dock_ready_signal,
				^(int success) {
				  early_dock_done = 1;
				  early_dock_ok = success != 0;
				  if (early_dock_host) {
					  MW *hw = early_dock_host;
					  early_dock_host = NULL;
					  host_weak_try_rel(
						  hw, "dock session",
						  ^(id owner) {
						    host_dock_session_done(
							    owner, dpid,
							    success);
						  });
				  }
				});
		}
	}
	pre_grp = dispatch_group_create();
	if (pre_grp) {
		if (so_out && *so_out && getenv("MKD_PANEL_SKIP_L25") &&
		    early_tx.active) {
			early_owners_sent = 1;
			dispatch_group_async(pre_grp, q, ^{
			  CFMutableSetRef ow = CFSetCreateMutable(
				  0, 0, &kCFTypeSetCallBacks);
			  if (ow) {
				  mkd_status_image_owners(ow);
				  write_fast_status_owners(so_out, ow, NULL,
					                   1);
			  }
			  mkd_panel_owners();
			  host_prewarm_check_pids();
			});
		} else if (so_out && *so_out) {
			pre_ow =
				CFSetCreateMutable(0, 0, &kCFTypeSetCallBacks);
			if (pre_ow)
				dispatch_group_async(pre_grp, q, ^{
				  mkd_status_image_owners(pre_ow);
				});
		}
		dispatch_group_async(pre_grp, q, ^{
		  CFLocaleRef loc = CFLocaleCopyCurrent();
		  CFTimeZoneRef tz = CFTimeZoneCopyDefault();
		  CFDateFormatterRef df =
			  loc ? CFDateFormatterCreate(NULL, loc, 0, 1) : NULL;
		  CTFontRef f = CTFontCreateUIFontForLanguage(
			  kCTFontUIFontMenuTitle, 14.0, NULL);
		  CFStringRef s = NULL;
		  if (df) {
			  if (tz)
				  CFDateFormatterSetProperty(
					  df, kCFDateFormatterTimeZone, tz);
			  s = CFDateFormatterCreateStringWithAbsoluteTime(
				  NULL, df, CFAbsoluteTimeGetCurrent());
		  }
		  if (f)
			  CFRelease(f);
		  if (s)
			  CFRelease(s);
		  if (df)
			  CFRelease(df);
		  if (tz)
			  CFRelease(tz);
		  if (loc)
			  CFRelease(loc);
		});
		dispatch_group_async(pre_grp, q, ^{
		  CFStringRef names[4] = { CFSTR("persistent-apps"),
			                   CFSTR("persistent-others"),
			                   CFSTR("recent-apps"),
			                   CFSTR("show-recents") };
		  CFArrayRef keys = CFArrayCreate(0, (const void **)names, 4,
			                          &kCFTypeArrayCallBacks);
		  CFDictionaryRef prefs;
		  if (keys) {
			  CFPreferencesSynchronize(CFSTR("com.apple.dock"),
				                   kCFPreferencesCurrentUser,
				                   kCFPreferencesAnyHost);
			  prefs = CFPreferencesCopyMultiple(
				  keys, CFSTR("com.apple.dock"),
				  kCFPreferencesCurrentUser,
				  kCFPreferencesAnyHost);
			  if (prefs)
				  CFRelease(prefs);
			  CFRelease(keys);
		  }
		});
		dispatch_group_async(pre_grp, q, ^{
		  early_status_notice = mkd_status_notice_start(^{
		    MW *ew = early_host_get();
		    if (ew)
			    host_weak_try(ew, "statusNotice", ^(id owner) {
			      host_status_items_changed(owner);
			    });
		  });
		});
		if (mkd_asset_dir(mkd_fsrep(root), "panel", adir,
		                  sizeof(adir))) {
			char *dup = strdup(adir);
			early_pa_done = dispatch_group_create();
			if (dup && early_pa_done)
				dispatch_group_async(early_pa_done, q, ^{
				  pre_pa = mkd_panel_assets_retain(dup, aloc,
					                           NULL, 0);
				  free(dup);
				});
			else
				free(dup);
			dup = strdup(adir);
			if (dup)
				dispatch_group_async(pre_grp, q, ^{
				  pre_sh = mkd_panel_assets_retain(
					  dup, "shadow", NULL, 0);
				  free(dup);
				});
		}
	}
	app = mkd_panel_app_shared();
	MSG1(BOOL, app, "setActivationPolicy:", long, POLICY_PROHIBITED);
	mkd_dock_items_prewarm_running_async();
	topo_grp = dispatch_group_create();
	if (topo_grp)
		dispatch_group_async(topo_grp, q, ^{
		  id tp = mkd_native_managed_displays();
		  if (tp)
			  pre_topo = (id)CFRetain(tp);
		});
	if (pre_grp) {
		dispatch_group_wait(pre_grp, DISPATCH_TIME_FOREVER);
		dispatch_release(pre_grp);
		pre_grp = NULL;
	}
	host_need(mkd_count(mkd_screens()) > 0, "No display available");
	host = MSG2(id, MID((id)mkd_panel_host_class(), "alloc"),
	            "initWithRoot:configuration:", id, root, id,
	            configuration);
	early_host_ref = host;
	early_host_set(host_state(host)->weak_self);
	host_state(host)->owns_session_endpoint = YES;
	if (topo_grp) {
		dispatch_group_wait(topo_grp, DISPATCH_TIME_FOREVER);
		dispatch_release(topo_grp);
	}
	if (pre_topo) {
		assign_owned(&host_state(host)->space_topology, pre_topo);
		pre_topo = nil;
	}
	tx_grp = dispatch_group_create();
	early_tx_done = dispatch_group_create();
	if (tx_grp && early_tx_done) {
		int skip_l25 = getenv("MKD_PANEL_SKIP_L25") != NULL;
		if (ss_out && *ss_out) {
			id cfg_ref = (id)CFRetain(configuration);
			const char *rfs = mkd_fsrep(root);
			dispatch_group_async(tx_grp, q, ^{
			  (void)mkd_panel_write_server_settings(cfg_ref, rfs,
				                                ss_out);
			  CFRelease(cfg_ref);
			});
		}
		if (so_out && *so_out && !skip_l25 && !early_owners_sent) {
			win_ow =
				CFSetCreateMutable(0, 0, &kCFTypeSetCallBacks);
			if (win_ow)
				dispatch_group_async(tx_grp, q, ^{
				  collect_layer25_owners(win_ow);
				});
		}
		dispatch_group_enter(early_tx_done);
		dispatch_group_notify(tx_grp, q, ^{
		  if (so_out && *so_out && !early_owners_sent)
			  write_fast_status_owners(so_out, pre_ow, win_ow,
				                   skip_l25);
		  else {
			  if (pre_ow)
				  CFRelease(pre_ow);
			  if (win_ow)
				  CFRelease(win_ow);
		  }
		  if (early_tx.active &&
		      !__atomic_exchange_n(&early_tx.tx_sent, 1,
			                   __ATOMIC_ACQ_REL))
			  mkd_panel_transport();
		  dispatch_group_leave(early_tx_done);
		});
		dispatch_release(tx_grp);
		tx_grp = NULL;
	} else {
		if (early_tx_done) {
			dispatch_release(early_tx_done);
			early_tx_done = NULL;
		}
		if (tx_grp)
			dispatch_release(tx_grp);
		if (ss_out && *ss_out)
			(void)mkd_panel_write_server_settings(
				configuration, mkd_fsrep(root), ss_out);
		if (so_out && *so_out && !early_owners_sent)
			write_fast_status_owners(
				so_out, pre_ow, NULL,
				getenv("MKD_PANEL_SKIP_L25") != NULL);
		else if (pre_ow)
			CFRelease(pre_ow);
	}
	snprintf(early_mask_dir, sizeof(early_mask_dir), "%s", adir);
	early_mask_loc = aloc;
	early_mask_cfg = config;
	__atomic_store_n(&early_ev_armed, 1, __ATOMIC_RELEASE);
	milestone("configured");
	source = CFMessagePortCreateRunLoopSource(NULL, port, 0);
	CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
	host_start(host, NULL);
	if (pre_pa)
		mkd_panel_assets_release(pre_pa);
	if (pre_sh)
		mkd_panel_assets_release(pre_sh);
	milestone("started");
	fprintf(stderr,
	        "KDE integrated panel, build %s %s, %d pt body, %s desktop / "
	        "attached fullscreen.\nStop with Ctrl-C (or SIGTERM).\n",
	        __DATE__, __TIME__, config.thickness,
	        config.floating ? "floating" : "attached");
	runUntilStopped(duration);
	if (duration <= 0) {
		HS *s = host_state(host);
		STOP_PTR(mkd_status_launches_stop, s->status_launches);
		fflush(NULL);
		_exit(0);
	}
	host_stop(host, NULL);
	early_host_set(NULL);
	early_host_ref = nil;
	memset(&early_tx, 0, sizeof(early_tx));
	CFMessagePortInvalidate(port);
	CFRunLoopRemoveSource(CFRunLoopGetMain(), source,
	                      kCFRunLoopCommonModes);
	CFRelease(source);
	CFRelease(port);
	if (check_port) {
		CFMessagePortInvalidate(check_port);
		CFRelease(check_port);
	}
	CFRelease(host);
	return 0;
}
