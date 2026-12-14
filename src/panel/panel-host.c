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
#include <ptrauth.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "../objc-hook.h"
#include "../objc.h"
#include "../asset-path.h"
#include "../dock/app-menu.h"
#include "../dock/fade-channel.h"
#include "../dock/frame.h"
#include "../menubar/menu-notice.h"
#include "../menubar/native-overview.h"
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
#include "ax-menu-view.h"
#include "composition-cache.h"
#include "dock-badges.h"
#include "dock-items.h"
#include "dock-session.h"
#include "docking.h"
#include "fade-sources.h"
#include "host-state.h"
#include "input-region.h"
#include "menu-query.h"
#include "minimize-targets.h"
#include "owner-watch.h"
#include "panel-host.h"
#include "preview.h"
#include "ready.h"
#include "remote-view.h"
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
#include "task-applet.h"
#include "tray-applets.h"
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
	REDRAW_ON_SET_NEEDS_DISPLAY = 1,
	AUTORESIZE_NONE = 0,
	OCCLUSION_VISIBLE = 1UL << 1,
	PTR_WEAK_POINTER = (5UL << 0) | (2UL << 8),
	UTF8_ENCODING = 4,
	IMG_TYPE_PNG = 4,
	POLICY_PROHIBITED = 2
};
extern char objc_empty_cache __asm("__objc_empty_cache");
extern char OBJC_CLASS_NSObject __asm("_OBJC_CLASS_$_NSObject");
extern char OBJC_METACLASS_NSObject __asm("_OBJC_METACLASS_$_NSObject");
struct objc_class_stub {
	uintptr_t isa;
	Class (*__ptrauth(ptrauth_key_function_pointer, 1, 0xc671)
	               initializer)(void *, uintptr_t);
};
extern const struct objc_class_stub
	mak4_source_layouts_stub __asm("_OBJC_CLASS_$_MAK4SourceLayouts");
extern id objc_storeWeak(id *location, id val);
extern double CACurrentMediaTime(void);
extern id NSStringFromRect(CGRect rect), NSStringFromSize(CGSize size),
	NSTemporaryDirectory(void);
extern id NSApp, NSGenericException, NSRunLoopCommonModes,
	NSWindowDidChangeOcclusionStateNotification,
	NSWorkspaceDidActivateApplicationNotification,
	NSWorkspaceDidHideApplicationNotification,
	NSWorkspaceDidUnhideApplicationNotification,
	NSWorkspaceActiveSpaceDidChangeNotification,
	NSWorkspaceDidLaunchApplicationNotification,
	NSWorkspaceDidTerminateApplicationNotification,
	NSWorkspaceDidWakeNotification, NSWorkspaceScreensDidWakeNotification,
	NSWorkspaceSessionDidBecomeActiveNotification,
	NSWorkspaceApplicationKey,
	NSApplicationDidChangeScreenParametersNotification;
AXError (*mak4_panel_host_ax_copy)(AXUIElementRef, CFStringRef, CFTypeRef *) =
	AXUIElementCopyAttributeValue;
/* MAK4_TIMING=1: milliseconds since host start at each milestone. */
static double host_started;
static char fallback_key;
static CFStringRef const host_port_name = CFSTR("org.mak4.panel.host");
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
enum mak4_popup_surface {
	MAK4_PS_NONE = 0,
	MAK4_PS_APP = 1,
	MAK4_PS_TRAY_LOCAL = 2,
	MAK4_PS_MENU = 3,
	MAK4_PS_TRAY = 4
};
#define PS_REMOTE(k) ((k) == MAK4_PS_MENU || (k) == MAK4_PS_TRAY)
#define PS_LOCAL(k) ((k) == MAK4_PS_APP || (k) == MAK4_PS_TRAY_LOCAL)
#define IS_CTX_CLICK(b, m) ((b) == 1UL || ((b) == 0UL && ((m) & (1UL << 18))))
struct mak4_active_popup {
	enum mak4_popup_surface kind;
	pid_t pid;
	uint64_t id;
	id port;
	int has_id;
};
struct panel_popup_target {
	int kind;
	int pad;
	uint64_t id;
	id view;
};
struct panel_popup_replay {
	int pending, kind;
	id window, target_view;
	CGPoint screen_pt;
	unsigned long btn, mods;
};
typedef char
	panel_popup_target_fit[sizeof(struct panel_popup_target) <=
	                                       MAK4_POPUP_SESSION_TARGET_MAX ?
	                               1 :
	                               -1];

/* The parts of the configuration dictionary read on hot paths, parsed once. */
struct host_config {
	struct mak4_panel_config panel;
	BOOL bottom, integrated, has_floatingness, coverage_needed;
};

struct host_state {
	id root, presentation_key, configuration, model, badges;
	unsigned badge_restarts;
	id windows, screens;
	struct mak4_space_target *space_targets;
	size_t space_target_count, panel_reveal_count, panel_reveal_cap;
	id background;
	struct mak4_host_state host_state;
	id space_topology, fallback_items, tray_layout, current_panels,
		fs_pool;
	BOOL coordinates_status, owns_session_endpoint, running, windows_dirty,
		front_dirty, appearance_switch, status_scan_pending,
		status_scan_queued, source_layouts_deferred,
		input_regions_deferred, status_startup_watched, docked,
		dock_ready, watching_applets, keyboard_active, awaiting_dock,
		receiving_status_capability, menubar_only,
		display_reconfig_registered, move_measure, finder_pid_valid,
		last_layouts_valid, lazy_desktop_pending;
	struct mak4_update_schedule updates;
	struct mak4_status_notice *status_registrations;
	dispatch_source_t tray_pixel_source;
	id status_pending;
	struct mak4_status_launches *status_launches;
	struct mak4_status_startup status_startup;
	struct mak4_owner_watch *status_startup_watch, *dock_watch;
	int status_startup_token, tray_thickness;
	struct mak4_window_events *window_events;
	id observers;
	struct mak4_window_moves *moves;
	struct mak4_space_state space_state;
	struct mak4_docking docking;
	struct mak4_dock_session *dock_session;
	pid_t dock_pid, fallback_pid, finder_pid;
	struct mak4_panel_motion floating_animation, bottom_reveal_motion;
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
	struct mak4_reveal_events *reveal_events;
	unsigned long generation, fallback_token;
	struct mak4_menu_query *fallback_query;
	id fade_sources;
	mach_port_t tray_pixel_port;
	struct mak4_status_host *tray_transport;
	id source_layouts;
	struct mak4_overview overview;
	struct mak4_weak *weak_self, *display_reconfig_ctx;
	id elig_cache;
	uint64_t cov_mask;
	double measure_last_time;
	dispatch_source_t measure_throttle_source, reveal_settle_source,
		compact_source;
	BOOL fronts_seeded, cov_mask_valid, measure_throttle_pending;
	struct mak4_active_popup active_popup;
	pid_t last_popup_pid;
	double last_popup_closed_at, direct_click_ts, fwd_click_ts;
	struct mak4_popup_session popup_session;
	struct panel_popup_target last_closed_target;
	struct panel_popup_replay popup_replay;
	id session_menu;
	struct host_config config;
};

struct c_ivar {
	int32_t *offset;
	const char *name, *type;
	uint32_t alignment_raw, size;
};
struct c_class_ro {
	uint32_t flags, instance_start, instance_size, reserved;
	const void *ivar_layout;
	const char *name;
	const void *base_methods, *base_protocols, *ivars, *weak_ivar_layout,
		*base_properties;
};
struct c_objc_class {
	void *__ptrauth(ptrauth_key_process_independent_data, 1, 0x6ae1) isa;
	void *__ptrauth(ptrauth_key_process_independent_data, 1, 0xb5ab) super;
	void *cache;
	uintptr_t vtable;
	const struct c_class_ro *__ptrauth(
		ptrauth_key_process_independent_data, 1, 0x61f8) ro;
};
#define HOST_OFF(field) \
        (int32_t)(sizeof(void *) + offsetof(struct host_state, field))
#define IV(i, n, t, a, sz) { &iv_off[i], n, t, a, (uint32_t)(sz) }
static int32_t iv_off[14] = { HOST_OFF(docked),
                              HOST_OFF(running),
                              HOST_OFF(floating_animation),
                              HOST_OFF(floating_display_link),
                              HOST_OFF(space_topology),
                              HOST_OFF(windows),
                              HOST_OFF(screens),
                              HOST_OFF(current_panels),
                              HOST_OFF(space_targets),
                              HOST_OFF(space_target_count),
                              HOST_OFF(panel_reveals),
                              HOST_OFF(panel_reveal_count),
                              HOST_OFF(background),
                              HOST_OFF(bottom_reveal_motion) };
static const struct {
	uint32_t entsize, count;
	struct c_ivar ivars[14];
} panel_host_ivars = {
	(uint32_t)sizeof(struct c_ivar),
	14,
	{ IV(0, "_docked", "B", 0, 1), IV(1, "_running", "B", 0, 1),
	  IV(2, "_floatingAnimation", "{mak4_panel_motion=ddd}", 3,
	     sizeof(struct mak4_panel_motion)),
	  IV(3, "_floatingDisplayLink", "@", 3, 8),
	  IV(4, "_spaceTopology", "@", 3, 8), IV(5, "_windows", "@", 3, 8),
	  IV(6, "_screens", "@", 3, 8), IV(7, "_currentPanels", "@", 3, 8),
	  IV(8, "_spaceTargets", "^v", 3, 8),
	  IV(9, "_spaceTargetCount", "Q", 3, 8),
	  IV(10, "_panelReveals", "^d", 3, 8),
	  IV(11, "_panelRevealCount", "Q", 3, 8),
	  IV(12, "_background", "@", 3, 8),
	  IV(13, "_bottomRevealMotion", "{mak4_panel_motion=ddd}", 3,
	     sizeof(struct mak4_panel_motion)) }
};
static const struct c_class_ro panel_host_meta_ro = {
	1, 40, 40, 0, NULL, "MAK4PanelHost", NULL, NULL, NULL, NULL, NULL
};
static const struct c_class_ro panel_host_class_ro = {
	0,
	(uint32_t)sizeof(void *),
	(uint32_t)(sizeof(void *) + sizeof(struct host_state)),
	0,
	NULL,
	"MAK4PanelHost",
	NULL,
	NULL,
	&panel_host_ivars,
	NULL,
	NULL
};
struct c_objc_class
	panel_host_metaclass __asm("_OBJC_METACLASS_$_MAK4PanelHost") = {
		&OBJC_METACLASS_NSObject, &OBJC_METACLASS_NSObject,
		&objc_empty_cache, 0, &panel_host_meta_ro
	};
struct c_objc_class panel_host_class __asm("_OBJC_CLASS_$_MAK4PanelHost") = {
	&panel_host_metaclass, &OBJC_CLASS_NSObject, &objc_empty_cache, 0,
	&panel_host_class_ro
};
#define host_state(self) \
        ((struct host_state *)((char *)(self) + sizeof(void *)))

typedef struct host_state HS;
typedef struct mak4_space_target SPT;
typedef struct mak4_panel_motion PM;
typedef struct mak4_weak MW;
static const uint16_t host_slot_offs[] = { offsetof(HS, root),
                                           offsetof(HS, presentation_key),
                                           offsetof(HS, configuration),
                                           offsetof(HS, model),
                                           offsetof(HS, windows),
                                           offsetof(HS, screens),
                                           offsetof(HS, background),
                                           offsetof(HS, space_topology),
                                           offsetof(HS, fallback_items),
                                           offsetof(HS, tray_layout),
                                           offsetof(HS, current_panels),
                                           offsetof(HS, fs_pool),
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
		mak4_set(d, k, v);
}
static inline void
ddel(id d, id k)
{
	if (d && k)
		mak4_del(d, k);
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
#define HOST_CUR(s, t) (mak4_space_current((t), (s)->space_topology) != 0)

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
	mak4_rel(old);
}

static void
weak_release_async(void *ctx)
{
	mak4_weak_release(ctx);
}

static id
create_source_layouts(void)
{
	Class cls = objc_lookUpClass("MAK4SourceLayouts");
	if (!cls)
		cls = mak4_source_layouts_stub.initializer(
			(void *)&mak4_source_layouts_stub, 0);
	return new_obj(cls);
}

static id
host_text_color(HS *s)
{
	return mak4_surface_color(mak4_get(s->configuration, "text"),
	                          MC("NSColor", "whiteColor"));
}

static void
host_parse_config(HS *s)
{
	id cfg = s->configuration;
	struct host_config *c = &s->config;

	c->panel = mak4_surface_config(cfg);
	c->bottom = c->panel.location == MAK4_PANEL_LOCATION_BOTTOM;
	c->integrated = mak4_flag(mak4_get(cfg, "integrated")) != 0;
	c->has_floatingness = mak4_get(cfg, "floatingness") != nil;
	c->coverage_needed = mak4_coverage_needed((CFDictionaryRef)cfg) != 0;
}

/* The configuration a popup sees, as mak4_panel_bg_presentation_config
 * gives it: fullscreen panels never float, and an integrated floating panel
 * follows the current floating animation. */
static struct mak4_panel_config
host_popup_cfg(HS *s, const SPT *t)
{
	struct mak4_panel_config c = s->config.panel;

	if (t->fullscreen) {
		if (c.floating || s->config.has_floatingness) {
			c.floating = 0;
			c.floatingness = 0.0;
		}
	} else if (s->config.integrated && c.floating) {
		c.floatingness = mak4_panel_bg_floatingness();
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
		mak4_assign(slot, nil);
	}
}

static void
pause_link(id link)
{
	if (link)
		MV1(link, "setPaused:", BOOL, YES);
}
static void host_dismiss_active_popup(id), host_teardown_popups(id),
	host_prepare_popup_click(id, enum mak4_popup_surface, pid_t),
	host_handle_popup_state(id, id, pid_t),
	host_record_click(HS *, double);
static BOOL host_open_local_popup(id, enum mak4_popup_surface, uint64_t, id,
                                  double);
static const struct mak4_popup_session_ops host_popup_ops;
static void
host_order_out(id self, id w)
{
	HS *s = host_state(self);
	if (mak4_visible(w))
		host_dismiss_active_popup(self);
	if (s->unoccluded_windows)
		MV1(s->unoccluded_windows, "removeObject:", id, w);
	MV1(w, "orderOut:", id, nil);
	mak4_panel_bg_set_visible(w, NO);
}

static void
host_stop_badges(HS *s)
{
	if (s->badges) {
		mak4_dock_badges_stop(s->badges);
		mak4_assign(&s->badges, nil);
	}
}

static void
host_clear_links(HS *s)
{
	clear_link(&s->floating_display_link);
	clear_link(&s->bottom_reveal_link);
	s->bottom_reveal_motion = (PM){ 0, 0, 0 };
}

static pid_t
frontmost_pid(void)
{
	return apppid(MID(mak4_ws(), "frontmostApplication"));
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
	id owner = mak4_weak_load(w);
	if (!owner)
		return;
	fn(owner);
	CFRelease(owner);
}
static void
host_bind_popup_prepare(id view, MW *w, enum mak4_popup_surface kind)
{
	MV1(view, "setPopupPrepare:", void (^)(pid_t, uint64_t),
	    ^(pid_t pid, uint64_t idv) {
	      (void)idv;
	      host_weak_run(w, ^(id owner) {
		host_prepare_popup_click(owner, kind, pid);
	      });
	    });
}
static void
host_bind_popup_open(id view, MW *w, enum mak4_popup_surface kind)
{
	MV1(view, "setPopupOpen:", BOOL(^)(id, double),
	    ^BOOL(id v, double ts) {
	      __block BOOL ok = NO;
	      host_weak_run(w, ^(id owner) {
		ok = host_open_local_popup(
			owner, kind,
			kind == MAK4_PS_APP ? (uint64_t)(uintptr_t)v :
					      (uint64_t)ML(v, "sourceWindow"),
			v, ts);
	      });
	      return ok;
	    });
}

static void
host_weak_try(MW *w, const char *tag, void (^fn)(id owner))
{
	host_weak_run(w, ^(id owner) {
	  mak4_try_log(tag, ^{
	    fn(owner);
	  });
	});
}

static void
host_weak_try_rel(MW *w, const char *tag, void (^fn)(id owner))
{
	host_weak_try(w, tag, fn);
	mak4_weak_release(w);
}
static void
host_main_async(MW *weak_ref, const char *tag, void (^fn)(id owner))
{
	MW *w = mak4_weak_retain(weak_ref);
	dispatch_async(dispatch_get_main_queue(), ^{
	  host_weak_try_rel(w, tag, fn);
	});
}
static void
host_bg_work(HS *s, long qos, const char *bg_tag, const char *main_tag,
             void (^bg)(void), void (^on_main)(id owner),
             void (^cleanup)(void))
{
	MW *w = mak4_weak_retain(s->weak_self);
	dispatch_async(dispatch_get_global_queue(qos, 0), ^{
	  void *pool = objc_autoreleasePoolPush();
	  mak4_try_log(bg_tag, bg);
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
		MW *wr = mak4_weak_retain(w);
		dispatch_source_t src =
			dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0,
			                       0, dispatch_get_main_queue());
		if (!src) {
			mak4_weak_release(wr);
			return 0;
		}
		dispatch_source_set_event_handler(src, ^{
		  host_weak_try(wr, tag, fn);
		});
		dispatch_source_set_cancel_handler(src, ^{
		  mak4_weak_release(wr);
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
	malloc_zone_pressure_relief(NULL, 0);
}
static void
host_compact_memory(id self)
{
	HS *s = host_state(self);
	arm_timer(&s->compact_source, s->weak_self, "compactMemory",
	          (int64_t)(300 * NSEC_PER_MSEC), 50 * NSEC_PER_MSEC, ^(id o) {
		    mak4_cancel_source(&host_state(o)->compact_source);
		    host_compact_memory_now();
		  });
}

static CGRect
dict_rect(id item, double dx)
{
	return CGRectMake(dx + mak4_double(mak4_get(item, "x")),
	                  mak4_double(mak4_get(item, "y")),
	                  mak4_double(mak4_get(item, "width")),
	                  mak4_double(mak4_get(item, "height")));
}

static BOOL
host_has_active_float_anim(HS *s)
{
	return mak4_panel_motion_active(s->floating_animation,
	                                CACurrentMediaTime()) != 0 ||
	       (s->floating_display_link &&
	        !MB(s->floating_display_link, "isPaused"));
}

static void
host_link_frame(id self, id link, const char *tag, void (^fn)(void))
{
	HS *s = host_state(self);
	if (!s->running || mak4_overview_active(&s->overview) ||
	    mak4_try_log(tag, fn))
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
	const char *env = getenv("MAK4_TIMING");
	if (env && *env)
		fprintf(stderr, "panel host %6.1f ms %s\n",
		        (mak4_uptime() - host_started) * 1000.0, name);
}

static void
host_need(int cond, const char *reason)
{
	if (!cond)
		mak4_raise(NSGenericException,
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
	mak4_space_binding(window, &t);
	return t;
}
static CGRect
view_screen_rect(id win, id v)
{
	CGRect wf = MSG2(CGRect, v, "convertRect:toView:", CGRect,
	                 mak4_bounds(v), id, nil);
	return MSG1(CGRect, win, "convertRectToScreen:", CGRect, wf);
}
static BOOL
host_bg_update(HS *s, const double *poses, const char *ctx_msg)
{
	id bg_err = nil;
	if (poses)
		MV2(s->background, "setPoses:count:", const double *, poses,
		    size_t, s->space_target_count);
	if (MSG6(BOOL, s->background,
	         "updateWithConfig:targets:count:hosts:"
	         "updateAppearance:error:",
	         id, s->configuration, const SPT *, s->space_targets, size_t,
	         s->space_target_count, id, s->windows, BOOL, NO, id *,
	         &bg_err))
		return YES;
	fprintf(stderr, "Panel: %s failed: %s\n", ctx_msg,
	        mak4_cstr(bg_err) ? mak4_cstr(bg_err) : "unknown error");
	return NO;
}
static int
space_targets_match_frames(const SPT *a, size_t na, const SPT *b, size_t nb)
{
	size_t i;
	if (!mak4_space_targets_equal(a, na, b, nb))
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
	SPT *t = mak4_space_copy_targets(s->space_topology, &n, NO, NULL);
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
	size_t i;
	char key[48];
	for (i = 0; i < n; i++)
		if (!t[i].fullscreen && mak4_space_current(&t[i], topology)) {
			mak4_space_key(&t[i], key);
			return STR(key);
		}
	return STR("");
}
static id
child_with_id(id parent, id identifier)
{
	id subs = parent ? MID(parent, "subviews") : nil;
	unsigned long i, n = mak4_count(subs);
	for (i = 0; i < n; i++)
		if (mak4_eq(MID(mak4_at(subs, i), "identifier"), identifier))
			return mak4_at(subs, i);
	return nil;
}
static BOOL
append_placement(id list, id window, CGRect frame, id scale, id spacing,
                 id popup, id cell, int visible, BOOL applet)
{
	CFDictionaryRef p = mak4_layout_placement(
		(CFTypeRef)window, (CFTypeRef)mak4_rectval(frame),
		(CFTypeRef)scale, (CFTypeRef)spacing, (CFTypeRef)popup,
		(CFTypeRef)cell, visible, applet);
	if (!p)
		return NO;
	mak4_add(list, (id)p);
	CFRelease(p);
	return YES;
}
static id
format_presentation_key(const double *poses, size_t count)
{
	char buf[1024], *out = buf;
	size_t cap = sizeof(buf), i, len = 0;
	int n;
	id key;
	if (!poses || !count)
		return STR("");
	if (count > (sizeof(buf) - 1) / 48 &&
	    !(out = malloc((cap = count * 48 + 1))))
		return STR("");
	for (out[0] = '\0', i = 0; i < count; i++) {
		n = snprintf(out + len, cap - len, "%.6f:%d,", poses[i],
		             poses[i] > 1e-6);
		if (n < 0 || (size_t)n >= cap - len)
			break;
		len += (size_t)n;
	}
	key = STR(out);
	if (out != buf)
		free(out);
	return key;
}
static void host_cancel_status_startup_watch(id), host_stop_awaiting_dock(id),
	host_schedule_build_windows(id), host_schedule_measure(id),
	host_schedule_reveal_measure(id), host_schedule_frame_refresh(id),
	host_schedule_floating_frame(id), host_post_source_layouts(id),
	host_post_status_layout(id), host_watch_applets(id),
	host_serve_dock(id), sync_bottom_reveal_timer(id),
	host_sync_reveal_settle(id), host_watch_running_apps(HS *);
static void host_layout_remote_tray(id, id), host_attach_status_owners(id, id),
	host_status_changed(id, id), host_menu_changed(id, id),
	host_layout_remote_menu(id, id, pid_t),
	host_release_idle_owner(id, pid_t), host_watch_owner(id, pid_t),
	host_update_fallback(id, pid_t), host_close_windows(id, id, BOOL),
	host_reveal_space(id, SEL, uint64_t),
	host_display_reconfig_cb(CGDirectDisplayID,
	                         CGDisplayChangeSummaryFlags, void *);
static void host_schedule_update(id, int, BOOL, void (^)(id));
static void host_measure(id, SEL);
static void host_update_popup_edge(id, id, SPT, struct mak4_surface, double);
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
	STOP_PTR(mak4_dock_session_stop, s->dock_session);
	STOP_PTR(mak4_owner_watch_stop, s->dock_watch);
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
		STOP_PTR(mak4_weak_release, s->display_reconfig_ctx);
}
static void
host_stop_handles(id self, BOOL post_layouts)
{
	HS *s = host_state(self);
	id vals = s->owner_exits ? MID(s->owner_exits, "allValues") : nil;
	unsigned long i, n = mak4_count(vals);
	STOP_PTR(mak4_menu_query_stop, s->fallback_query);
	host_stop_dock_session(s);
	host_stop_awaiting_dock(self);
	if (s->watching_applets) {
		tray_applets_unwatch();
		s->watching_applets = NO;
	}
	STOP_PTR(mak4_status_launches_stop, s->status_launches);
	STOP_PTR(mak4_status_host_stop, s->tray_transport);
	for (i = 0; i < n; i++)
		mak4_owner_watch_stop(nsptr(mak4_at(vals, i)));
	if (s->owner_exits)
		MV(s->owner_exits, "removeAllObjects");
	mak4_cancel_source(&s->tray_pixel_source);
	if (post_layouts)
		host_post_source_layouts(self);
	clear_bottom_reveal_timer(s);
	mak4_cancel_source(&s->reveal_settle_source);
	mak4_cancel_source(&s->measure_throttle_source);
	mak4_cancel_source(&s->compact_source);
	s->measure_throttle_pending = NO;
	clear_display_reconfig(s);
	mak4_overview_stop(&s->overview);
	STOP_PTR(mak4_status_notice_stop, s->status_registrations);
	STOP_PTR(mak4_window_events_stop, s->window_events);
	STOP_PTR(mak4_window_moves_destroy, s->moves);
	STOP_PTR(mak4_reveal_events_stop, s->reveal_events);
	mak4_docking_clear(&s->docking);
	mak4_space_clear(&s->space_state);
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

static BOOL
host_has_menu_surfaces(HS *s, pid_t pid)
{
	return pid > 0 &&
	       mak4_count(dget(s->menu_surfaces, mak4_integer(pid))) > 0;
}
static BOOL
host_coverage_eligible(HS *s, pid_t pid)
{
	id k = pid > 0 ? mak4_integer(pid) : nil, v;
	BOOL ok;
	if (!k)
		return NO;
	if ((v = dget(s->elig_cache, k)))
		return mak4_flag(v) != 0;
	ok = mak4_coverage_owner_eligible(pid) != 0;
	dset(s->elig_cache, k, mak4_boolean(ok));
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
	BOOL was_pending = s->updates.pending[MAK4_UPDATE_MEASURE] != 0;
	s->measure_last_time = now;
	if (!was_pending)
		s->move_measure = YES;
	mak4_update_invalidate(&s->updates);
	host_schedule_update(owner, MAK4_UPDATE_MEASURE, NO, ^(id o) {
	  host_measure(o, NULL);
	});
}
static void
host_window_moves(id owner)
{
	HS *s = host_state(owner);
	double now = CACurrentMediaTime(),
	       elapsed = now - s->measure_last_time;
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
					 host_fire_move_measure(
						 o, hs, CACurrentMediaTime());
		       }))
		return host_fire_move_measure(owner, s, now);
	s->measure_throttle_pending = YES;
}
static void
host_sync_moves(HS *s, BOOL refresh)
{
	MW *w = s->weak_self;
	if (!s->running || !host_needs_moves(s)) {
		STOP_PTR(mak4_window_moves_destroy, s->moves);
		return;
	}
	if (s->moves) {
		if (refresh)
			host_watch_running_apps(s);
		return;
	}
	s->moves = mak4_window_moves_create(^{
	  host_weak_try(w, "windowMoves", ^(id o) {
	    host_window_moves(o);
	  });
	});
	host_watch_running_apps(s);
}

static void
clear_observers(HS *s)
{
	unsigned long i, n = mak4_count(s->observers);
	for (i = 0; i < n; i++) {
		id pair = mak4_at(s->observers, i);
		MV1(mak4_at(pair, 0), "removeObserver:", id, mak4_at(pair, 1));
	}
	mak4_assign(&s->observers, nil);
}

static void
reset_floating_motion(HS *s)
{
	double base = host_cfg_floating(s) ? 1.0 : 0.0;
	s->floating_animation = (PM){ base, base, 0 },
	mak4_panel_bg_set_floatingness(base);
}
static void
host_dealloc(id self, SEL cmd)
{
	HS *s = host_state(self);
	size_t i;
	host_teardown_popups(self);
	if (s->weak_self) {
		objc_storeWeak(&s->weak_self->target, nil);
		dispatch_async_f(dispatch_get_main_queue(), s->weak_self,
		                 weak_release_async);
		s->weak_self = NULL;
	}
	clear_link(&s->floating_display_link);
	host_cancel_status_startup_watch(self);
	clear_observers(s);
	host_stop_badges(s);
	if (s->fs_pool) {
		host_close_windows(self, MID(s->fs_pool, "allValues"), NO);
		MV(s->fs_pool, "removeAllObjects");
	}
	host_stop_handles(self, NO);
	mak4_host_state_clear(&s->host_state);
	free(s->space_targets);
	free(s->panel_reveals);
	free(s->last_layouts);
	for (i = 0; i < LEN(host_slot_offs); i++)
		mak4_assign((char *)s + host_slot_offs[i], nil);
	MSUPER(void, self, objc_getClass("NSObject"), cmd);
}
static id
host_init_root_cfg_menubar(id self, SEL cmd, id root, id configuration,
                           BOOL menubar_only)
{
	static const struct {
		const char *k, *r, *d;
	} assets[2] = { { "panelAssets", "panel", "build/assets/panel" },
	                { "taskAssets", "tasks", "build/assets/tasks" } };
	static const size_t dict_offs[] = {
		offsetof(HS, tray_surfaces),  offsetof(HS, tray_pixels),
		offsetof(HS, status_rebinds), offsetof(HS, owner_exits),
		offsetof(HS, menu_surfaces),  offsetof(HS, fs_pool),
		offsetof(HS, elig_cache)
	};
	HS *s;
	id config, path;
	char resolved[PATH_MAX], legacy[PATH_MAX];
	size_t i, nkeys = menubar_only ? 1 : 2;
	(void)cmd;
	if (!(self = MSUPER(id, self, objc_getClass("NSObject"),
	                    sel_registerName("init"))))
		return nil;
	s = host_state(self);
	s->weak_self = mak4_weak_new(self);
	mak4_popup_session_init(&s->popup_session, &host_popup_ops,
	                        sizeof(struct panel_popup_target), self);
	config = configuration ? MID(configuration, "mutableCopy") :
	                         MC("NSMutableDictionary", "new");
	s->menubar_only = menubar_only;
	mak4_assign(&s->root, root);
	for (i = 0; i < nkeys; i++) {
		if (!(path = mak4_get_string(config, assets[i].k)))
			path = mak4_asset_dir(mak4_fsrep(root), assets[i].r,
			                      resolved, sizeof(resolved)) ?
			               STR(resolved) :
			               STR(assets[i].d);
		host_need(mak4_kind(path, "NSString") && mak4_length(path) > 0,
		          "theme asset directory must be a path");
		path = STR(mak4_asset_path(mak4_fsrep(path), legacy,
		                           sizeof(legacy)));
		mak4_put(config, assets[i].k,
		         MB(path, "isAbsolutePath") ?
		                 path :
		                 MSG1(id, root,
		                      "stringByAppendingPathComponent:", id,
		                      path));
	}
	assign_owned(&s->configuration, config);
	host_parse_config(s);
	reset_floating_motion(s);
	if (!menubar_only)
		mak4_assign(&s->model, mak4_dock_items_create());
	assign_owned(&s->windows, MC("NSMutableArray", "new"));
	mak4_assign(&s->background, mak4_panel_bg_create());
	s->coordinates_status = YES;
	mak4_assign(&s->fade_sources, mak4_fade_sources_create());
	assign_owned(&s->source_layouts, create_source_layouts());
	for (i = 0; i < LEN(dict_offs); i++)
		assign_owned((id *)((char *)s + dict_offs[i]),
		             MC("NSMutableDictionary", "new"));
	mak4_assign(&s->unoccluded_windows,
	            MSG1(id, CLS("NSHashTable"), "hashTableWithOptions:",
	                 unsigned long, PTR_WEAK_POINTER));
	return self;
}

static id
host_init_root_cfg(id self, SEL cmd, id root, id cfg)
{
	return host_init_root_cfg_menubar(self, cmd, root, cfg, NO);
}

static BOOL
host_bool_get(id self, SEL cmd)
{
	HS *s = host_state(self);
	return sel_isEqual(cmd, sel_registerName("overviewActive")) ?
	               mak4_overview_active(&s->overview) != 0 :
	       sel_isEqual(cmd, sel_registerName("menubarOnly")) ?
	               s->menubar_only :
	       sel_isEqual(cmd, sel_registerName("coordinatesStatus")) ?
	               s->coordinates_status :
	               s->owns_session_endpoint;
}
static void host_apply_docking(id, BOOL);
static void
host_bool_set(id self, SEL cmd, BOOL v)
{
	HS *s = host_state(self);
	if (sel_isEqual(cmd, sel_registerName("setCoordinatesStatus:")))
		s->coordinates_status = v != 0;
	else if (sel_isEqual(cmd, sel_registerName("setOwnsSessionEndpoint:")))
		s->owns_session_endpoint = v != 0;
	else if (host_cfg_floating(s) && mak4_docking_touch(&s->docking, v))
		host_apply_docking(self, v);
}

static id
host_composition_in(id w)
{
	return w ? child_with_id(MID(w, "contentView"),
	                         STR("mak4.panel-body")) :
	           nil;
}
static char fallback_left_key;

static id
host_fallback_in(id w)
{
	return w ? mak4_assoc(w, &fallback_key) : nil;
}

static void
set_layer_view(id v)
{
	MV1(v, "setWantsLayer:", BOOL, YES);
	MV1(v, "setLayerContentsRedrawPolicy:", long,
	    REDRAW_ON_SET_NEEDS_DISPLAY);
}

static id
make_layer_view(CGRect f, const char *ident)
{
	id v = MSG1(id, MID(CLS("NSView"), "alloc"), "initWithFrame:", CGRect,
	            f);
	if (ident)
		MV1(v, "setIdentifier:", id, STR(ident));
	set_layer_view(v);
	return v;
}
static void
host_foreach_win_rv(id win, void (^fn)(id v))
{
	Class rv_cls = mak4_remote_surface_view_class();
	id comp = host_composition_in(win),
	   subs = comp ? MID(comp, "subviews") : nil;
	unsigned long i, n = mak4_count(subs);
	for (i = 0; i < n; i++)
		if (MSG1(BOOL, mak4_at(subs, i), "isKindOfClass:", id,
		         (id)rv_cls))
			fn(mak4_at(subs, i));
}

static void
host_foreach_rv(HS *s, void (^fn)(id v))
{
	unsigned long i, n = mak4_count(s->windows);
	for (i = 0; i < n; i++)
		host_foreach_win_rv(mak4_at(s->windows, i), fn);
}
static id
host_ensure_fallback_in(id self, id window)
{
	HS *s = host_state(self);
	id fb = host_fallback_in(window), comp, fn, fg, ln;
	if (fb || !window || !(comp = host_composition_in(window)))
		return fb;
	fb = MSG1(id, MID((id)mak4_ax_menu_view_class(), "alloc"),
	          "initWithFrame:", CGRect, mak4_bounds(comp));
	set_layer_view(fb);
	mak4_setassoc(window, &fallback_key, fb);
	fn = mak4_get(s->configuration, "fontSize");
	MV1(fb, "setFont:", id,
	    MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat,
	         fmin(fmax(fn ? mak4_double(fn) : 14.0, 8.0), 32.0)));
	fg = host_text_color(s);
	MV1(fb, "setForeground:", id, fg);
	MV1(fb, "setPanelAssets:", id,
	    mak4_get(s->configuration, "panelAssets"));
	MV1(fb, "setHighlightedText:", id, mak4_applet_hover_foreground(fg));
	ln = mak4_assoc(window, &fallback_left_key);
	MV1(fb, "setContentLeft:", CGFloat, (ln ? mak4_double(ln) : 0.0));
	host_bind_popup_prepare(fb, s->weak_self, MAK4_PS_MENU);
	MV1(comp, "addSubview:", id, fb);
	CFRelease(fb);
	return fb;
}
static void
host_apply_fallback_win(id self, HS *s, id win, const SPT *target, pid_t pid,
                        BOOL allow_front)
{
	char tkey[48];
	pid_t owner;
	id fb;
	mak4_space_key(target, tkey);
	if ((owner = mak4_space_owner(&s->space_state, tkey)) <= 0 &&
	    allow_front)
		owner = mak4_space_front(&s->space_state, tkey);
	if (owner != pid)
		return;
	fb = host_ensure_fallback_in(self, win);
	if (fb && (allow_front || !MB(fb, "showsOwner"))) {
		MV1(fb, "showItems:", id,
		    (s->fallback_items ? s->fallback_items :
		                         MC("NSArray", "array")));
		MV1(fb, "setOwner:", pid_t, pid);
	}
}
static id
host_view_in(id self, SEL cmd, id window)
{
	id comp = host_composition_in(window),
	   subs = comp ? MID(comp, "subviews") : nil;
	Class pv_cls = mak4_panel_preview_class();
	unsigned long i, n = mak4_count(subs);
	for ((void)self, (void)cmd, i = 0; i < n; i++)
		if (MSG1(BOOL, mak4_at(subs, i), "isKindOfClass:", id,
		         (id)pv_cls))
			return mak4_at(subs, i);
	return nil;
}
static id
host_current_window(id self, SPT *out)
{
	HS *s = host_state(self);
	unsigned long i, n = mak4_count(s->windows);
	for (i = 0; i < n; i++) {
		id w = mak4_at(s->windows, i);
		SPT t = space_target(w);
		if (!HOST_CUR(s, &t))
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
	id f = first_obj(dget(map, mak4_integer(pid))),
	   p = f ? mak4_get(f, "port") : nil;
	return mak4_kind(p, "NSString") ? p : nil;
}
static double *
host_copy_poses_at(id self, double now)
{
	HS *s = host_state(self);
	double *poses = s->space_target_count ?
	                        calloc(s->space_target_count, sizeof(*poses)) :
	                        NULL;
	if (poses)
		mak4_host_poses(&s->docking, s->space_targets,
		                s->space_target_count, s->floating_animation,
		                now, host_cfg_floating(s), poses);
	return poses;
}
static void
host_close_windows(id self, id windows, BOOL finish_menu)
{
	HS *s = host_state(self);
	unsigned long i, n = mak4_count(windows);
	for (i = 0; i < n; i++) {
		id w = mak4_at(windows, i), fb = host_fallback_in(w), v, ta;
		if (s->unoccluded_windows)
			MV1(s->unoccluded_windows, "removeObject:", id, w);
		if (fb) {
			MV1(fb, "setPopupPrepare:", void (^)(pid_t, uint64_t),
			    nil);
			MV(fb, "clear");
		}
		if (finish_menu && fb)
			MV(fb, "finishMenuWork");
		else if (!finish_menu)
			MV1(w, "setIdentifier:", id, nil);
		host_foreach_win_rv(w, ^(id rv) {
		  MV1(rv, "setPopupPrepare:", void (^)(pid_t, uint64_t), nil);
		  MV1(rv, "setPopupOpen:", BOOL(^)(id, double), nil);
		});
		if ((v = host_view_in(self, NULL, w))) {
			if ((ta = MID(v, "taskApplet"))) {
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
	if (!s || i >= s->space_target_count)
		return 0.0;
	target = s->space_targets[i];
	if (!target.fullscreen)
		return 1.0;
	if (!active)
		return 0.0;
	if (s->config.bottom) {
		if (mak4_get(s->configuration, "fullscreenReveal") &&
		    !mak4_flag(mak4_get(s->configuration, "fullscreenReveal")))
			return 0.0;
		v = fmin(fmax(mak4_panel_motion_value(s->bottom_reveal_motion,
		                                      CACurrentMediaTime()),
		              0.0),
		         1.0);
		if (s->bottom_reveal_motion.target > 0.0)
			v = fmax(v, 1e-6);
		return isfinite(v) && v > 0.0 ? v : 0.0;
	}
	mak4_space_key(&target, key);
	v = mak4_space_reveal_default(&s->space_state, key, target.space,
	                              refresh ? 1 : 0, 0.0);
	return isfinite(v) && v > 0.0 ? v : 0.0;
}

static void
host_refresh_mat(id w)
{
	mak4_panel_material_refresh(MID(w, "contentView"));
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
	mak4_panel_bg_set_visible(window, want && on_space);
	visible = mak4_visible(window);
	if (!want) {
		if (s->unoccluded_windows)
			MV1(s->unoccluded_windows, "removeObject:", id,
			    window);
		if (!visible)
			return NO;
		return defer_order && order_out ? mak4_add(order_out, window) :
		                                  host_order_out(self, window),
		       YES;
	}
	if (visible)
		return NO;
	if (defer_order && order_in)
		mak4_add(order_in, window);
	else {
		host_refresh_mat(window);
		MV(window, "displayIfNeeded");
		MV(CLS("CATransaction"), "flush");
		MV(window, "orderFrontRegardless");
		if (on_space && s->unoccluded_windows)
			mak4_add(s->unoccluded_windows, window);
	}
	return YES;
}
#define host_set_vis(self, w, t, on, rv) \
        host_apply_panel_visibility((self), (w), (t), (on), (rv), NO, nil, nil)
static void
set_window_input_region(id window, CGRect body)
{
	long wnum = window ? mak4_winnum(window) : 0;
	CGRect wf;
	if (wnum <= 0)
		return;
	wf = mak4_frame(window);
	if (mak4_panel_input_region(
		    (uint32_t)wnum,
		    CGRectMake(CGRectGetMinX(body),
		               CGRectGetHeight(wf) - CGRectGetMaxY(body),
		               CGRectGetWidth(body), CGRectGetHeight(body))))
		fprintf(stderr,
		        "Panel: cannot set input region for window %ld\n",
		        wnum);
}
static void
ensure_display_link(id self, id *slot, const char *sel)
{
	if (!*slot) {
		id win = host_current_window(self, NULL),
		   screen = win ? MID(win, "screen") : nil;
		if (!screen && !(screen = MC("NSScreen", "mainScreen")) &&
		    !(screen = first_obj(mak4_screens())))
			return;
		mak4_assign(slot, MSG2(id, screen,
		                       "displayLinkWithTarget:selector:", id,
		                       self, SEL, sel_registerName(sel)));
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
				mak4_space_reveals_invalidate(&s->space_state);
				host_post_source_layouts(self);
			}
			return;
		}
	}
	visible = mak4_visible(window) &&
	          (MSG(unsigned long, window, "occlusionState") &
	           OCCLUSION_VISIBLE) != 0;
	if (visible == (mak4_has(s->unoccluded_windows, window) != 0))
		return;
	mak4_panel_bg_set_visible(window, visible);
	if (visible) {
		mak4_add(s->unoccluded_windows, window);
		if (!target.fullscreen) {
			host_refresh_mat(window);
			MV(CLS("CATransaction"), "flush");
		}
	} else
		MV1(s->unoccluded_windows, "removeObject:", id, window);
}
static id
host_fade_windows(id self, SEL cmd)
{
	HS *s = host_state(self);
	id res = MC("NSMutableString", "string");
	uint64_t current = 0;
	unsigned long i, n = mak4_count(s->windows);
	for ((void)cmd, i = 0; i < n; i++) {
		id window = mak4_at(s->windows, i);
		SPT target = space_target(window);
		if (s->space_target_count &&
		    target.display == s->space_targets[0].display &&
		    HOST_CUR(s, &target))
			current = target.parent;
		appendf(res, "%u %llu\n", (uint32_t)mak4_winnum(window),
		        (unsigned long long)target.parent);
	}
	if (s->running)
		MV1(res, "appendString:", id,
		    mak4_fade_sources_windows(s->fade_sources, current));
	return res;
}
static void
host_publish_fade_windows(id self, SEL cmd)
{
	HS *s = host_state(self);
	id data;
	if ((void)cmd, s->menubar_only || !s->owns_session_endpoint)
		return;
	mak4_fade_sources_set_pending(s->fade_sources, 1);
	if ((data = mak4_ns_utf8(host_fade_windows(self, NULL))) &&
	    mak4_fade_channel_publish(MSG(const char *, data, "bytes"),
	                              MSG(size_t, data, "length")))
		mak4_fade_sources_set_pending(s->fade_sources, 0);
}
static id
host_status(id self, SEL cmd)
{
	HS *s = host_state(self);
	id report = MC("NSMutableString", "string");
	double *poses = host_copy_poses_at(self, CACurrentMediaTime());
	id first_scr = first_obj(mak4_screens());
	CGFloat top = first_scr ? CGRectGetMaxY(mak4_frame(first_scr)) : 0.0;
	unsigned long i, nwin = mak4_count(s->windows),
			 nscr = mak4_count(s->screens);
	(void)cmd;
	appendf(report,
	        "PASS: panel host replies; pid=%d space=%llu front=%d "
	        "overview=%d\n",
	        getpid(), (unsigned long long)mak4_native_space(),
	        frontmost_pid(), mak4_overview_active(&s->overview));
	if (!s->menubar_only) {
		id docks = MSG1(id, CLS("NSRunningApplication"),
		                "runningApplicationsWithBundleIdentifier:", id,
		                STR("com.apple.dock"));
		appendf(report,
		        "  nativeDock=%s pid=%d replacement=%s "
		        "appDockMenus=%zu\n",
		        mak4_count(docks) ? "running" : "stopped",
		        apppid(first_obj(docks)),
		        s->dock_ready ? "retired" : "pending",
		        mak4_app_menu_port_count());
	}
	appendf(report, "  animationFrames=%lu animationMaxMs=%.3f\n",
	        s->animation_frames, s->animation_max * 1000.0);
	for (i = 0; i < nwin && i < nscr && i < s->space_target_count; i++) {
		id window = mak4_at(s->windows, i),
		   scr = mak4_at(s->screens, i), view;
		uint32_t display = mak4_screen_display(scr);
		CGRect win_frame = mak4_frame(window);
		SPT t = s->space_targets[i];
		struct mak4_surface surf =
			mak4_surface_for(s->configuration, mak4_frame(scr),
			                 t.fullscreen, poses ? poses[i] : 0.0);
		__block unsigned long tray_l = 0, menu_l = 0, raster_l = 0,
				      applet_l = 0;
		id trays = MC("NSMutableString", "string");
		appendf(report,
		        "  display=%u space=%llu visible=%d onSpace=%d "
		        "fullscreen=%d wall=%llu frame=%s pose=%g\n"
		        "    panelHeight=%g nativeMenuHeight=%d docked=%d "
		        "dockings=%lu coverageNotices=%lu watchedApps=%zu "
		        "windowSnapshots=%lu\n",
		        display, (unsigned long long)t.parent,
		        (int)mak4_visible(window),
		        (int)MB(window, "isOnActiveSpace"), t.fullscreen,
		        (unsigned long long)(t.fullscreen ? t.space : 0),
		        mak4_cstr(NSStringFromRect(win_frame)),
		        poses ? poses[i] : -1.0, surf.thickness,
		        mak4_native_menubar_height(display), (int)s->docked,
		        s->dockings, s->coverage_notices,
		        mak4_window_moves_count(s->moves), s->snapshots);
		host_foreach_win_rv(window, ^(id child) {
		  id cid = MID(child, "identifier");
		  if (PREFIX(cid, "tray/")) {
			  CGRect f = view_screen_rect(window, child);
			  const char *sh;
			  tray_l++;
			  raster_l += (MID(child, "pixels") != nil);
			  applet_l += MB(child, "hasAppletLayer") != 0;
			  appendf(trays, " %s={%g,%g %gx%g}", mak4_cstr(cid),
				  f.origin.x, top - CGRectGetMaxY(f),
				  f.size.width, f.size.height);
			  if (MID(child, "applet"))
				  sh = MSG(const char *, child, "appletShown"),
				  appendf(trays, "=%s", sh ? sh : "");
		  } else if (mak4_eqs(cid, "remote-menu"))
			  menu_l++;
		});
		appendf(report,
		        "    trayLayers=%lu rasterLayers=%lu "
		        "appletLayers=%lu pixelRejects=%lu menuLayers=%lu "
		        "popupEdge=%g%s\n    ",
		        tray_l, raster_l, applet_l, s->tray_pixel_rejects,
		        menu_l, top - mak4_panel_popup_edge(window),
		        mak4_cstr(trays));
		view = host_view_in(self, NULL, window);
		if (!s->menubar_only)
			appendf(report, "tasks=%s ",
			        mak4_cstr(NSStringFromRect(
					view ? MRECT(view, "tasksFrame") :
					       CGRectZero)));
		appendf(report, "menuStart=%g statusWidth=%g trayRight=%g",
		        view ? MD(view, "menuStart") : 0.0,
		        host_status_total(self),
		        win_frame.origin.x +
		                (view ? MD(view, "trayRight") : 0.0));
		if (!s->menubar_only) {
			id ta = view ? MID(view, "taskApplet") : nil;
			id btns = ta ? MID(ta, "taskButtons") : nil;
			unsigned long k, nbtn = mak4_count(btns);
			for (k = 0; k < nbtn; k++) {
				id btn = mak4_at(btns, k),
				   irv = MSG1(id, btn, "valueForKey:", id,
				              STR("iconRect"));
				appendf(report, " [%s icon=%s]",
				        mak4_cstr(NSStringFromRect(
						mak4_frame(btn))),
				        mak4_cstr(NSStringFromRect(
						irv ? MRECT(irv, "rectValue") :
						      CGRectZero)));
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
	unsigned long i, n = mak4_count(s->windows);
	char name[64];
	(void)cmd;
	MSG4(BOOL, MC("NSFileManager", "defaultManager"),
	     "createDirectoryAtPath:withIntermediateDirectories:"
	     "attributes:error:",
	     id, directory, BOOL, YES, id, nil, id *, NULL);
	for (i = 0; i < n; i++) {
		id content = MID(mak4_at(s->windows, i), "contentView"), path,
		   png;
		CGRect bounds = mak4_bounds(content);
		id rep = MSG1(id, content,
		              "bitmapImageRepForCachingDisplayInRect:", CGRect,
		              bounds);
		if (!rep)
			continue;
		snprintf(name, sizeof(name), "panel-%lu.png", i);
		path = mak4_path_join(directory, name);
		MV2(content, "cacheDisplayInRect:toBitmapImageRep:", CGRect,
		    bounds, id, rep);
		png = MSG2(id, rep, "representationUsingType:properties:",
		           unsigned long, IMG_TYPE_PNG, id, empty);
		if (png && MSG2(BOOL, png, "writeToFile:atomically:", id, path,
		                BOOL, YES))
			appendf(written, "%s %ldx%ld px for %s\n",
			        mak4_cstr(path), ML(rep, "pixelsWide"),
			        ML(rep, "pixelsHigh"),
			        mak4_cstr(NSStringFromSize(bounds.size)));
	}
	return written;
}

static void
host_display_reconfig_cb(CGDirectDisplayID display,
                         CGDisplayChangeSummaryFlags flags, void *ctx)
{
	if ((void)display, !(flags & kCGDisplayBeginConfigurationFlag))
		host_main_async(ctx, "displayReconfig", ^(id owner) {
		  if (host_state(owner)->running)
			  host_dismiss_active_popup(owner),
				  host_schedule_build_windows(owner);
		});
}
static void
host_recycle_fs_window(id self, HS *s, id w, BOOL hide)
{
	id fb = host_fallback_in(w), comp = host_composition_in(w),
	   view = host_view_in(self, NULL, w), rm;
	if (fb)
		MV(fb, "clear");
	if (comp) {
		if ((rm = child_with_id(comp, STR("remote-menu"))))
			MV(rm, "removeFromSuperview");
		mak4_panel_tray_changed(comp, nil, CGRectZero, nil);
	}
	if (view)
		MV(view, hide ? "stop" : "start");
	if (hide) {
		host_order_out(self, w);
		MV1(w, "setLevel:", long, 0L);
	} else {
		MV1(w, "setLevel:", long, MAK4_PANEL_BG_LEVEL);
		if (s->unoccluded_windows)
			MV1(s->unoccluded_windows, "removeObject:", id, w);
	}
}
static void
host_sync_current_panels(id self, BOOL apply_vis, pid_t front, pid_t finder)
{
	HS *s = host_state(self);
	id cur = MC("NSMutableIndexSet", "new");
	unsigned long nwin = mak4_count(s->windows);
	size_t i;
	ensure_panel_reveals(s, s->space_target_count);
	for (i = 0; i < s->space_target_count; i++) {
		BOOL active = HOST_CUR(s, &s->space_targets[i]);
		double rv = host_effective_reveal(s, i, active, 1);
		if (active)
			MV1(cur, "addIndex:", unsigned long, i);
		set_reveal(s, i, rv);
		if (apply_vis && i < nwin)
			host_set_vis(self, mak4_at(s->windows, i),
			             &s->space_targets[i], active, rv);
		else if (!apply_vis) {
			char key[48];
			mak4_space_key(&s->space_targets[i], key);
			mak4_space_select_owner(&s->space_state, key,
			                        active ? front : finder);
		}
	}
	assign_owned(&s->current_panels, cur);
}
static id
host_make_panel_window(id self, SPT target)
{
	static const char *const wbools[] = {
		"setReleasedWhenClosed:", "setHidesOnDeactivate:",
		"setOpaque:", "setHasShadow:", "setIgnoresMouseEvents:"
	};
	HS *s = host_state(self);
	struct mak4_surface surface = mak4_panel_bg_surface(
		s->configuration, target.screen, (target.fullscreen != 0));
	MW *weak_host = s->weak_self;
	id window =
		MSG4(id, MID(CLS("NSPanel"), "alloc"),
		     "initWithContentRect:styleMask:backing:defer:", CGRect,
		     surface.window, unsigned long,
		     STYLE_BORDERLESS | STYLE_NONACTIVATING, unsigned long,
		     BACKING_BUFFERED, BOOL, NO);
	id clip, comp, view, body_config, ta;
	size_t bi;
	MV1(window, "setIdentifier:", id, STR("mak4.panel"));
	MV1(window, "setAnimationBehavior:", long, 2L);
	for (bi = 0; bi < LEN(wbools); bi++)
		MV1(window, wbools[bi], BOOL, NO);
	MV1(window, "setAcceptsMouseMovedEvents:", BOOL, YES);
	MV1(window, "setBackgroundColor:", id, MC("NSColor", "clearColor"));
	MV1(window, "setLevel:", long, MAK4_PANEL_BG_LEVEL);
	mak4_space_bind(window, &target);
	milestone("panel window bound");
	clip = make_layer_view(CGRectMake(0, 0, CGRectGetWidth(surface.window),
	                                  CGRectGetHeight(surface.window)),
	                       NULL);
	comp = make_layer_view(CGRectMake(0, 0, CGRectGetWidth(surface.frame),
	                                  surface.thickness),
	                       "mak4.panel-body");
	MV1(clip, "addSubview:", id, comp);
	view = MSG2(id, MID((id)mak4_panel_preview_class(), "alloc"),
	            "initWithRoot:model:", id, s->root, id, s->model);
	milestone("panel preview initialized");
	set_layer_view(view);
	MV1(view, "setDrawsChrome:", BOOL, YES);
	MV1(view, "setDrawsBackground:", BOOL, NO);
	mak4_setframe(view, mak4_bounds(comp));
	MV1(view, "setAccessibilityLabel:", id, STR("Panel"));
	body_config = MID(s->configuration, "mutableCopy");
	mak4_put(body_config, "floating", mak4_boolean(0));
	MV1(view, "setSurfaceConfiguration:", id, body_config);
	CFRelease(body_config);
	MV1(view, "setTrayChanged:", void (^)(void), ^{
	  host_weak_run(weak_host, ^(id owner) {
	    if (!mak4_panel_motion_active(
			host_state(owner)->floating_animation,
			CACurrentMediaTime()))
		    host_schedule_reveal_measure(owner);
	  });
	});
	MV1(view, "setAutoresizingMask:", unsigned long, AUTORESIZE_NONE);
	if ((ta = MID(view, "taskApplet"))) {
		host_bind_popup_open(ta, weak_host, MAK4_PS_APP);
		MV1(ta, "setPopupPrepare:", void (^)(id), ^(id btn) {
		  (void)btn;
		  host_weak_run(weak_host, ^(id owner) {
		    host_record_click(host_state(owner), 0.0);
		    host_dismiss_active_popup(owner);
		  });
		});
	}
	mak4_setassoc(window, &fallback_left_key,
	              mak4_number(surface.geometry.content.left -
	                          surface.geometry.frame.x));
	MV1(comp, "addSubview:", id, view);
	MV1(window, "setContentView:", id, clip);
	host_update_popup_edge(self, window, target, surface,
	                       target.fullscreen ? 0.0 : 1.0);
	if (s->fallback_pid > 0)
		host_apply_fallback_win(self, s, window, &target,
		                        s->fallback_pid, YES);
	MV(view, "start");
	milestone("panel preview started");
	CFRelease(view);
	CFRelease(comp);
	CFRelease(clip);
	return window;
}
static void
host_build_windows_impl(id self, BOOL active_only, BOOL refresh_topo)
{
	HS *s = host_state(self);
	size_t ntargets = 0, i;
	SPT *targets;
	id previous, expanded, live_spaces, to_close, cur_panels;
	double *poses;
	BOOL deferred = NO;
	unsigned long p, nleft;
	if (!s->running)
		return;
	s->move_measure = s->last_layouts_valid = s->cov_mask_valid = NO;
	if (refresh_topo || !s->space_topology)
		mak4_assign(&s->space_topology,
		            mak4_native_managed_displays());
	mak4_space_reveals_reset(&s->space_state);
	if (!(targets = mak4_space_copy_targets(s->space_topology, &ntargets,
	                                        active_only, &deferred))) {
		fprintf(stderr, "Panel: native menu-Space topology "
		                "unavailable; awaiting display update\n");
		return;
	}
	s->lazy_desktop_pending = active_only ? deferred : NO;
	host_clear_links(s);
	mak4_cancel_source(&s->reveal_settle_source);
	previous = s->windows ? MID(s->windows, "mutableCopy") :
	                        MC("NSMutableArray", "new");
	assign_owned(&s->windows, MC("NSMutableArray", "new"));
	mak4_assign(&s->presentation_key, nil);
	free(s->space_targets);
	s->space_targets = targets;
	s->space_target_count = ntargets;
	expanded = MC("NSMutableArray", "new");
	live_spaces = MC("NSMutableSet", "new");
	for (i = 0; i < ntargets; i++) {
		char key[48];
		mak4_add(expanded, s->space_targets[i].screen);
		mak4_space_key(&s->space_targets[i], key);
		mak4_add(live_spaces, STR(key));
	}
	mak4_space_retain(&s->space_state, &s->docking, (CFSetRef)live_spaces);
	CFRelease(live_spaces);
	if (!active_only && !s->fronts_seeded) {
		mak4_space_seed_fronts(&s->space_state, s->space_topology,
		                       targets, ntargets);
		s->fronts_seeded = YES;
	}
	assign_owned(&s->screens, expanded);
	for (i = 0; i < ntargets; i++) {
		SPT target = s->space_targets[i];
		id existing = nil, fs_cand = nil, window, dkey;
		BOOL reused_fs = NO, from_pool = NO;
		unsigned long j, nprev = mak4_count(previous);
		for (j = 0; j < nprev; j++) {
			id cand = mak4_at(previous, j);
			SPT bound = space_target(cand);
			if (mak4_space_targets_equal(&bound, 1, &target, 1)) {
				existing = cand;
				break;
			}
			if (!fs_cand && target.fullscreen &&
			    bound.fullscreen &&
			    bound.display == target.display)
				fs_cand = cand;
		}
		if (!existing && fs_cand) {
			existing = fs_cand;
			reused_fs = YES;
		}
		if (!existing && target.fullscreen && s->fs_pool &&
		    (existing = dget(s->fs_pool,
		                     (dkey = mak4_integer(target.display))))) {
			CFRetain(existing);
			ddel(s->fs_pool, dkey);
			reused_fs = from_pool = YES;
		}
		if (existing) {
			if (reused_fs)
				host_recycle_fs_window(self, s, existing, NO);
			mak4_space_bind(existing, &target);
			mak4_add(s->windows, existing);
			if (from_pool)
				CFRelease(existing);
			else
				MV1(previous, "removeObjectIdenticalTo:", id,
				    existing);
			continue;
		}
		window = host_make_panel_window(self, target);
		mak4_add(s->windows, window);
		CFRelease(window);
	}
	to_close = mak4_arr();
	for (p = 0, nleft = mak4_count(previous); p < nleft; p++) {
		id w = mak4_at(previous, p), dkey;
		SPT bound = space_target(w);
		if (bound.fullscreen && s->fs_pool &&
		    !dget(s->fs_pool, (dkey = mak4_integer(bound.display)))) {
			host_recycle_fs_window(self, s, w, YES);
			dset(s->fs_pool, dkey, w);
		} else
			mak4_add(to_close, w);
	}
	host_close_windows(self, to_close, NO);
	CFRelease(previous);
	poses = host_copy_poses_at(self, CACurrentMediaTime());
	if (!host_bg_update(s, poses, "background update"))
		return free(poses);
	free(poses);
	milestone("panel backgrounds updated");
	ensure_panel_reveals(s, ntargets);
	cur_panels = MC("NSMutableIndexSet", "new");
	s->input_regions_deferred = YES;
	for (i = 0; i < mak4_count(s->windows) && i < s->space_target_count;
	     i++) {
		id w = mak4_at(s->windows, i);
		SPT t = s->space_targets[i];
		BOOL cur = HOST_CUR(s, &t);
		double rv = host_effective_reveal(s, i, cur, 1);
		if (cur)
			MV1(cur_panels, "addIndex:", unsigned long, i);
		set_reveal(s, i, rv);
		if (t.fullscreen) {
			host_position_reveal_window(self, i, w, t, rv);
			host_set_vis(self, w, &t, cur, rv);
		} else
			mak4_panel_bg_set_visible(w, cur && mak4_visible(w));
	}
	assign_owned(&s->current_panels, cur_panels);
	host_sync_reveal_settle(self);
	host_publish_fade_windows(self, NULL);
	s->appearance_switch = YES;
	host_schedule_measure(self);
}

static void
host_build_windows(id self, SEL cmd)
{
	(void)cmd;
	host_build_windows_impl(self, NO, YES);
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
	mak4_space_key(&t, key);
	return !t.fullscreen && !mak4_docking_saved(&s->docking, key) &&
	       host_popup_cfg(s, &t).floating;
}
static void
host_adopt_desktop(id self, SEL cmd, id key)
{
	HS *s = host_state(self);
	const char *ks = mak4_cstr(key);
	BOOL empty = !ks || !*ks;
	double tgt;
	if ((void)cmd,
	    !mak4_docking_adopt(&s->docking, empty ? "" : ks) && !empty)
		return;
	s->docked = empty || s->docking.docked != 0;
	mak4_panel_bg_set_docked(s->docked);
	tgt = (empty || !host_cfg_floating(s) || s->docked) ? 0.0 : 1.0;
	s->floating_animation = (PM){ tgt, tgt, 0 },
	mak4_panel_bg_set_floatingness(tgt);
	pause_link(s->floating_display_link);
}
static void
host_apply_docking(id self, BOOL touching)
{
	HS *s = host_state(self);
	s->docked = s->docking.docked != 0;
	mak4_panel_bg_set_docked(s->docked);
	s->dockings++;
	mak4_panel_motion_retarget(&s->floating_animation, touching,
	                           CACurrentMediaTime());
	if (s->appearance_switch)
		mak4_panel_motion_settle(&s->floating_animation, touching);
}

static double
host_reveal_shift(struct mak4_panel_config config, double thickness,
                  double reveal)
{
	double tr = mak4_reveal_travel(
		isfinite(reveal) && reveal > 0.0 ? reveal : 0.0, thickness, 0,
		0, 0);
	return config.location == MAK4_PANEL_LOCATION_BOTTOM ? -tr : tr;
}
static void
host_update_popup_edge(id self, id window, SPT target,
                       struct mak4_surface surface, double reveal)
{
	HS *s = host_state(self);
	struct mak4_panel_config cfg;
	BOOL fl;
	double shift, sp;
	CGFloat edge;
	if (!window || !target.screen)
		return;
	cfg = host_popup_cfg(s, &target);
	fl = host_prefers_floating_applets(self, window);
	sp = fl ? (double)MAK4_PANEL_LARGE_SPACING : 0.0;
	shift = target.fullscreen || reveal < 1.0 ?
	                host_reveal_shift(cfg, surface.thickness, reveal) :
	                0.0;
	edge = (cfg.location == MAK4_PANEL_LOCATION_BOTTOM ?
	                CGRectGetMaxY(surface.frame) :
	                CGRectGetMinY(surface.frame)) +
	       shift;
	mak4_panel_popup_set(window, edge, sp);
}
static BOOL
host_position_reveal_window(id self, size_t i, id win, SPT target,
                            double amount)
{
	HS *s = host_state(self);
	struct mak4_surface surface = mak4_panel_bg_surface(
		s->configuration, target.screen, (target.fullscreen != 0));
	CGRect frame =
		MSG1(CGRect, s->background, "baseFrameAtIndex:", size_t, i);
	if (!target.fullscreen)
		amount = 1.0;
	host_update_popup_edge(self, win, target, surface, amount);
	frame.origin.y += host_reveal_shift(host_popup_cfg(s, &target),
	                                    surface.thickness, amount);
	return !CGRectEqualToRect(mak4_frame(win), frame) ?
	               (MV2(win, "setFrame:display:", CGRect, frame, BOOL, NO),
	                YES) :
	               NO;
}
static void
host_reposition_remote_tray(id self, id window)
{
	HS *s = host_state(self);
	id view = host_view_in(self, NULL, window),
	   comp = host_composition_in(window), items;
	Class rv_cls = mak4_remote_surface_view_class();
	double right;
	unsigned long i, n;
	if (!view || !comp || !s->space_target_count ||
	    space_target(window).display != s->space_targets[0].display)
		return;
	right = MD(view, "trayRight");
	items = host_tray_layout(self);
	for (i = 0, n = mak4_count(items); i < n; i++) {
		id item = mak4_at(items, i), key = mak4_get(item, "key"),
		   child = key ? child_with_id(comp, key) : nil;
		if (child &&
		    MSG1(BOOL, child, "isKindOfClass:", id, (id)rv_cls))
			mak4_set_frame_if(child, dict_rect(item, right));
	}
}
static void
host_flush_deferred_input_regions(id self)
{
	HS *s = host_state(self);
	unsigned long i, n = mak4_count(s->windows);
	if (!s->input_regions_deferred)
		return;
	for (s->input_regions_deferred = NO, i = 0;
	     i < n && i < s->space_target_count; i++) {
		id w = mak4_at(s->windows, i), comp = host_composition_in(w);
		if (comp)
			set_window_input_region(w, mak4_frame(comp));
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
		id w = mak4_at(s->windows, i);
		uint8_t vis = mak4_visible(w) ? 1 : 0;
		CGRect f = vis ? mak4_frame(w) : CGRectZero;
		double pe = vis ? mak4_panel_popup_edge(w) : 0.0;
		double ps = vis ? mak4_panel_popup_spacing(w) : 0.0;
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
	HS *s = host_state(self);
	double started = now, display_time = 0, content_time = 0,
	       remote_time = 0;
	double *poses = host_copy_poses_at(self, started);
	double current = mak4_panel_bg_floatingness(), bg_end, commit_start;
	BOOL animating =
		anim_only ||
		mak4_panel_motion_active(s->floating_animation, started) != 0;
	BOOL active_only = !anim_only && s->move_measure;
	id key, order_in = anim_only ? nil : mak4_arr();
	id order_out = anim_only ? nil : mak4_arr();
	unsigned long i, nwin = mak4_count(s->windows),
			 nscr = mak4_count(s->screens);
	if (anim_only && (!poses || !nwin)) {
		free(poses);
		s->source_layouts_deferred = YES;
		return;
	}
	mak4_tx_begin();
	key = format_presentation_key(poses, s->space_target_count);
	if (anim_only || !s->presentation_key ||
	    !mak4_eq(s->presentation_key, key)) {
		if (!MSG2(BOOL, s->background,
		          "updatePoses:count:", const double *, poses, size_t,
		          s->space_target_count)) {
			if (anim_only) {
				free(poses);
				mak4_tx_commit();
				host_layout_panels_impl(
					self, CACurrentMediaTime(), NO);
				return;
			}
			if (!host_bg_update(s, poses,
			                    "layout background update")) {
				free(poses);
				mak4_panel_bg_set_floatingness(current);
				return mak4_tx_commit();
			}
		}
		mak4_assign(&s->presentation_key, key);
	}
	bg_end = CACurrentMediaTime();
	for (i = 0; i < nwin && i < nscr && i < s->space_target_count; i++) {
		id window = mak4_at(s->windows, i), comp, view, fb, ta;
		SPT target = s->space_targets[i];
		double reveal, t0, menu_end = 0;
		CGRect body, cbounds, ff;
		BOOL input_changed = NO, comp_changed, on_space;
		char target_key[48];
		pid_t owner;
		if (!target.screen || (anim_only && target.fullscreen))
			continue;
		on_space = HOST_CUR(s, &target);
		reveal = !target.fullscreen        ? 1.0 :
		         !on_space                 ? 0.0 :
		         i < s->panel_reveal_count ? s->panel_reveals[i] :
		                                     0.0;
		if (!target.fullscreen)
			set_reveal(s, i, 1.0);
		else if (!on_space)
			set_reveal(s, i, 0.0);
		if (active_only && !on_space) {
			if (target.fullscreen)
				host_apply_panel_visibility(
					self, window, &target, NO, 0.0, YES,
					order_in, order_out);
			continue;
		}
		mak4_panel_bg_set_floatingness(target.fullscreen ? 0.0 :
		                               poses             ? poses[i] :
		                                                   current);
		if (!anim_only)
			input_changed = host_position_reveal_window(
				self, i, window, target, reveal);
		if (!(comp = host_composition_in(window)))
			goto apply_vis;
		t0 = CACurrentMediaTime();
		body = MSG1(CGRect, s->background,
		            "panelFrameAtIndex:", size_t, i);
		if (CGRectIsEmpty(body)) {
			struct mak4_surface sf;
			CGRect bf;
			if (anim_only)
				continue;
			sf = mak4_panel_bg_surface(s->configuration,
			                           mak4_at(s->screens, i),
			                           (target.fullscreen != 0));
			bf = MSG1(CGRect, s->background,
			          "baseFrameAtIndex:", size_t, i);
			body = CGRectMake(sf.frame.origin.x - bf.origin.x,
			                  sf.frame.origin.y - bf.origin.y,
			                  sf.frame.size.width, sf.thickness);
		}
		comp_changed = !CGRectEqualToRect(mak4_frame(comp), body);
		if (comp_changed)
			mak4_setframe(comp, body);
		if (anim_only) {
			if (comp_changed)
				s->input_regions_deferred = YES;
			host_update_popup_edge(
				self, window, target,
				mak4_panel_bg_surface(
					s->configuration,
					mak4_at(s->screens, i),
					(target.fullscreen != 0)),
				reveal);
		} else if (input_changed || comp_changed ||
		           s->input_regions_deferred) {
			if (animating && !input_changed)
				s->input_regions_deferred = YES;
			else
				set_window_input_region(window, body);
		}
		if (!(view = host_view_in(self, NULL, window)))
			goto apply_vis;
		cbounds = mak4_bounds(comp);
		mak4_set_frame_if(view, cbounds);
		mak4_space_key(&target, target_key);
		owner = mak4_space_owner(&s->space_state, target_key);
		if ((ta = MID(view, "taskApplet"))) {
			MV1(ta, "setActivePID:", id, mak4_integer(owner));

			MV1(ta, "setTopEdge:", BOOL, (!s->config.bottom));
		}
		fb = host_fallback_in(window);
		MV1(view, "setMenuEnd:", CGFloat,
		    (mak4_host_menu_end_get(&s->host_state, owner, &menu_end) ?
		             menu_end :
		             (fb ? MD(fb, "menuEnd") : 0.0)));
		MV1(view, "setStatusWidth:", CGFloat,
		    (target.display == s->space_targets[0].display ?
		             host_status_total(self) :
		             0.0));
		MV(view, "layoutSubtreeIfNeeded");
		content_time += CACurrentMediaTime() - t0;
		t0 = CACurrentMediaTime();
		if (anim_only)
			host_reposition_remote_tray(self, window);
		else
			host_layout_remote_tray(self, window);
		host_layout_remote_menu(self, window, owner);
		remote_time += CACurrentMediaTime() - t0;
		if ((fb = host_fallback_in(window))) {
			ff = cbounds;
			ff.origin.x =
				MD(view, "menuStart") - MD(fb, "contentLeft");
			ff.size.width =
				fmax(0.0, (double)CGRectGetMaxX(cbounds) -
				                  ff.origin.x);
			mak4_set_frame_if(fb, ff);
		}
		if (anim_only)
			continue;
		t0 = CACurrentMediaTime();
		if ((!animating || !mak4_visible(window)) && on_space &&
		    isfinite(reveal) && reveal > 0.0)
			MV(MID(window, "contentView"), "displayIfNeeded");
		display_time += CACurrentMediaTime() - t0;
apply_vis:
		if (!anim_only)
			host_apply_panel_visibility(self, window, &target,
			                            on_space, reveal, YES,
			                            order_in, order_out);
	}
	free(poses);
	mak4_panel_bg_set_floatingness(current);
	commit_start = CACurrentMediaTime();
	mak4_tx_commit();
	if (anim_only) {
		s->source_layouts_deferred = YES;
		return;
	}
	if (mak4_count(order_in)) {
		unsigned long nin = mak4_count(order_in);
		for (i = 0; i < nin; i++)
			host_refresh_mat(mak4_at(order_in, i));
		for (MV(CLS("CATransaction"), "flush"), i = 0; i < nin; i++)
			MV(mak4_at(order_in, i), "orderFrontRegardless");
	} else if (!animating)
		MV(CLS("CATransaction"), "flush");
	for (i = 0; i < mak4_count(order_out); i++)
		host_order_out(self, mak4_at(order_out, i));
	if (!animating)
		s->input_regions_deferred = NO;
	{
		BOOL changed = host_layouts_changed(s, nwin),
		     has_ord = mak4_count(order_in) || mak4_count(order_out);
		if (animating && !has_ord)
			s->source_layouts_deferred = YES;
		else if (!active_only || changed ||
		         s->source_layouts_deferred || has_ord)
			host_post_source_layouts(self);
	}
	if (getenv("MAK4_PROFILE_PANEL"))
		fprintf(stderr,
		        "panel geometry: background %.3f content %.3f "
		        "remote %.3f display %.3f commit %.3f total %.3f ms\n",
		        (bg_end - started) * 1000.0, content_time * 1000.0,
		        remote_time * 1000.0, display_time * 1000.0,
		        (CACurrentMediaTime() - commit_start) * 1000.0,
		        (CACurrentMediaTime() - started) * 1000.0);
}

static void
host_layout_panels(id self, SEL cmd)
{
	(void)cmd;
	host_layout_panels_impl(self, CACurrentMediaTime(), NO);
}
static void
host_animate_panel(id self)
{
	HS *s = host_state(self);
	double started, prev, next, el;
	BOOL active;
	if (!s->running || mak4_overview_active(&s->overview))
		return;
	started = CACurrentMediaTime();
	prev = mak4_panel_bg_floatingness();
	next = mak4_panel_motion_value(s->floating_animation, started);
	active = mak4_panel_motion_active(s->floating_animation, started) != 0;
	mak4_panel_bg_set_floatingness(next);
	if (fabs(next - prev) > 1e-6 ||
	    (!active && s->input_regions_deferred)) {
		host_layout_panels_impl(self, started, active);
		s->animation_frames++;
		if ((el = CACurrentMediaTime() - started) > s->animation_max)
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
	key = mak4_u64(space);
	if (!(list = dget(s->space_coverage, key)) &&
	    (arr = mak4_space_coverage_windows(space)))
		dset(s->space_coverage, key, (list = mak4_ar((id)arr)));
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
	double reference = mak4_coverage_primary_height();
	BOOL covered = NO;
	unsigned long i, n = mak4_count(list);

	for (i = 0; i < n; i++) {
		id info = mak4_at(list, i);
		id window, owner;
		pid_t pid;
		BOOL watch = NO;
		BOOL covers = mak4_window_covers((CFDictionaryRef)info, region,
		                                 reference);

		if (windows && s->moves) {
			id layer = mak4_get_key(info, kCGWindowLayer);

			watch = layer && nsint(layer) == 0;
		}
		if (!covers && !watch)
			continue;
		owner = mak4_get_key(info, kCGWindowOwnerPID);
		pid = nsint(owner);
		if (owner && !host_coverage_eligible(s, pid))
			continue;
		if (watch && owner)
			mak4_window_moves_watch(s->moves, pid);
		if (!covers)
			continue;
		if (!windows)
			return YES;
		window = mak4_get_key(info, kCGWindowNumber);
		covered = YES;
		remember_window(windows,
		                MSG(uint32_t, window, "unsignedIntValue"));
	}
	return covered;
}

static BOOL
host_covered(HS *s, struct mak4_coverage_pass *pass, uint64_t space,
             CGRect region, struct touching_windows *windows)
{
	id list = host_windows_for_space(s, space);
	const struct mak4_coverage_result *result;
	BOOL covered;

	if (!list)
		return NO;
	if (!windows) {
		result = mak4_host_find_coverage(pass, space, region, list);
		if (result)
			return result->covered;
		return host_scan_windows(s, list, region, NULL);
	}
	covered = host_scan_windows(s, list, region, windows);
	mak4_host_record_coverage(pass, space, region, list, covered);
	return covered;
}

static BOOL
host_update_touching(id self, struct mak4_coverage_pass *pass)
{
	HS *s = host_state(self);
	BOOL need_dock = s->config.integrated && host_cfg_floating(s);
	BOOL need_op = s->config.coverage_needed;
	BOOL changed = NO;
	struct touching_windows windows = { 0 };
	size_t i;
	id regions;
	unsigned long nreg;
	if (!need_dock && !need_op) {
		mak4_window_events_watch(s->window_events, NULL, 0);
		return NO;
	}
	windows.ids = windows.local;
	windows.capacity = sizeof(windows.local) / sizeof(*windows.local);
	regions = s->background ? MID(s->background, "regions") : nil;
	nreg = mak4_count(regions);
	for (i = 0; i < s->space_target_count; i++) {
		SPT target = s->space_targets[i];
		CGRect region;
		BOOL touching;
		char key[48];
		if (target.fullscreen || !target.screen ||
		    (s->move_measure && !HOST_CUR(s, &target)))
			continue;
		region = i < nreg ?
		                 MRECT(mak4_at(regions, i), "rectValue") :
		                 mak4_panel_bg_coverage_region(
					 s->configuration, target.screen, NO);
		touching =
			host_covered(s, pass, target.space, region, &windows);
		if (!need_dock)
			continue;
		mak4_space_key(&target, key);
		if (mak4_docking_set(&s->docking, key, touching)) {
			changed = YES;
			if (mak4_docking_current(&s->docking, key))
				host_apply_docking(self, touching);
		}
	}
	if (!windows.failed)
		mak4_window_events_watch(s->window_events, windows.ids,
		                         windows.count);
	if (windows.ids != windows.local)
		free(windows.ids);
	return changed;
}

static BOOL
host_apply_appearance(HS *s, struct mak4_coverage_pass *pass, BOOL move_only)
{
	double previous = MD(s->background, "panelOpacity");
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
	  MSG5(void, s->background,
	       "applyAppearance:coverage:indices:covered:animate:", id,
	       s->configuration, id, nil, id, indices,
	       BOOL (^)(CGRect, uint64_t), covered, BOOL, animate);
	};

	/* Only current panels contribute to the visible coverage mask. */
	apply(s->current_panels, !s->appearance_switch);
	changed = s->appearance_switch || !s->cov_mask_valid ||
	          mask != s->cov_mask ||
	          fabs(MD(s->background, "panelOpacity") - previous) > 1e-6;
	s->cov_mask = mask;
	s->cov_mask_valid = YES;
	if (!move_only &&
	    mak4_count(s->current_panels) < mak4_count(s->windows)) {
		struct ns_range range = { 0, mak4_count(s->windows) };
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
	struct mak4_coverage_pass pass;
	BOOL move_only, coverage_ran, touch_changed = NO, opacity_changed = NO;
	pid_t front;
	(void)cmd;
	mak4_update_begin(&s->updates, MAK4_UPDATE_MEASURE, 0);
	if (!s->running || mak4_overview_active(&s->overview))
		return;
	move_only = s->move_measure;
	host_sync_moves(s, NO);
	if ((!move_only || !s->space_targets || !s->space_target_count) &&
	    host_targets_changed(s, NULL, NULL)) {
		host_build_windows_impl(self, NO, YES);
		move_only = NO;
	}
	host_adopt_desktop(self, NULL, host_current_desktop(self));
	pass.count = 0;
	coverage_ran = mak4_update_coverage(&s->updates) != 0;
	if (coverage_ran) {
		s->snapshots++;
		mak4_assign(&s->space_coverage, nil);
		touch_changed = host_update_touching(self, &pass);
	}
	mak4_panel_bg_set_floatingness(mak4_panel_motion_value(
		s->floating_animation, CACurrentMediaTime()));
	host_schedule_floating_frame(self);
	if (!move_only || !s->current_panels ||
	    s->panel_reveal_count != s->space_target_count ||
	    s->appearance_switch) {
		front = frontmost_pid();
		if (front > 0 &&
		    mak4_host_menu_end_has(&s->host_state, front) &&
		    !dget(s->menu_surfaces, mak4_integer(front)))
			mak4_dnc_post(STR("org.mak4.panel.menu-request"), nil,
			              nil);
		host_update_fallback(
			self, host_has_menu_surfaces(s, front) ? 0 : front);
		host_sync_current_panels(self, NO, front, host_finder_pid(s));
		sync_bottom_reveal_timer(self);
		host_sync_reveal_settle(self);
	}
	if (coverage_ran || s->appearance_switch)
		opacity_changed = host_apply_appearance(s, &pass, move_only);
	s->appearance_switch = NO;
	if (move_only && !touch_changed && !opacity_changed &&
	    !host_has_active_float_anim(s)) {
		s->move_measure = NO;
		return;
	}
	host_layout_panels(self, NULL);
	s->move_measure = NO;
	host_post_status_layout(self);
	host_schedule_floating_frame(self);
}

static void
host_schedule_floating_frame(id self)
{
	HS *s = host_state(self);
	if (mak4_panel_motion_active(s->floating_animation,
	                             CACurrentMediaTime()))
		return ensure_display_link(self, &s->floating_display_link,
		                           "floatingFrame:");
	pause_link(s->floating_display_link);
	if (s->running && !mak4_overview_active(&s->overview)) {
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
	BOOL fl = sel_isEqual(cmd, sel_registerName("floatingFrame:"));
	host_link_frame(
		self, link, fl ? "floatingFrame" : "bottomRevealFrame", ^{
		  fl ? host_animate_panel(self) :
		       host_step_bottom_reveal(self, CACurrentMediaTime());
		});
}
static void
host_seed_fronts(HS *s, SPT *targets, size_t count)
{
	__block struct mak4_space_state seeded = { 0 };
	id topology;
	size_t i, remaining = 0;

	/* The worker only needs unresolved Space IDs, never NSScreen objects.
	 */
	for (i = 0; i < count; i++) {
		char key[48];

		mak4_space_key(&targets[i], key);
		if (!mak4_space_front(&s->space_state, key))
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
		  mak4_space_seed_fronts(&seeded, topology, targets,
		                         remaining);
		},
		^(id owner) {
		  HS *os = host_state(owner);
		  if (os->running &&
		      mak4_space_merge_fronts(&os->space_state, &seeded))
			  host_schedule_measure(owner);
		},
		^{
		  free(targets);
		  CFRelease(topology);
		  mak4_space_clear(&seeded);
		});
}

static void
host_record_front(id self, BOOL seed)
{
	HS *s = host_state(self);
	pid_t pid = frontmost_pid(), finder;
	size_t count, i;
	SPT *targets;

	if (pid <= 0 && !seed)
		return;
	if (!s->space_topology)
		mak4_assign(&s->space_topology,
		            mak4_native_managed_displays());
	if (!s->space_topology)
		return;
	targets = mak4_space_copy_targets(s->space_topology, &count, !seed,
	                                  NULL);
	if (!targets)
		return;
	finder = host_finder_pid(s);
	if (s->moves && host_coverage_eligible(s, pid))
		mak4_window_moves_watch(s->moves, pid);
	for (i = 0; pid > 0 && i < count; i++) {
		char key[48];
		int on_space = 0;
		pid_t owner;

		if (!HOST_CUR(s, &targets[i]))
			continue;
		mak4_space_key(&targets[i], key);
		owner = mak4_space_window_owner(s->space_topology, &targets[i],
		                                pid, &on_space);
		if (on_space ||
		    (!owner && (pid == finder ||
		                !mak4_space_front(&s->space_state, key))))
			owner = pid;
		if (owner > 0)
			mak4_space_set_front(&s->space_state, key, owner);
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
	return (int)lround(mak4_panel_bg_surface(s->configuration,
	                                         target->screen,
	                                         (target->fullscreen != 0))
	                           .thickness);
}
static id
host_tray_layout(id self)
{
	HS *s = host_state(self);
	SPT target = { 0 };
	int thickness = host_tray_thickness(
		s, host_current_window(self, &target) ? &target : NULL);
	id groups, g, surf;
	size_t i;
	if (!s->tray_layout || thickness != s->tray_thickness) {
		s->tray_thickness = thickness;
		groups = mak4_arr();
		for (i = 0; i < s->host_state.status_count; i++) {
			id key = mak4_integer(s->host_state.statuses[i].pid);
			surf = dget(s->tray_surfaces, key);
			if (!mak4_count(surf))
				continue;
			g = mak4_dict();
			mak4_put(g, "pid", key);
			mak4_put(g, "surfaces", surf);
			mak4_add(groups, g);
		}
		if (s->running)
			mak4_tray_add_keyboard(groups, s->keyboard_active);
		mak4_assign(
			&s->tray_layout,
			mak4_tray_layout(groups, thickness, &s->tray_width));
	}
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
	int direct = mak4_length(port) ?
	                     mak4_status_host_command(s->tray_transport,
	                                              mak4_cstr(port), verb,
	                                              mak4_cstr(argument)) :
	                     -1;
	return direct >= 0 ? direct != 0 :
	                     mak4_remote_command(port, verb, argument) != 0;
}

static struct panel_popup_target
make_popup_target(int kind, uint64_t idv, id view)
{
	return (struct panel_popup_target){ kind, 0, idv, view };
}

static int
ts_close(double a, double b)
{
	return a > 0.0 && b > 0.0 && fabs(a - b) < 0.01;
}

static void
host_record_click(HS *s, double ts)
{
	id ev = ts > 0.0 ? nil : (NSApp ? MID(NSApp, "currentEvent") : nil);
	double t = ts > 0.0 ? ts : (ev ? MD(ev, "timestamp") : 0.0);
	if (t > 0.0)
		s->direct_click_ts = t;
}

static void
host_set_active_popup(HS *s, enum mak4_popup_surface kind, pid_t pid,
                      uint64_t idv, int has_id, id port)
{
	s->active_popup.kind = kind;
	s->active_popup.pid = pid;
	s->active_popup.id = idv;
	s->active_popup.has_id = has_id;
	mak4_assign_copy(&s->active_popup.port, port);
}

static void
host_clear_active_popup(HS *s)
{
	if (PS_REMOTE(s->active_popup.kind)) {
		s->last_popup_pid = s->active_popup.pid;
		s->last_popup_closed_at = mak4_uptime();
	}
	host_set_active_popup(s, MAK4_PS_NONE, 0, 0, 0, nil);
}

static void
host_clear_popup_replay(HS *s)
{
	mak4_assign(&s->popup_replay.window, nil);
	mak4_assign(&s->popup_replay.target_view, nil);
	memset(&s->popup_replay, 0, sizeof(s->popup_replay));
}
static void
host_dismiss_active_popup(id self)
{
	HS *s = host_state(self);
	enum mak4_popup_surface kind = s->active_popup.kind;
	pid_t pid = s->active_popup.pid;
	id port = s->active_popup.port ? (id)CFRetain(s->active_popup.port) :
	                                 nil,
	   tp;
	host_clear_popup_replay(s);
	if (kind != MAK4_PS_NONE)
		host_clear_active_popup(s);
	if (kind == MAK4_PS_MENU) {
		if (mak4_length((tp = mak4_length(port) ?
		                              port :
		                              host_surface_port(
						      s->menu_surfaces, pid))))
			mak4_remote_command(tp, "remote-close", STR(""));
	} else if (kind == MAK4_PS_TRAY) {
		if ((pid <= 0 || mak4_status_host_command_pid(
					 s->tray_transport, pid,
					 "remote-popup-close", "") < 0) &&
		    mak4_length((tp = mak4_length(port) ?
		                              port :
		                              host_surface_port(
						      s->tray_surfaces, pid))))
			host_send_status_command(
				self, tp, "remote-popup-close", STR(""));
	} else if (kind != MAK4_PS_NONE ||
	           mak4_popup_session_active(&s->popup_session))
		mak4_popup_session_cancel(&s->popup_session, 1);
	mak4_rel(port);
}

static void
host_teardown_popups(id self)
{
	HS *s = host_state(self);
	host_dismiss_active_popup(self);
	mak4_popup_session_teardown(&s->popup_session);
	mak4_assign(&s->session_menu, nil);
	host_clear_active_popup(s);
}
static void
host_prepare_popup_click(id self, enum mak4_popup_surface kind, pid_t pid)
{
	HS *s = host_state(self);
	enum mak4_popup_surface cur = s->active_popup.kind;
	host_record_click(s, 0.0);
	if (cur != MAK4_PS_NONE && !(PS_LOCAL(cur) && PS_LOCAL(kind)) &&
	    !(PS_REMOTE(cur) && cur == kind && pid > 0 &&
	      s->active_popup.pid == pid))
		host_dismiss_active_popup(self);
}
static void
host_send_view_click(id win, id view, CGPoint pt, unsigned long btn,
                     unsigned long mods, int send_up)
{
	typedef id (*mefn)(id, SEL, unsigned long, CGPoint, unsigned long,
	                   double, long, id, long, long, float);
	static const unsigned long t[2][3] = { { 1UL, 3UL, 25UL },
	                                       { 2UL, 4UL, 26UL } };
	static const char *const sel[2][3] = {
		{ "mouseDown:", "rightMouseDown:", "otherMouseDown:" },
		{ "mouseUp:", "rightMouseUp:", "otherMouseUp:" }
	};
	unsigned long bi = btn < 2UL ? btn : 2UL;
	CGPoint wpt =
		MSG1(CGPoint, win, "convertPointFromScreen:", CGPoint, pt);
	double now = mak4_uptime();
	long wn = mak4_winnum(win);
	SEL ms = sel_registerName(
		"mouseEventWithType:location:modifierFlags:timestamp:"
		"windowNumber:context:eventNumber:clickCount:pressure:");
	int ph;
	for (ph = 0; ph <= (send_up != 0); ph++) {
		id ev = ((mefn)objc_msgSend)(CLS("NSEvent"), ms, t[ph][bi],
		                             wpt, mods, now, wn, nil,
		                             (long)btn, 1L, ph ? 0.0f : 1.0f);
		if (ev)
			MV1(view, sel[ph][bi], id, ev);
	}
}
static id
host_target_view(id hit, id comp, int *kind_out)
{
	Class cs[3] = { mak4_task_button_class(),
	                mak4_remote_surface_view_class(),
	                mak4_ax_menu_view_class() };
	id v;
	int k;
	for (v = hit; v && v != comp; v = MID(v, "superview"))
		for (k = 0; k < 3; k++)
			if (cs[k] &&
			    MSG1(BOOL, v, "isKindOfClass:", id, (id)cs[k])) {
				*kind_out = k;
				return v;
			}
	return nil;
}
static void
host_exec_view_click(id owner, id win, id view, int kind, CGPoint pt,
                     unsigned long btn, unsigned long mods, double ts,
                     int open_local)
{
	if (kind == 0) {
		if (!MB(view, "isEnabled"))
			return;
		if (open_local && IS_CTX_CLICK(btn, mods))
			host_open_local_popup(owner, MAK4_PS_APP,
			                      (uint64_t)(uintptr_t)view, view,
			                      ts);
		else if (btn == 0UL)
			mak4_task_button_activate(view, mods);
	} else if (kind == 1) {
		if (open_local && mak4_remote_view_is_local_keyboard(view)) {
			if (btn == 0UL)
				host_open_local_popup(
					owner, MAK4_PS_TRAY_LOCAL,
					(uint64_t)ML(view, "sourceWindow"),
					view, ts);
		} else
			host_send_view_click(win, view, pt, btn, mods, 1);
	} else if (kind == 2 && btn == 0UL)
		host_send_view_click(win, view, pt, 0UL, mods, 0);
}
static id
host_panel_hit(HS *s, CGPoint pt, id *win_out, id *comp_out)
{
	unsigned long i, n = mak4_count(s->windows);
	for (i = 0; i < n; i++) {
		id w = mak4_at(s->windows, i), comp, cv, sup;
		SPT target;
		CGPoint wpt, hpt;
		if (!mak4_visible(w) ||
		    ((target = space_target(w)).space &&
		     !(s->current_panels ?
		               MSG1(BOOL, s->current_panels,
		                    "containsIndex:", unsigned long, i) :
		               HOST_CUR(s, &target))) ||
		    !CGRectContainsPoint(mak4_frame(w), pt) ||
		    ((comp = host_composition_in(w)) &&
		     !CGRectContainsPoint(view_screen_rect(w, comp), pt)))
			continue;
		wpt = MSG1(CGPoint, w, "convertPointFromScreen:", CGPoint, pt);
		cv = MID(w, "contentView"),
		sup = cv ? MID(cv, "superview") : nil;
		hpt = sup ? MSG2(CGPoint, sup,
		                 "convertPoint:fromView:", CGPoint, wpt, id,
		                 nil) :
		            wpt;
		return *win_out = w, *comp_out = comp,
		       cv ? MSG1(id, cv, "hitTest:", CGPoint, hpt) : nil;
	}
	return nil;
}
static void
host_handle_popup_click(id self, id dict, pid_t pid)
{
	HS *s = host_state(self);
	id xo = mak4_get(dict, "x"), yo = mak4_get(dict, "y"),
	   bo = mak4_get(dict, "btn"), mo = mak4_get(dict, "mods"),
	   to = mak4_get(dict, "ts"), fo = mak4_get(dict, "from");
	CGPoint pt;
	unsigned long btn, mods;
	double ts, now = mak4_uptime();
	int aok = s->active_popup.pid == pid &&
	          PS_REMOTE(s->active_popup.kind),
	    from_menu;
	if (!s->running || mak4_overview_active(&s->overview) ||
	    mak4_popup_session_active(&s->popup_session) ||
	    !mak4_kind(xo, "NSNumber") || !mak4_kind(yo, "NSNumber") ||
	    (!aok && !(s->last_popup_pid == pid &&
	               now - s->last_popup_closed_at < 1.0)))
		return;
	if (aok)
		host_clear_active_popup(s);
	pt = CGPointMake(mak4_double(xo), mak4_double(yo));
	btn = mak4_kind(bo, "NSNumber") ? (unsigned long)mak4_u64v(bo) : 0UL;
	mods = mak4_kind(mo, "NSNumber") ? (unsigned long)mak4_u64v(mo) : 0UL;
	ts = mak4_kind(to, "NSNumber") ? mak4_double(to) : 0.0;
	if (!isfinite(pt.x) || !isfinite(pt.y) ||
	    (ts > 0.0 && (now - ts > 1.0 || ts_close(ts, s->direct_click_ts) ||
	                  ts_close(ts, s->fwd_click_ts))))
		return;
	if (ts > 0.0)
		s->fwd_click_ts = ts;
	from_menu = mak4_kind(fo, "NSString") && mak4_eqs(fo, "menu");
	host_main_async(s->weak_self, "popupClick", ^(id owner) {
	  HS *os = host_state(owner);
	  id w = nil, comp = nil, hit, v;
	  int k = -1;
	  if (!os->running || mak4_overview_active(&os->overview) ||
	      mak4_popup_session_active(&os->popup_session) ||
	      ts_close(ts, os->direct_click_ts) ||
	      !(hit = host_panel_hit(os, pt, &w, &comp)) ||
	      !(v = host_target_view(hit, comp, &k)))
		  return;
	  if ((k == 1 && !from_menu &&
	       !mak4_remote_view_is_local_keyboard(v) &&
	       MSG(pid_t, v, "owner") == pid) ||
	      (k == 2 && from_menu && MSG(pid_t, v, "owner") == pid))
		  return;
	  host_exec_view_click(owner, w, v, k, pt, btn, mods, ts, 1);
	});
}
static void
host_handle_popup_state(id self, id obj, pid_t verified_pid)
{
	HS *s = host_state(self);
	id dict = mak4_kind(obj, "NSDictionary") ? obj :
	                                           mak4_remote_decode(obj),
	   po, ko, oo, io, pto;
	enum mak4_popup_surface kind;
	pid_t pid;
	int has_id;
	if (!mak4_kind(dict, "NSDictionary") ||
	    !mak4_kind((po = mak4_get(dict, "pid")), "NSNumber") ||
	    !mak4_kind((ko = mak4_get(dict, "kind")), "NSString") ||
	    (pid = (pid_t)nsint(po)) <= 0 ||
	    (verified_pid > 0 && pid != verified_pid))
		return;
	if (mak4_eqs(ko, "click"))
		return host_handle_popup_click(self, dict, pid);
	if (!mak4_kind((oo = mak4_get(dict, "open")), "NSNumber") ||
	    (kind = mak4_eqs(ko, "menu") ? MAK4_PS_MENU :
	            mak4_eqs(ko, "tray") ? MAK4_PS_TRAY :
	                                   MAK4_PS_NONE) == MAK4_PS_NONE)
		return;
	io = mak4_get(dict, "id");
	has_id = mak4_kind(io, "NSNumber") != 0;
	pto = mak4_kind(mak4_get(dict, "port"), "NSString") ?
	              mak4_get(dict, "port") :
	              nil;
	if (nsint(oo)) {
		if (s->active_popup.kind != MAK4_PS_NONE &&
		    !(s->active_popup.kind == kind &&
		      s->active_popup.pid == pid))
			host_dismiss_active_popup(self);
		host_set_active_popup(s, kind, pid, has_id ? mak4_u64v(io) : 0,
		                      has_id, pto);
	} else if (s->active_popup.kind == kind &&
	           s->active_popup.pid == pid &&
	           (!s->active_popup.has_id || !has_id ||
	            s->active_popup.id == mak4_u64v(io) ||
	            (kind == MAK4_PS_MENU && !mak4_u64v(io))))
		host_clear_active_popup(s);
}
static BOOL
host_owns_popup_view(HS *s, int kind, id view)
{
	unsigned long i, n = mak4_count(s->windows);
	if (!view || (kind == MAK4_PS_TRAY_LOCAL &&
	              (!MSG1(BOOL, view, "isKindOfClass:", id,
	                     (id)mak4_remote_surface_view_class()) ||
	               !mak4_remote_view_is_local_keyboard(view))))
		return NO;
	for (i = 0; i < n; i++) {
		id w = mak4_at(s->windows, i), p, list = nil;
		if (!mak4_visible(w))
			continue;
		if (kind == MAK4_PS_APP)
			p = host_view_in(nil, NULL, w),
			p = p ? MID(p, "taskApplet") : nil,
			list = p ? MID(p, "taskButtons") : nil;
		else if (kind == MAK4_PS_TRAY_LOCAL)
			p = host_composition_in(w),
			list = p ? MID(p, "subviews") : nil;
		if (IDX_OF(list, view) != (unsigned long)LONG_MAX)
			return YES;
	}
	return NO;
}

static void
host_set_popup_replay(HS *s, id win, id view, int kind, CGPoint pt,
                      unsigned long btn, unsigned long mods)
{
	host_clear_popup_replay(s);
	s->popup_replay = (struct panel_popup_replay){ 1,  kind, nil, nil,
	                                               pt, btn,  mods };
	mak4_assign(&s->popup_replay.window, win);
	mak4_assign(&s->popup_replay.target_view, view);
}
static void
host_dispatch_popup_replay(id self)
{
	HS *s = host_state(self);
	struct panel_popup_replay r;
	MW *w;
	if (!s->popup_replay.pending)
		return;
	r = s->popup_replay;
	memset(&s->popup_replay, 0, sizeof(s->popup_replay));
	w = mak4_weak_retain(s->weak_self);
	dispatch_async(dispatch_get_main_queue(), ^{
	  host_weak_try_rel(w, "popupReplay", ^(id owner) {
	    HS *os = host_state(owner);
	    if (os->running && !mak4_overview_active(&os->overview) &&
		!mak4_popup_session_active(&os->popup_session) && r.window &&
		r.target_view && MID(r.target_view, "window") == r.window &&
		mak4_visible(r.window))
		    host_exec_view_click(owner, r.window, r.target_view,
				         r.kind, r.screen_pt, r.btn, r.mods,
				         0.0, 0);
	  });
	  mak4_rel(r.window), mak4_rel(r.target_view);
	});
}
static void
host_popup_present(const void *target, void *ctx)
{
	HS *s = host_state((id)ctx);
	const struct panel_popup_target *t = target;
	id view = t ? t->view : nil;
	if (!s->running || mak4_overview_active(&s->overview) || !view ||
	    !host_owns_popup_view(s, t->kind, view))
		return;
	CFRetain(view);
	mak4_try_log("panel popup present", ^{
	  struct mak4_popup_anchor a = { 0 };
	  id m = t->kind == MAK4_PS_APP ?
		         mak4_task_button_popup(view, NULL) :
		 t->kind == MAK4_PS_TRAY_LOCAL ?
		         mak4_remote_view_keyboard_popup(view, NULL) :
		         nil;
	  id win = MID(view, "window");
	  if (m && win &&
	      mak4_popup_view_anchor(view, mak4_panel_popup_edge(win),
		                     mak4_panel_popup_spacing(win), &a))
		  mak4_assign(&s->session_menu, m),
			  mak4_popup_menu_present_anchored(m, &a);
	});
	mak4_assign(&s->session_menu, nil);
	CFRelease(view);
}

static id
host_popup_active_menu(const void *t, void *ctx)
{
	(void)t;
	return host_state((id)ctx)->session_menu;
}

static int
host_popup_owns_menu(id menu, void *ctx)
{
	id sm = host_state((id)ctx)->session_menu;
	for (; menu && sm; menu = MID(menu, "supermenu"))
		if (menu == sm)
			return 1;
	return 0;
}
static void
host_popup_on_state(int open, const void *target, void *ctx)
{
	HS *s = host_state((id)ctx);
	const struct panel_popup_target *t = target;
	if (!t)
		return;
	if (open)
		host_set_active_popup(s, (enum mak4_popup_surface)t->kind,
		                      getpid(), t->id, 1, nil);
	else if ((s->last_closed_target = *t,
	          !mak4_popup_session_active(&s->popup_session) &&
	                  s->active_popup.kind ==
	                          (enum mak4_popup_surface)t->kind &&
	                  s->active_popup.pid == getpid() &&
	                  s->active_popup.id == t->id))
		host_clear_active_popup(s);
}
static int
host_popup_hit_panel(CGPoint pt, int down, unsigned long btn, double ts,
                     void *next_out, void *ctx)
{
	HS *s = host_state((id)ctx);
	const struct panel_popup_target *cur =
		mak4_popup_session_current(&s->popup_session);
	struct panel_popup_target *nx = next_out;
	id w = nil, comp = nil, hit, v;
	double opened_at;
	unsigned long mods;
	int k = -1, sk;
	if (down != 1)
		return MAK4_POPUP_HIT_PASS;
	opened_at = mak4_popup_session_opened_at(&s->popup_session);
	if (ts > 0.0 && opened_at > 0.0 && ts < opened_at &&
	    opened_at - ts < 2.0)
		return MAK4_POPUP_HIT_CONSUME;
	mods = MSG(unsigned long, CLS("NSEvent"), "modifierFlags");
	if (!(hit = host_panel_hit(s, pt, &w, &comp)) && !w)
		return MAK4_POPUP_HIT_PASS;
	if (!(v = host_target_view(hit, comp, &k))) {
		host_clear_popup_replay(s);
		return MAK4_POPUP_HIT_CANCEL;
	}
	if (k == 2 || (k == 0 && !IS_CTX_CLICK(btn, mods)) ||
	    (k == 1 && !mak4_remote_view_is_local_keyboard(v))) {
		(k == 1 || btn == 0UL ?
		         host_set_popup_replay(s, w, v, k, pt, btn, mods) :
		         host_clear_popup_replay(s));
		return MAK4_POPUP_HIT_CANCEL;
	}
	host_clear_popup_replay(s);
	sk = k == 0 ? MAK4_PS_APP : MAK4_PS_TRAY_LOCAL;
	if ((cur && cur->kind == sk && cur->view == v) ||
	    (k == 0 ? !MB(v, "isEnabled") : btn != 0UL))
		return MAK4_POPUP_HIT_CANCEL;
	*nx = make_popup_target(sk,
	                        k == 0 ? (uint64_t)(uintptr_t)v :
	                                 (uint64_t)ML(v, "sourceWindow"),
	                        v);
	return MAK4_POPUP_HIT_SWITCH;
}
static const struct mak4_popup_session_ops host_popup_ops = {
	host_popup_present,
	host_popup_active_menu,
	host_popup_hit_panel,
	NULL,
	host_popup_on_state,
	host_popup_owns_menu,
	NULL
};
static BOOL
host_open_local_popup(id self, enum mak4_popup_surface kind, uint64_t idv,
                      id view, double ev_ts)
{
	HS *s = host_state(self);
	struct panel_popup_target t;
	double closed_at;
	if (!s->running || mak4_overview_active(&s->overview) || !view)
		return NO;
	host_record_click(s, ev_ts);
	t = make_popup_target((int)kind, idv, view);
	closed_at = mak4_popup_session_closed_at(&s->popup_session);
	if (!mak4_popup_session_active(&s->popup_session) && ev_ts > 0.0 &&
	    closed_at > 0.0 && ev_ts <= closed_at && closed_at - ev_ts < 2.0 &&
	    s->last_closed_target.kind == t.kind &&
	    s->last_closed_target.view == t.view &&
	    s->last_closed_target.id == t.id)
		return NO;
	host_prepare_popup_click(self, kind, getpid());
	host_clear_popup_replay(s);
	CFRetain(self);
	mak4_popup_session_open(&s->popup_session, &t);
	host_dispatch_popup_replay(self);
	CFRelease(self);
	return YES;
}
static BOOL
host_apply_menu_end(id self, double end, pid_t pid, id surfaces,
                    BOOL update_menus)
{
	HS *s = host_state(self);
	id key = mak4_integer(pid);
	if (end < 0) {
		BOOL changed =
			mak4_host_menu_end_erase(&s->host_state, pid) != 0;
		ddel(s->menu_surfaces, key);
		host_release_idle_owner(self, pid);
		return changed;
	}
	if (update_menus)
		dset(s->menu_surfaces, key, surfaces);
	host_watch_owner(self, pid);
	return mak4_host_menu_end_set(&s->host_state, pid, end) != 0;
}

static void
host_refresh_fade(id self, HS *s)
{
	if (mak4_fade_sources_update(s->fade_sources, s->tray_surfaces))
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
	                               mak4_integer(pid)));
}
static void
host_remote_changed(id self, SEL cmd, id message, id kind)
{
	HS *s = host_state(self);
	id data = mak4_remote_decode(message), pid_obj, surfaces, end_obj;
	pid_t pid;
	if ((void)cmd, !mak4_kind(data, "NSDictionary"))
		return;
	pid_obj = mak4_get(data, "pid");
	surfaces = mak4_get(data, "surfaces");
	if (!mak4_kind(pid_obj, "NSNumber") ||
	    !mak4_kind(surfaces, "NSArray") || (pid = nsint(pid_obj)) <= 0)
		return;
	if (mak4_eqs(kind, "tray")) {
		if (!s->receiving_status_capability &&
		    mak4_status_host_has_pid(s->tray_transport, pid))
			return;
		if (s->coordinates_status) {
			id wanted = MC("NSMutableSet", "set"),
			   pkey = mak4_integer(pid), pixels;
			CFArrayRef retired;
			unsigned long i, n = mak4_count(surfaces);
			BOOL hosted = dget(s->tray_surfaces, pkey) != nil ||
			              mak4_status_host_has_pid(
					      s->tray_transport, pid);
			dset(s->tray_surfaces, pkey, surfaces);
			host_watch_owner(self, pid);
			host_refresh_fade(self, s);
			mak4_assign(&s->tray_layout, nil);
			for (i = 0; i < n; i++) {
				id item = mak4_at(surfaces, i), port, win;
				if (!mak4_kind(item, "NSDictionary"))
					continue;
				if (mak4_kind((port = mak4_get(item, "port")),
				              "NSString"))
					MV1(s->source_layouts,
					    "forgetPort:", id, port);
				if (mak4_flag(mak4_get(item, "raster")) &&
				    (win = mak4_get(item, "window")))
					mak4_add(wanted, win);
			}
			pixels = dget(s->tray_pixels, pkey);
			if ((retired = mak4_retired_set_keys(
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
	} else if (mak4_eqs(kind, "menu") &&
	           mak4_kind((end_obj = mak4_get(data, "end")), "NSNumber"))
		host_apply_menu_end(self, mak4_double(end_obj), pid, surfaces,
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
	id list = dget(s->menu_surfaces, mak4_integer(pid)), selected = nil,
	   comp, remote, titles, view, port, titles_arr;
	Class rv_cls = mak4_remote_surface_view_class();
	unsigned long i, n = mak4_count(list);
	mak4_space_key(&target, target_key);
	for (i = 0; i < n && !selected; i++)
		if (mak4_eq_cstr(mak4_get(mak4_at(list, i), "target"),
		                 target_key))
			selected = mak4_at(list, i);
	if (!selected)
		selected = first_obj(list);
	comp = host_composition_in(window);
	remote = child_with_id(comp, STR("remote-menu"));
	titles = host_fallback_in(window);
	view = host_view_in(self, NULL, window);
	if (!view || !MB(view, "contentFits") || !selected) {
		if (remote)
			MV(remote, "removeFromSuperview");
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
		titles = host_ensure_fallback_in(self, window);
	else if (!MID(titles, "superview"))
		MV1(comp, "addSubview:", id, titles);
	if (!remote) {
		remote = new_obj(rv_cls);
		MV1(remote, "setIdentifier:", id, STR("remote-menu"));
		MV1(comp, "addSubview:", id, remote);
		CFRelease(remote);
	}
	MV1(remote, "setOwner:", pid_t, pid);
	port = mak4_get(selected, "port");
	MV1(remote, "setPort:", id,
	    (mak4_kind(port, "NSString") ? port : nil));
	MV1(remote, "setSourceWindow:", long,
	    mak4_int(mak4_get(selected, "window")));
	mak4_setframe(
		remote,
		CGRectMake(MD(view, "menuStart") -
		                   mak4_double(mak4_get(selected, "inset")),
		           0, mak4_double(mak4_get(selected, "width")),
		           mak4_double(mak4_get(selected, "height"))));
	titles_arr = mak4_get(selected, "titles");
	if (titles) {
		MSG5(void, titles,
		     "showOwnerTitles:port:window:open:offset:", id,
		     mak4_kind(titles_arr, "NSArray") ? titles_arr :
		                                        MC("NSArray", "array"),
		     id, MID(remote, "port"), long, ML(remote, "sourceWindow"),
		     long, mak4_int(mak4_get(selected, "open")), CGFloat,
		     MSG(CGFloat, titles, "contentLeft") -
		             mak4_double(mak4_get(selected, "inset")));
		MV1(titles, "setOwner:", pid_t, pid);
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
	CGRect vb = view ? mak4_bounds(view) : CGRectZero;
	MW *w = s->weak_self;
	Class rv_cls = mak4_remote_surface_view_class();
	unsigned long i, n;
	if (!view || !comp ||
	    !mak4_panel_tray_changed(comp, items,
	                             CGRectMake(right, 0, CGRectGetWidth(vb),
	                                        CGRectGetHeight(vb)),
	                             color))
		return;
	for (wanted = MC("NSMutableSet", "set"), i = 0, n = mak4_count(items);
	     i < n; i++) {
		id item = mak4_at(items, i), key = mak4_get(item, "key"),
		   win_key = mak4_get(item, "window");
		id pdict = dget(s->tray_pixels,
		                mak4_integer(nsint(mak4_get(item, "pid")))),
		   pix = dget(pdict, win_key);
		id remote = mak4_panel_child(comp, key, ^id {
		  return mak4_ar(new_obj(rv_cls));
		});
		id ap;
		mak4_add(wanted, key);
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
			host_bind_popup_prepare(remote, w, MAK4_PS_TRAY);
		if (!MID(remote, "popupOpen"))
			host_bind_popup_open(remote, w, MAK4_PS_TRAY_LOCAL);
		if (ap && pix)
			ddel(pdict, win_key);
		mak4_setframe(remote, dict_rect(item, right));
		if (ap) {
			MV1(remote, "setTopEdge:", BOOL, (!s->config.bottom));
			MV1(remote, "setAppletColor:", id, color);
			MV(remote, "drawApplet");
		}
	}
	mak4_panel_remove_children(comp, wanted);
}
static void
host_post_source_layouts(id self)
{
	HS *s = host_state(self);
	id layouts = mak4_dict(), tray_ports = MC("NSMutableSet", "set"),
	   hidden_scale = nil;
	id groups[2] = { s->tray_surfaces, s->menu_surfaces };
	size_t gi;
	unsigned long wi, nwin;
	__block BOOL ok = YES;
	s->source_layouts_deferred = NO;
	for (gi = 0; gi < 2; gi++) {
		id keys = groups[gi] ? MID(groups[gi], "allKeys") : nil;
		unsigned long ki, nk = mak4_count(keys), ii, ni;
		for (ki = 0; ki < nk; ki++) {
			id list = dget(groups[gi], mak4_at(keys, ki));
			for (ii = 0, ni = mak4_count(list); ii < ni; ii++) {
				id port = mak4_get(mak4_at(list, ii), "port");
				if (!mak4_kind(port, "NSString") ||
				    !mak4_length(port))
					continue;
				if (!dget(layouts, port))
					dset(layouts, port, mak4_arr());
				if (gi == 0)
					mak4_add(tray_ports, port);
			}
		}
	}
	if (s->running && !mak4_overview_active(&s->overview)) {
		for (wi = 0, nwin = mak4_count(s->windows); wi < nwin && ok;
		     wi++) {
			id window = mak4_at(s->windows, wi);
			SPT target;
			__block id scale = nil, spacing = nil, popup = nil;
			if (!mak4_visible(window))
				continue;
			target = space_target(window);
			if (target.space &&
			    !(s->current_panels ? MSG1(BOOL, s->current_panels,
			                               "containsIndex:",
			                               unsigned long, wi) :
			                          HOST_CUR(s, &target)))
				continue;
			host_foreach_win_rv(window, ^(id child) {
			  id cid, rport, plist, cell;
			  BOOL is_tray;
			  if (!ok)
				  return;
			  cid = MID(child, "identifier");
			  is_tray = PREFIX(cid, "tray/");
			  rport = MID(child, "port");
			  plist = dget(layouts, rport);
			  if (!(is_tray || mak4_eqs(cid, "remote-menu")) ||
			      !mak4_length(rport) || !plist ||
			      MB(child, "isHidden"))
				  return;
			  if (!scale) {
				  CGFloat edge = mak4_panel_popup_edge(window);
				  scale = mak4_number(
					  MD(window, "backingScaleFactor"));
				  spacing = mak4_number(
					  mak4_panel_popup_spacing(window));
				  popup = isfinite(edge) ? mak4_number(edge) :
					                   nil;
			  }
			  cell = (MB(child, "raster") ||
				  MB(child, "interactive")) &&
				                 is_tray ?
				         MSG1(id, CLS("NSValue"),
				              "valueWithSize:", CGSize,
				              mak4_bounds(child).size) :
				         nil;
			  if (!append_placement(
				      plist,
				      mak4_integer(ML(child, "sourceWindow")),
				      view_screen_rect(window, child), scale,
				      spacing, popup, cell, 1,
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
		unsigned long ti, nt = mak4_count(tlayout);
		for (ti = 0; ti < nt; ti++) {
			id item = mak4_at(tlayout, ti),
			   port = mak4_get(item, "port");
			id plist = dget(layouts, port),
			   win = mak4_get(item, "window");
			if (!mak4_flag(mak4_get(item, "raster")) ||
			    !mak4_kind(port, "NSString") || !plist ||
			    mak4_layout_has_window((CFArrayRef)plist,
			                           (CFTypeRef)win))
				continue;
			if (!hidden_scale) {
				id src = mak4_count(s->windows) ?
				                 first_obj(s->windows) :
				                 MC("NSScreen", "mainScreen");
				hidden_scale = mak4_number(
					src ? MD(src, "backingScaleFactor") :
					      1.0);
			}
			if (!append_placement(
				    plist, win, CGRectZero, hidden_scale, nil,
				    nil,
				    MSG1(id, CLS("NSValue"), "valueWithSize:",
				         CGSize, dict_rect(item, 0.0).size),
				    0, mak4_panel_tray_applet(item) != nil))
				return;
		}
	}
	MV2(s->source_layouts, "publish:sender:", id, layouts, BOOL(^)(id, id),
	    ^BOOL(id port, id frames) {
	      id payload;
	      if (host_send_status_command(self, port, "remote-layout",
		                           mak4_remote_encode(frames)))
		      return YES;
	      if (mak4_status_host_has(s->tray_transport, mak4_cstr(port)) ||
		  !mak4_has(tray_ports, port))
		      return NO;
	      payload = mak4_dict();
	      mak4_put(payload, "port", port);
	      mak4_put(payload, "frames", frames);
	      mak4_dnc_post(
		      mak4_remote_channel("org.mak4.panel.source-layout"),
		      mak4_remote_encode(payload), nil);
	      return YES;
	    });
}
static void
host_post_status_layout(id self)
{
	HS *s = host_state(self);
	struct mak4_host_state *state = &s->host_state;
	struct mak4_status_layout layout;
	SPT target = { 0 };
	id window;
	size_t i;

	if (!s->coordinates_status || !state->status_count ||
	    !(window = host_current_window(self, &target)))
		return;
	layout.parent = target.parent;
	layout.thickness = host_tray_thickness(s, &target);
	layout.visible = !!mak4_visible(window);
	layout.overview = !!mak4_overview_active(&s->overview);
	for (i = 0; i < state->status_count; i++) {
		pid_t pid = state->statuses[i].pid;
		char msg[160];
		int direct;

		if (!mak4_host_status_message(&state->statuses[i], layout, msg,
		                              sizeof(msg)))
			continue;
		direct = mak4_status_host_command_pid(
			s->tray_transport, pid, "remote-status-layout", msg);
		if (direct < 0 &&
		    !host_send_status_command(
			    self, host_surface_port(s->tray_surfaces, pid),
			    "remote-status-layout", STR(msg)))
			mak4_dnc_post(STR("org.mak4.panel.status-layout"),
			              STR(msg), nil);
		/* Zero means the direct send failed and needs a retry. */
		if (direct != 0)
			mak4_host_status_mark_sent(state, i, pid, layout);
	}
}

static id
host_status_state(id self)
{
	char buf[PATH_MAX];
	mak4_host_status_state_dir_for(
		host_state(self)->menubar_only ? "menu-bar-host" : "panel",
		buf, sizeof(buf));
	return STR(buf);
}

static void
host_stop_owner_watch(HS *s, id key)
{
	id w = dget(s->owner_exits, key);
	if (w)
		mak4_owner_watch_stop(nsptr(w));
	ddel(s->owner_exits, key);
}
static void
host_owner_exited(id self, pid_t pid)
{
	HS *s = host_state(self);
	char path[PATH_MAX], msg[32];
	id key = mak4_integer(pid), mstr;
	if (pid == s->finder_pid)
		s->finder_pid_valid = NO;
	if (s->active_popup.pid == pid && PS_REMOTE(s->active_popup.kind))
		host_clear_active_popup(s);
	host_stop_owner_watch(s, key);
	mak4_window_moves_forget(s->moves, pid);
	mak4_space_forget_pid(&s->space_state, pid);
	snprintf(msg, sizeof(msg), "%d -1", pid);
	mstr = STR(msg);
	host_menu_changed(self, mstr);
	ddel(s->status_rebinds, key);
	mak4_status_host_forget(s->tray_transport, pid);
	snprintf(path, sizeof(path), "%s/status.pids",
	         mak4_fsrep(host_status_state(self)));
	mak4_status_record_forget(path, pid);
	host_status_changed(self, mstr);
	host_schedule_frame_refresh(self);
}
static void
host_watch_owner(id self, pid_t pid)
{
	HS *s = host_state(self);
	id key = mak4_integer(pid);
	struct mak4_owner_watch *prev = nsptr(dget(s->owner_exits, key)), *w;
	MW *wk = s->weak_self;
	w = mak4_owner_watch_update(
		prev, pid, ^(const struct mak4_owner_watch *tok) {
		  host_weak_run(wk, ^(id owner) {
		    if (nsptr(dget(host_state(owner)->owner_exits,
			           mak4_integer(pid))) == tok)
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
	id key = mak4_integer(pid);
	if (!mak4_host_menu_end_has(&s->host_state, pid) &&
	    !dget(s->menu_surfaces, key) && !dget(s->tray_surfaces, key) &&
	    !dget(s->tray_pixels, key) &&
	    !mak4_host_status_has(&s->host_state, pid))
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
	if (mak4_count(parts) != 2)
		return;
	pid = (pid_t)nsint(mak4_at(parts, 0));
	width = mak4_double(mak4_at(parts, 1));
	if (pid <= 0 || !isfinite(width) ||
	    (!s->receiving_status_capability &&
	     mak4_status_host_has_pid(s->tray_transport, pid)))
		return;
	mak4_assign(&s->tray_layout, nil);
	if (width < 0) {
		id key = mak4_integer(pid);
		ddel(s->status_rebinds, key);
		mak4_host_status_remove(&s->host_state, pid);
		ddel(s->tray_surfaces, key);
		ddel(s->tray_pixels, key);
		host_refresh_fade(self, s);
		host_release_idle_owner(self, pid);
	} else {
		mak4_host_status_register(&s->host_state, pid);
		host_watch_owner(self, pid);
	}
	host_dirty_measure(self);
}
static void
host_update_fallback(id self, pid_t pid)
{
	HS *s = host_state(self);
	unsigned long token, i, n;
	if (pid == s->fallback_pid)
		return;
	STOP_PTR(mak4_menu_query_stop, s->fallback_query);
	mak4_assign(&s->fallback_items, nil);
	s->fallback_pid = pid;
	token = ++s->fallback_token;
	for (i = 0, n = mak4_count(s->windows); i < n; i++) {
		id fb = host_fallback_in(mak4_at(s->windows, i));
		if (fb && !MB(fb, "showsOwner"))
			MV(fb, "clear");
	}
	if (!pid || pid == getpid())
		return;
	host_main_async(s->weak_self, "updateFallback", ^(id owner) {
	  HS *os = host_state(owner);
	  MW *w2 = os->weak_self;
	  if (os->fallback_token != token || host_has_menu_surfaces(os, pid))
		  return;
	  os->fallback_query = mak4_menu_query_start(
		  pid, mak4_panel_host_ax_copy, ^(CFArrayRef items) {
		    host_weak_try(w2, "fallback query", ^(id host) {
		      HS *hs = host_state(host);
		      unsigned long j, nw;
		      if (hs->fallback_token != token ||
			  host_has_menu_surfaces(hs, pid))
			      return;
		      mak4_assign(&hs->fallback_items, (id)items);
		      for (j = 0, nw = mak4_count(hs->windows); j < nw; j++) {
			      id win = mak4_at(hs->windows, j);
			      SPT target = space_target(win);
			      host_apply_fallback_win(host, hs, win, &target,
					              pid, NO);
		      }
		      host_schedule_measure(host);
		    });
		  });
	});
}
static void
host_schedule_update(id self, int kind, BOOL changed, void (^block)(id))
{
	HS *s = host_state(self);
	uint64_t ticket = mak4_update_request(&s->updates, kind, changed);
	MW *w;
	if (!ticket)
		return;
	w = mak4_weak_retain(s->weak_self);
	CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
	  char label[48];
	  snprintf(label, sizeof(label), "scheduled update %d", kind);
	  host_weak_try_rel(w, label, ^(id owner) {
	    if (mak4_update_begin(&host_state(owner)->updates, kind, ticket))
		    block(owner);
	  });
	});
	CFRunLoopWakeUp(CFRunLoopGetMain());
}

static void
host_schedule_reveal_measure(id self)
{
	host_state(self)->move_measure = NO;
	host_schedule_update(self, MAK4_UPDATE_MEASURE, NO, ^(id o) {
	  host_measure(o, NULL);
	});
}

static void
host_schedule_measure(id self)
{
	mak4_update_invalidate(&host_state(self)->updates);
	host_schedule_reveal_measure(self);
}

static void
host_schedule_frame_refresh_cov(id self, BOOL changed)
{
	host_state(self)->move_measure = NO;
	host_schedule_update(self, MAK4_UPDATE_FRAMES, changed, ^(id owner) {
	  HS *os = host_state(owner);
	  if (!os->running)
		  return;
	  os->move_measure = NO;
	  if (os->windows_dirty) {
		  os->windows_dirty = NO;
		  host_build_windows_impl(owner, NO, YES);
	  } else {
		  mak4_assign(&os->space_topology,
			      mak4_native_managed_displays());
	  }
	  if (os->front_dirty) {
		  os->front_dirty = NO;
		  mak4_space_reveals_invalidate(&os->space_state);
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
host_menu_changed(id self, id object)
{
	struct Mak4MenuNotice notice;
	if (!mak4_menu_notice(mak4_cstr(object), &notice))
		return;
	if (host_apply_menu_end(self, notice.end, notice.pid, nil, NO) &&
	    notice.pid == frontmost_pid())
		host_dirty_measure(self);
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
		    mak4_cancel_source(&hs->reveal_settle_source);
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
	    mak4_overview_active(&s->overview) || !s->space_targets ||
	    !s->panel_reveals || !s->current_panels) {
		mak4_cancel_source(&s->reveal_settle_source);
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
	mak4_cancel_source(&s->reveal_settle_source);
}
static void
host_reveal_space(id self, SEL cmd, uint64_t space)
{
	HS *s = host_state(self);
	BOOL changed = NO, vis_changed = NO, partial_fs = NO;
	int bot = s->config.bottom;
	size_t i, matched = 0;
	unsigned long nwin = mak4_count(s->windows);
	(void)cmd;
	if (!s->running)
		return;
	if (s->panel_reveal_count != s->space_target_count ||
	    (s->space_target_count && !s->panel_reveals)) {
		mak4_space_reveals_invalidate(&s->space_state);
		host_schedule_reveal_measure(self);
		return;
	}
	for (i = 0; i < s->space_target_count && i < nwin; i++) {
		SPT target = s->space_targets[i];
		id win = mak4_at(s->windows, i);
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
		on_space = HOST_CUR(s, &target);
		amount = host_effective_reveal(s, i, on_space, 1);
		if (mak4_overview_active(&s->overview))
			continue;
		s->panel_reveals[i] = amount;
		if (!bot && amount > 0.0 && amount < 1.0)
			partial_fs = YES;
		if (host_position_reveal_window(self, i, win, target, amount))
			changed = YES;
		want = isfinite(amount) && amount > 0.0 && on_space;
		if (want != (mak4_visible(win) != 0) &&
		    host_set_vis(self, win, &target, on_space, amount))
			vis_changed = changed = YES;
	}
	host_sync_reveal_settle(self);
	if (!mak4_overview_active(&s->overview) &&
	    ((space && !matched) || (!space && !changed && !partial_fs))) {
		id topo = mak4_native_managed_displays();
		size_t nt = 0, j;
		SPT *tg = mak4_space_copy_targets(topo, &nt, NO, NULL);
		BOOL found = NO, same_t = NO, same_c = NO;
		if (topo && tg) {
			for (j = 0; space && !found && j < nt; j++)
				found = tg[j].space == space ||
				        tg[j].parent == space;
			same_c = same_t = nt == s->space_target_count &&
			                  mak4_space_targets_equal(
						  tg, nt, s->space_targets,
						  s->space_target_count);
			for (j = 0; !space && same_c && j < nt; j++)
				if ((s->current_panels &&
				     MSG1(BOOL, s->current_panels,
				          "containsIndex:", unsigned long,
				          j)) !=
				    (mak4_space_current(&tg[j], topo) != 0))
					same_c = NO;
		}
		free(tg);
		if (topo && (space ? found : (!same_t || !same_c))) {
			mak4_assign(&s->space_topology, topo);
			mak4_space_reveals_invalidate(&s->space_state);
			if (!same_t)
				host_schedule_build_windows(self);
			else
				host_schedule_reveal_measure(self);
			changed = NO;
		}
	}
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
	double amount, show_reveal;
	size_t i;
	unsigned long nwin;
	BOOL vis_changed = NO, settled;
	if (!s->running || mak4_overview_active(&s->overview) ||
	    !s->panel_reveals ||
	    s->panel_reveal_count != s->space_target_count) {
		pause_link(s->bottom_reveal_link);
		return;
	}
	amount = fmin(
		fmax(mak4_panel_motion_value(s->bottom_reveal_motion, now),
		     0.0),
		1.0);
	show_reveal = s->bottom_reveal_motion.target > 0.0 ?
	                      fmax(amount, 1e-6) :
	                      amount;
	nwin = mak4_count(s->windows);
	for (i = 0; i < s->space_target_count && i < nwin; i++) {
		SPT target = s->space_targets[i];
		id win;
		if (!target.screen || !target.fullscreen ||
		    !MSG1(BOOL, s->current_panels,
		          "containsIndex:", unsigned long, i))
			continue;
		s->panel_reveals[i] = show_reveal;
		win = mak4_at(s->windows, i);
		if (host_position_reveal_window(self, i, win, target, amount))
			s->input_regions_deferred = YES;
		if (host_set_vis(self, win, &target, HOST_CUR(s, &target),
		                 show_reveal))
			vis_changed = YES;
	}
	settled = !mak4_panel_motion_active(s->bottom_reveal_motion, now);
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
	if (!s->running || mak4_overview_active(&s->overview) ||
	    !s->panel_reveals ||
	    s->panel_reveal_count != s->space_target_count)
		return;
	pt = MSG(CGPoint, CLS("NSEvent"), "mouseLocation");
	buttons = MSG(unsigned long, CLS("NSEvent"), "pressedMouseButtons");
	nwin = mak4_count(s->windows);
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
		sf = mak4_frame(target.screen);
		in_x = pt.x >= CGRectGetMinX(sf) && pt.x <= CGRectGetMaxX(sf);
		if (in_x && pt.y <= CGRectGetMinY(sf) + 2.0)
			want = 1;
		else if (!buttons &&
		         (!in_x || pt.y > CGRectGetMinY(sf) +
		                                   mak4_panel_bg_surface(
							   s->configuration,
							   target.screen, YES)
		                                           .thickness +
		                                   16.0))
			want = 0;
	}
	if (!found || (double)want == s->bottom_reveal_motion.target)
		return;
	now = CACurrentMediaTime();
	mak4_panel_motion_retarget(&s->bottom_reveal_motion, !want, now);
	ensure_display_link(self, &s->bottom_reveal_link,
	                    "bottomRevealFrame:");
	host_step_bottom_reveal(self, now);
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
	    (!(frv = mak4_get(s->configuration, "fullscreenReveal")) ||
	     mak4_flag(frv)))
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
	       !mak4_status_startup_pending(&s->status_startup);
}
static id
host_hosted_status_owners(id self, BOOL with_tray)
{
	id record = mak4_path_join(host_status_state(self), "status.pids");
	id hosted = MC("NSMutableSet", "set");
	id contents = MSG3(id, CLS("NSString"),
	                   "stringWithContentsOfFile:encoding:error:", id,
	                   record, unsigned long, UTF8_ENCODING, id *, NULL);
	id lines = contents ? MSG1(id, contents,
	                           "componentsSeparatedByString:", id,
	                           STR("\n")) :
	                      nil;
	unsigned long i, n = mak4_count(lines);
	for (i = 0; i < n; i++) {
		int v = nsint(mak4_at(lines, i));
		if (v > 0)
			mak4_add(hosted, mak4_integer(v));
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
	for (i = 0, n = mak4_count(list); i < n; i++) {
		id pid_obj = mak4_at(list, i);
		pid_t pid = nsint(pid_obj);
		id port = host_surface_port(s->tray_surfaces, pid), rebind;
		char path[PROC_PIDPATHINFO_MAXSIZE] = { 0 };
		uint64_t birth;
		if ((mak4_length(port) &&
		     mak4_status_host_has(s->tray_transport,
		                          mak4_cstr(port))) ||
		    (mak4_has(hosted, pid_obj) && !mak4_length(port)) ||
		    mak4_has(s->status_pending, pid_obj) || pid == getpid() ||
		    proc_pidpath(pid, path, sizeof(path)) <= 0 ||
		    strstr(path, "WindowServer") ||
		    mak4_host_disposable_owner(pid))
			continue;
		birth = mak4_status_owner_birth(pid);
		rebind = dget(s->status_rebinds, pid_obj);
		if (!birth || (mak4_length(port) && rebind &&
		               mak4_u64v(rebind) == birth))
			continue;
		if (mak4_length(port))
			dset(s->status_rebinds, pid_obj, mak4_u64(birth));
		mak4_add(s->status_pending, pid_obj);
		host_watch_owner(self, pid);
		if (!mak4_status_launch(
			    s->status_launches, s->root, state, pid,
			    ^(int success) {
			      host_weak_run(w, ^(id owner) {
				id key = mak4_integer(pid);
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
		  owners = mak4_status_discover(hosted_ref);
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
		mak4_status_host_command_pid(hs->tray_transport,
		                             items[j].owner,
		                             "remote-pixels-released", arg);
	}
}
static void
host_read_tray_pixels(id self)
{
	MV(CLS("CATransaction"), "begin");
	mak4_try_log("readTrayPixels", ^{
	  HS *s = host_state(self);
	  struct released_frame released[32];
	  size_t nreleased = 0;
	  unsigned i;
	  for (i = 0; i < 32 && MACH_PORT_VALID(s->tray_pixel_port); i++) {
		  pid_t pid = 0;
		  uint64_t identity = 0;
		  IOSurfaceRef surface = NULL;
		  mach_port_t control = MACH_PORT_NULL;
		  kern_return_t res = mak4_status_receive_pixels(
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
			     mak4_status_host_accepts(s->tray_transport, pid,
			                              control);
		  pkey = mak4_integer(pid);
		  tlist = dget(s->tray_surfaces, pkey);
		  for (ti = 0, nt = mak4_count(tlist); ti < nt; ti++) {
			  id item = mak4_at(tlist, ti);
			  if (mak4_flag(mak4_get(item, "raster")) &&
			      mak4_u64v(mak4_get(item, "window")) ==
				      identity) {
				  known = YES;
				  drawn = mak4_panel_tray_applet(item) != nil;
				  break;
			  }
		  }
		  if (!admitted || !known) {
			  s->tray_pixel_rejects++;
			  if (admitted && !known && control)
				  mak4_status_host_retry(s->tray_transport,
					                 pid, control,
					                 identity);
		  }
		  if (MACH_PORT_VALID(control))
			  mach_port_deallocate(mach_task_self(), control);
		  if (admitted && known && !drawn) {
			  id pdict = dget(s->tray_pixels, pkey),
			     id_key = mak4_u64(identity);
			  IOSurfaceRef old;
			  if (!pdict)
				  pdict = mak4_dict(),
				  dset(s->tray_pixels, pkey, pdict);
			  old = (IOSurfaceRef)dget(pdict, id_key);
			  if (old && old != surface && nreleased < 32)
				  released[nreleased++] =
					  (struct released_frame){
						  pid, identity,
						  IOSurfaceGetID(old)
					  };
			  dset(pdict, id_key, (id)surface);
			  host_foreach_rv(s, ^(id v) {
			    if (MSG(pid_t, v, "owner") == pid &&
				ML(v, "sourceWindow") == (long)identity)
				    MV1(v, "setPixels:", id, ((id)surface));
			  });
		  }
		  CFRelease(surface);
	  }
	  if (nreleased) {
		  MW *w = mak4_weak_retain(s->weak_self);
		  CFDataRef batch = CFDataCreate(
			  NULL, (const UInt8 *)released,
			  (CFIndex)(nreleased * sizeof(*released)));
		  MV1(CLS("CATransaction"),
		      "setCompletionBlock:", void (^)(void), ^{
			host_weak_run(w, ^(id host) {
			  if (batch)
				  notify_released_frames(host, batch);
			});
			mak4_weak_release(w);
			mak4_rel((id)batch);
		      });
	  }
	});
	mak4_tx_commit();
}
static void
host_reset_status_port(id host, pid_t pid, id port, BOOL watch)
{
	HS *hs = host_state(host);
	mak4_host_status_invalidate(&hs->host_state, pid);
	MV1(hs->source_layouts, "forgetPort:", id, port);
	if (watch)
		host_watch_owner(host, pid);
	host_schedule_reveal_measure(host);
}
static void
host_start_tray_pixels(id self)
{
	HS *s = host_state(self);
	id name = mak4_remote_channel("org.mak4.panel.status-pixels");
	MW *w = s->weak_self;
	mach_port_t port;
	host_need(mak4_status_pixels_listen(mak4_cstr(name),
	                                    &s->tray_pixel_port) ==
	                  KERN_SUCCESS,
	          "Cannot register status-pixel receiver");
	s->tray_pixel_source = dispatch_source_create(
		DISPATCH_SOURCE_TYPE_MACH_RECV, s->tray_pixel_port, 0,
		dispatch_get_main_queue());
	host_need(s->tray_pixel_source != NULL,
	          "Cannot create status-pixel event source");
	s->tray_transport = mak4_status_host_start(
		mak4_cstr(
			mak4_remote_channel("org.mak4.panel.status-control")),
		s->tray_pixel_port,
		^(pid_t pid, const char *port_name) {
		  host_weak_try(w, "status peer", ^(id host) {
		    host_reset_status_port(host, pid, STR(port_name), YES);
		  });
		},
		^(pid_t pid, const char *verb, const char *argument) {
		  host_weak_try(w, "status control", ^(id host) {
		    HS *hs = host_state(host);
		    id arg_str = STR(argument);
		    hs->receiving_status_capability = YES;
		    if (!strcmp(verb, "retry"))
			    host_reset_status_port(host, pid, arg_str, NO);
		    else if (!strcmp(verb, "status") && nsint(arg_str) == pid)
			    host_status_changed(host, arg_str);
		    else if (!strcmp(verb, "tray")) {
			    id data = mak4_remote_decode(arg_str);
			    if (mak4_kind(data, "NSDictionary") &&
				nsint(mak4_get(data, "pid")) == pid)
				    host_remote_changed(host, NULL, arg_str,
					                STR("tray"));
		    } else if (!strcmp(verb, "popup"))
			    host_handle_popup_state(host, arg_str, pid);
		    hs->receiving_status_capability = NO;
		  });
		});
	host_need(s->tray_transport != NULL,
	          "Cannot register status-control receiver");
	dispatch_source_set_event_handler(s->tray_pixel_source, ^{
	  host_weak_run(w, ^(id host) {
	    host_read_tray_pixels(host);
	  });
	});
	port = s->tray_pixel_port;
	dispatch_source_set_cancel_handler(s->tray_pixel_source, ^{
	  mak4_status_pixels_close(port);
	});
	dispatch_resume(s->tray_pixel_source);
	mak4_panel_serving();
}

static void
host_stop_awaiting_dock(id self)
{
	HS *s = host_state(self);
	if (!s->awaiting_dock)
		return;
	s->awaiting_dock = NO;
	MV2(mak4_ws(), "removeObserver:forKeyPath:", id, self, id,
	    STR("runningApplications"));
}
static void
host_repair_dock(id self, SEL cmd, id app)
{
	HS *s = host_state(self);
	(void)cmd;
	if (s->menubar_only || !s->owns_session_endpoint || !s->running)
		return;
	mak4_try_log("repairDock", ^{
	  id target_app =
		  app ? app :
			first_obj(MSG1(
				id, CLS("NSRunningApplication"),
				"runningApplicationsWithBundleIdentifier:", id,
				STR("com.apple.dock")));
	  pid_t pid;
	  MW *w;
	  if (!target_app) {
		  mak4_panel_ready_dock(0);
		  if (!s->awaiting_dock) {
			  fprintf(stderr, "Panel: Dock is absent; applets "
				          "await Dock readiness\n");
			  s->awaiting_dock = YES;
			  MSG4(void, mak4_ws(),
			       "addObserver:forKeyPath:options:context:", id,
			       self, id, STR("runningApplications"),
			       unsigned long, 0, void *, NULL);
		  }
		  return;
	  }
	  pid = apppid(target_app);
	  if (!mak4_eqs(MID(target_app, "bundleIdentifier"),
		        "com.apple.dock") ||
	      MB(target_app, "isTerminated") || pid == s->dock_pid)
		  return;
	  host_stop_awaiting_dock(self);
	  mak4_panel_ready_dock(1);
	  STOP_PTR(mak4_dock_session_stop, s->dock_session);
	  s->dock_ready = NO;
	  s->dock_pid = pid;
	  w = s->weak_self;
	  s->dock_watch = mak4_owner_watch_update(
		  s->dock_watch, pid, ^(const struct mak4_owner_watch *watch) {
		    host_weak_try(w, "dock exit", ^(id owner) {
		      HS *os = host_state(owner);
		      if (os->dock_watch != watch)
			      return;
		      host_stop_dock_session(os);
		      if (os->badges) {
			      mak4_dock_badges_stop(os->badges);
			      os->badge_restarts = 0;
		      }
		      mak4_overview_refresh(&os->overview, 0);
		      host_repair_dock(owner, NULL, nil);
		    });
		  });
	  s->dock_session = mak4_dock_session_start(
		  mak4_fsrep(s->root),
		  mak4_fsrep(mak4_path_join(NSTemporaryDirectory(), "mak4")),
		  pid, ^(int success) {
		    host_weak_try(w, "dock session", ^(id owner) {
		      HS *os = host_state(owner);
		      if (!os->running || os->dock_pid != pid)
			      return;
		      os->dock_ready = success != 0;
		      mak4_overview_refresh(&os->overview, 0);
		      if (success)
			      host_publish_fade_windows(owner, NULL);
		      mak4_panel_ready_dock(0);
		      if (success) {
			      milestone("ready");
			      host_watch_applets(owner);
			      host_serve_dock(owner);
		      } else {
			      fprintf(stderr,
				      "Panel: Dock %d retirement and fade "
				      "setup failed\n",
				      pid);
		      }
		    });
		  });
	});
}
static void
host_observe_kvo(id self, SEL cmd, id key, id object, id change, void *context)
{
	struct objc_super super = { self, objc_getClass("NSObject") };
	if (object == mak4_ws() && mak4_eqs(key, "runningApplications"))
		return (void)mak4_try_log("KVO runningApplications", ^{
		  host_repair_dock(self, NULL, nil);
		});
	((void (*)(struct objc_super *, SEL, id, id, id,
	           void *))objc_msgSendSuper)(&super, cmd, key, object, change,
	                                      context);
}
static void
applets_changed(void *context)
{
	id host = context;
	mak4_try_log("appletsChanged", ^{
	  HS *s = host_state(host);
	  BOOL keyboard = tray_applets_active("keyboard") != 0;
	  if (keyboard != s->keyboard_active) {
		  s->keyboard_active = keyboard;
		  mak4_assign(&s->tray_layout, nil);
		  host_schedule_reveal_measure(host);
	  }
	  host_foreach_rv(s, ^(id v) {
	    if (MID(v, "applet"))
		    MV(v, "drawApplet");
	  });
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
host_start_badges(HS *s, const char *verb)
{
	id err = nil;
	if (!mak4_dock_badges_start(s->badges, &err))
		fprintf(stderr, "Panel: cannot %s mak4-dockd: %s\n", verb,
		        mak4_cstr(MID(err, "localizedDescription")));
}
static void
badges_died_cb(int served, void *ctx)
{
	host_weak_run(ctx, ^(id owner) {
	  HS *os = host_state(owner);
	  if (!os->running)
		  return;
	  if (served && os->dock_pid > 0)
		  fprintf(stderr,
			  "Panel: mak4-dockd died holding the Dock server; "
			  "restarting Dock %d\n",
			  os->dock_pid),
			  kill(os->dock_pid, SIGTERM);
	  if (os->badge_restarts < 3)
		  os->badge_restarts++, host_start_badges(os, "restart");
	});
}
static void
host_serve_dock(id self)
{
	HS *s = host_state(self);
	if (!s->running)
		return;
	if (!s->badges) {
		char svc[64];
		id daemon = mak4_path_join(s->root, "build/mak4-dockd");
		snprintf(svc, sizeof(svc), "org.mak4.dockd.%u", getuid());
		mak4_assign(&s->badges,
		            mak4_dock_badges_create(mak4_cstr(daemon), svc));
		mak4_dock_badges_set_changed(s->badges, badges_changed_cb,
		                             s->weak_self);
		mak4_dock_badges_set_died(s->badges, badges_died_cb,
		                          s->weak_self);
	}
	if (!mak4_dock_badges_running(s->badges))
		host_start_badges(s, "start");
}
static void
host_watch_applets(id self)
{
	HS *s = host_state(self);
	char tray_dir[PATH_MAX];
	const char *root_fs = mak4_fsrep(s->root);
	if (s->watching_applets || !s->running)
		return;
	s->watching_applets = YES;
	if (!mak4_asset_dir(root_fs, "tray", tray_dir, sizeof(tray_dir)))
		snprintf(tray_dir, sizeof(tray_dir), "%s/build/assets/tray",
		         root_fs);
	tray_applets_watch(tray_dir, applets_changed, self);
}

static void
host_cancel_status_startup_watch(id self)
{
	HS *s = host_state(self);
	STOP_PTR(mak4_owner_watch_stop, s->status_startup_watch);
	if (s->status_startup_watched) {
		notify_cancel(s->status_startup_token);
		s->status_startup_watched = NO;
	}
}

static void
host_finish_status_startup(id self)
{
	HS *s = host_state(self);
	if (!mak4_status_startup_finish(&s->status_startup))
		return;
	host_cancel_status_startup_watch(self);
	mak4_panel_ready_release();
	host_main_async(s->weak_self, "finishStatusStartup", ^(id owner) {
	  host_status_items_changed(owner);
	  host_compact_memory(owner);
	});
}
static void
host_begin_status_startup(id self)
{
	HS *s = host_state(self);
	MW *w = s->weak_self;
	host_need(mak4_status_startup_begin(&s->status_startup,
	                                    getenv("MAK4_STATUS_SETUP")),
	          "Invalid status-startup token");
	if (!mak4_status_startup_pending(&s->status_startup))
		return;
	mak4_panel_ready_hold();
	s->status_startup_watched =
		notify_register_dispatch(
			s->status_startup.notice, &s->status_startup_token,
			dispatch_get_main_queue(), ^(int token) {
			  (void)token;
			  host_weak_run(w, ^(id owner) {
			    host_finish_status_startup(owner);
			  });
			}) == NOTIFY_STATUS_OK;
	host_need(s->status_startup_watched,
	          "Cannot watch initial status setup");
	s->status_startup_watch = mak4_owner_watch_update(
		NULL, s->status_startup.controller,
		^(const struct mak4_owner_watch *watch) {
		  host_weak_run(w, ^(id owner) {
		    if (host_state(owner)->status_startup_watch == watch)
			    host_finish_status_startup(owner);
		  });
		});
	host_need(s->status_startup_watch != NULL,
	          "Cannot watch status-startup controller");
}

static void
host_cancel_menus(HS *s)
{
	unsigned long i, n = mak4_count(s->windows);
	id fb;
	for (i = 0; i < n; i++)
		if ((fb = host_fallback_in(mak4_at(s->windows, i))))
			MV(fb, "cancelMenu");
}
static void
host_handle_active_space_changed(id self)
{
	HS *s = host_state(self);
	BOOL refreshed = NO;
	int bot = s->config.bottom;
	SPT *wanted;
	size_t nwanted = 0;
	unsigned long i, n;
	if (!s->running)
		return;
	host_dismiss_active_popup(self);
	s->move_measure = s->last_layouts_valid = NO;
	mak4_cancel_source(&s->reveal_settle_source);
	mak4_assign(&s->space_topology, mak4_native_managed_displays());
	mak4_space_reveals_reset(&s->space_state);
	if (host_targets_changed(s, &wanted, &nwanted)) {
		host_adopt_desktop(
			self, NULL,
			desktop_key_in(wanted, nwanted, s->space_topology));
		free(wanted);
		host_build_windows_impl(self, NO, NO);
	} else {
		id cur = MC("NSMutableIndexSet", "new");
		if (bot)
			pause_link(s->bottom_reveal_link),
				s->bottom_reveal_motion = (PM){ 0, 0, 0 };
		ensure_panel_reveals(s, s->space_target_count);
		free(wanted);
		host_adopt_desktop(self, NULL, host_current_desktop(self));
		host_publish_fade_windows(self, NULL);
		for (i = 0, n = mak4_count(s->windows);
		     i < n && i < s->space_target_count; i++) {
			SPT t = space_target(mak4_at(s->windows, i));
			if (HOST_CUR(s, &t))
				MV1(cur, "addIndex:", unsigned long, i);
		}
		assign_owned(&s->current_panels, cur);
		for (i = 0, n = mak4_count(s->windows); i < n; i++) {
			id w = mak4_at(s->windows, i);
			SPT t = space_target(w);
			BOOL active = HOST_CUR(s, &t), want_mat;
			if (t.fullscreen) {
				double rv = bot ? 0.0 :
				                  host_effective_reveal(
							  s, i, active, 1);
				set_reveal(s, i, rv);
				host_position_reveal_window(self, i, w, t, rv);
				host_set_vis(self, w, &t, active, rv);
				want_mat =
					active && rv > 0.0 && mak4_visible(w);
			} else if (active) {
				set_reveal(s, i, 1.0);
				host_position_reveal_window(self, i, w, t,
				                            1.0);
				host_set_vis(self, w, &t, YES, 1.0);
				want_mat = mak4_visible(w);
			} else {
				set_reveal(s, i, 1.0);
				want_mat = NO;
				mak4_panel_bg_set_visible(w, NO);
			}
			if (want_mat) {
				host_refresh_mat(w);
				refreshed = YES;
			}
		}
		if (refreshed)
			MV(CLS("CATransaction"), "flush");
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
	pid_t pid = apppid(app);
	s->finder_pid_valid = NO;
	mak4_overview_refresh(&s->overview, 0);
	if (!s->menubar_only)
		host_repair_dock(self, NULL, app);
	if (pid > 0 && host_can_attach_status(s) &&
	    !mak4_has(host_hosted_status_owners(self, YES),
	              mak4_integer(pid))) {
		unsigned long gen = s->generation;
		__block int found = 0;
		host_bg_work(
			s, QOS_CLASS_UTILITY, "appLaunched probe",
			"appLaunched probe main",
			^{
			  found = mak4_status_probe_pid(pid);
			},
			^(id host) {
			  HS *hs = host_state(host);
			  if (found && hs->generation == gen &&
			      host_can_attach_status(hs))
				  host_attach_pid(host, pid);
			},
			NULL);
	}
	host_schedule_frame_refresh(self);
}
static void host_on_note(id, int, id);
static void
host_observe(id self, id center, id name, int kind)
{
	HS *s = host_state(self);
	MW *w = s->weak_self;
	id tag_str = STR(mak4_cstr(name) ? mak4_cstr(name) : "unknown");
	id tok = mak4_addobs(center, name, nil,
	                     MC("NSOperationQueue", "mainQueue"), ^(id n) {
			       char label[128];
			       snprintf(label, sizeof(label), "observer %s",
			                mak4_utf8(tag_str));
			       host_weak_try(w, label, ^(id owner) {
				 host_on_note(owner, kind, n);
			       });
			     });
	if (tok) {
		id pair[2] = { center, tok };
		if (!s->observers)
			assign_owned(&s->observers,
			             MC("NSMutableArray", "new"));
		mak4_add(s->observers, MSG2(id, CLS("NSArray"),
		                            "arrayWithObjects:count:", id *,
		                            pair, unsigned long, 2));
	}
}
static void
host_watch_running_apps(HS *s)
{
	id apps = s->moves ? MID(mak4_ws(), "runningApplications") : nil;
	unsigned long i, n = mak4_count(apps);
	for (i = 0; i < n; i++) {
		pid_t pid = apppid(mak4_at(apps, i));
		if (mak4_coverage_owner_eligible(pid))
			mak4_window_moves_watch(s->moves, pid);
	}
}
static void
host_handle_wake(id self)
{
	HS *s = host_state(self);
	if (!s->running)
		return;
	host_dismiss_active_popup(self);
	host_clear_links(s);
	mak4_overview_refresh(&s->overview, 0);
	host_sync_moves(s, YES);
	s->front_dirty = YES;
	host_schedule_frame_refresh(self);
}

static void
host_clear_elig(HS *s)
{
	if (s->elig_cache)
		MV(s->elig_cache, "removeAllObjects");
}
static void
host_on_note(id o, int kind, id n)
{
	HS *os = host_state(o);
	id obj = MID(n, "object"),
	   app = dget(MID(n, "userInfo"), NSWorkspaceApplicationKey);
	if (kind == 6 || kind == 8 || kind == 9 || kind == 10)
		host_clear_elig(os);
	if (kind == 0) {
		if (os->running && mak4_kind(obj, "NSPanel") &&
		    IDX_OF(os->windows, obj) != (unsigned long)LONG_MAX)
			host_update_occlusion(o, obj);
	} else if (kind == 1) {
		if (mak4_kind(obj, "NSString"))
			host_status_changed(o, obj);
	} else if (kind == 2 || kind == 3)
		host_remote_changed(o, NULL, obj,
		                    STR(kind == 2 ? "tray" : "menu"));
	else if (kind == 4) {
		if (mak4_kind(obj, "NSString"))
			host_menu_changed(o, obj);
	} else if (kind == 5 || kind == 6) {
		os->front_dirty = YES;
		host_schedule_frame_refresh_cov(o, kind == 6);
	} else if (kind == 7)
		host_handle_active_space_changed(o);
	else if (kind == 8)
		host_handle_app_launched(o, app);
	else if (kind == 9) {
		os->finder_pid_valid = NO;
		host_owner_exited(o, apppid(app));
	} else if (kind == 10)
		host_handle_wake(o);
	else if (kind == 12)
		host_handle_popup_state(o, obj, 0);
	else {
		host_dismiss_active_popup(o);
		host_schedule_build_windows(o);
	}
}
static void
host_start(id self, SEL cmd)
{
	HS *s = host_state(self);
	MW *w = s->weak_self;
	id centers[3] = { mak4_nc(), mak4_dnc(), mak4_ws_nc() };
	struct {
		int ctr;
		id name;
		int kind;
		BOOL status_only;
	} obs[] = {
		{ 0, NSWindowDidChangeOcclusionStateNotification, 0, NO },
		{ 1, STR("org.mak4.panel.status"), 1, YES },
		{ 1, STR("org.mak4.panel.tray-surfaces"), 2, YES },
		{ 1, STR("org.mak4.panel.menu-surfaces"), 3, NO },
		{ 1, STR("org.mak4.panel.menu"), 4, NO },
		{ 1, mak4_remote_channel("org.mak4.panel.popup-state"), 12,
		  NO },
		{ 2, NSWorkspaceDidActivateApplicationNotification, 5, NO },
		{ 2, NSWorkspaceDidHideApplicationNotification, 6, NO },
		{ 2, NSWorkspaceDidUnhideApplicationNotification, 6, NO },
		{ 2, NSWorkspaceActiveSpaceDidChangeNotification, 7, NO },
		{ 2, NSWorkspaceDidLaunchApplicationNotification, 8, NO },
		{ 2, NSWorkspaceDidTerminateApplicationNotification, 9, NO },
		{ 2, NSWorkspaceDidWakeNotification, 10, NO },
		{ 2, NSWorkspaceScreensDidWakeNotification, 10, NO },
		{ 2, NSWorkspaceSessionDidBecomeActiveNotification, 10, NO },
		{ 0, NSApplicationDidChangeScreenParametersNotification, 11,
		  NO },
	};
	size_t oi;
	(void)cmd;
	if (s->owns_session_endpoint) {
		s->status_launches = mak4_status_launches_create();
		host_need(s->status_launches != NULL,
		          "Cannot create status-launch session");
		host_begin_status_startup(self);
		milestone("start");
		host_start_tray_pixels(self);
	} else {
		milestone("start");
	}
	milestone("tray pixels");
	s->running = YES;
	milestone("applets");
	if (s->menubar_only)
		host_watch_applets(self);
	else
		host_repair_dock(self, NULL, nil);
	milestone("Dock session");
	s->status_registrations = mak4_status_notice_start(^{
	  host_weak_try(w, "statusNotice", ^(id owner) {
	    host_status_items_changed(owner);
	  });
	});
	if (host_can_attach_status(s))
		host_main_async(w, "statusStartup", ^(id owner) {
		  host_status_items_changed(owner);
		});
	milestone("visibility");
	mak4_overview_start(&s->overview, 0, ^(int active) {
	  host_weak_try(w, "overview", ^(id owner) {
	    HS *os = host_state(owner);
	    if (active) {
		    mak4_cancel_source(&os->reveal_settle_source);
		    host_dismiss_active_popup(owner);
		    host_cancel_menus(os);
	    } else {
		    unsigned long i, n = mak4_count(os->windows);
		    for (i = 0; i < n; i++)
			    host_refresh_mat(mak4_at(os->windows, i));
	    }
	    mak4_dnc_post(STR("org.mak4.panel.overview"),
			  STR(active ? "1" : "0"), nil);
	    if (!active) {
		    mak4_assign(&os->space_topology,
				mak4_native_managed_displays());
		    os->appearance_switch = YES;
	    }
	    os->last_layouts_valid = NO;
	    mak4_space_reveals_invalidate(&os->space_state);
	    mak4_update_invalidate(&os->updates);
	    host_measure(owner, NULL);
	    host_post_source_layouts(owner);
	  });
	});
	assign_owned(&s->observers, MC("NSMutableArray", "new"));
	for (oi = 0; oi < LEN(obs); oi++)
		if (!obs[oi].status_only || s->coordinates_status)
			host_observe(self, centers[obs[oi].ctr], obs[oi].name,
			             obs[oi].kind);
	s->reveal_events = mak4_reveal_events_start("org.mak4.panel.reveal", ^{
	  host_weak_try(w, "revealEvents", ^(id o) {
	    if (host_state(o)->running)
		    host_reveal_space(o, NULL, 0);
	  });
	});
	sync_bottom_reveal_timer(self);
	milestone("observers");
	STOP_PTR(mak4_window_moves_destroy, s->moves);
	host_sync_moves(s, NO);
	milestone("moves");
	host_record_front(self, YES);
	milestone("fronts");
	clear_display_reconfig(s);
	s->display_reconfig_ctx = mak4_weak_retain(w);
	if (s->display_reconfig_ctx &&
	    CGDisplayRegisterReconfigurationCallback(
		    host_display_reconfig_cb, s->display_reconfig_ctx) ==
	            kCGErrorSuccess)
		s->display_reconfig_registered = YES;
	else
		STOP_PTR(mak4_weak_release, s->display_reconfig_ctx);
	mak4_window_events_stop(s->window_events);
	s->window_events =
		mak4_window_events_start(^(uint32_t type, uint32_t win) {
		  (void)win;
		  host_weak_try(w, "windowEvents", ^(id owner) {
		    HS *os = host_state(owner);
		    if (!os->running)
			    return;
		    if (type == 0x32b)
			    host_schedule_frame_refresh_cov(owner, NO);
		    else if (type == 0x324 || type == 0x326)
			    os->coverage_notices++, host_window_moves(owner);
		  });
		});
	milestone("before windows");
	host_build_windows_impl(self, YES, YES);
	milestone("windows built");
	mak4_panel_ready();
	if (s->lazy_desktop_pending) {
		s->lazy_desktop_pending = NO;
		host_main_async(w, "lazyDesktopPanels", ^(id owner) {
		  if (host_state(owner)->running)
			  host_build_windows_impl(owner, NO, YES);
		  host_compact_memory(owner);
		});
	} else
		host_compact_memory(self);
	if (s->coordinates_status)
		mak4_dnc_post(STR("org.mak4.panel.status-request"), nil, nil);
	mak4_dnc_post(STR("org.mak4.panel.menu-request"), nil, nil);
}
static void
host_stop(id self, SEL cmd)
{
	HS *s = host_state(self);
	id colls[] = { s->status_pending,     s->status_rebinds,
	               s->tray_pixels,        s->tray_surfaces,
	               s->menu_surfaces,      s->windows,
	               s->unoccluded_windows, s->fs_pool,
	               s->elig_cache };
	size_t i;
	(void)cmd, host_clear_links(s);
	host_teardown_popups(self);
	if (s->owns_session_endpoint && !s->menubar_only &&
	    !s->watching_applets)
		fprintf(stderr, "Panel: stopped before Dock readiness; "
		                "applets were not started\n");
	s->running = s->windows_dirty = s->front_dirty = NO;
	s->status_scan_pending = s->status_scan_queued = NO;
	s->source_layouts_deferred = s->input_regions_deferred = NO;
	s->move_measure = s->finder_pid_valid = s->last_layouts_valid = NO;
	s->lazy_desktop_pending = s->fronts_seeded = s->cov_mask_valid = NO;
	mak4_status_startup_finish(&s->status_startup);
	host_cancel_status_startup_watch(self);
	mak4_assign(&s->fallback_items, nil);
	if (!s->menubar_only)
		host_stop_badges(s);
	s->keyboard_active = NO;
	s->tray_pixel_port = MACH_PORT_NULL;
	host_stop_handles(self, YES);
	s->docked = NO;
	mak4_panel_bg_set_docked(NO);
	reset_floating_motion(s);
	mak4_update_cancel(&s->updates);
	s->generation++;
	mak4_dnc_post(STR("org.mak4.panel.overview"), STR("0"), nil);
	clear_observers(s);
	mak4_assign(&s->tray_layout, nil);
	if (s->source_layouts)
		MV(s->source_layouts, "clear");
	host_close_windows(self, s->windows, YES);
	if (s->fs_pool)
		host_close_windows(self, MID(s->fs_pool, "allValues"), YES);
	for (i = 0; i < LEN(colls); i++)
		if (colls[i])
			MV(colls[i], "removeAllObjects");
	if (s->fade_sources)
		mak4_fade_sources_update(s->fade_sources, s->tray_surfaces);
	mak4_assign(&s->space_coverage, nil);
	host_publish_fade_windows(self, NULL);
	if (s->background)
		MV(s->background, "clear");
}
__attribute__((constructor)) static void
register_panel_host_methods(void)
{
	static const struct mak4_method_spec specs[] = {
		{ (IMP)host_dealloc, "v@:|dealloc" },
		{ (IMP)host_init_root_cfg,
		  "@@:@@|initWithRoot:configuration:" },
		{ (IMP)host_init_root_cfg_menubar,
		  "@@:@@B|initWithRoot:configuration:menubarOnly:" },
		{ (IMP)host_bool_get,
		  "B@:|overviewActive menubarOnly "
		  "coordinatesStatus ownsSessionEndpoint" },
		{ (IMP)host_bool_set, "v@:B|setCoordinatesStatus: "
		                      "setOwnsSessionEndpoint: setTouching:" },
		{ (IMP)host_view_in, "@@:@|viewIn:" },
		{ (IMP)host_fade_windows, "@@:|fadeWindows" },
		{ (IMP)host_publish_fade_windows, "v@:|publishFadeWindows" },
		{ (IMP)host_status, "@@:|status" },
		{ (IMP)host_snapshot, "@@:@|snapshot:" },
		{ (IMP)host_build_windows, "v@:|buildWindows" },
		{ (IMP)host_adopt_desktop, "v@:@|adoptDesktop:" },
		{ (IMP)host_layout_panels, "v@:|layoutPanels" },
		{ (IMP)host_measure, "v@:|measure" },
		{ (IMP)host_link_cb,
		  "v@:@|floatingFrame: bottomRevealFrame:" },
		{ (IMP)host_remote_changed, "v@:@@|remoteChanged:kind:" },
		{ (IMP)host_reveal_space, "v@:Q|revealSpace:" },
		{ (IMP)host_observe_kvo,
		  "v@:@@@^v|observeValueForKeyPath:ofObject:change:context:" },
		{ (IMP)host_repair_dock, "v@:@|repairDock:" },
		{ (IMP)host_start, "v@:|start" },
		{ (IMP)host_stop, "v@:|stop" },
	};
	static int registered;
	Class cls = (Class)&panel_host_class;
	size_t i;
	if (registered || !(registered = 1))
		return;
	((id (*)(id, SEL))objc_msgSend)((id)cls, sel_registerName("self"));
	for (i = 0; i < LEN(specs); i++) {
		const char *s = specs[i].spec, *e = strchr(s, '|'), *p;
		char enc[32], nm[64];
		if (e)
			snprintf(enc, sizeof(enc), "%.*s", (int)(e - s), s);
		for (s = e ? e + 1 : s; *s; s = *p ? p + 1 : p) {
			p = strchr(s, ' ');
			if (!p)
				p = s + strlen(s);
			snprintf(nm, sizeof(nm), "%.*s", (int)(p - s), s);
			mak4_class_method(cls, nm, specs[i].imp,
			                  e ? enc : NULL);
		}
	}
}

Class
mak4_panel_host_class(void)
{
	register_panel_host_methods();
	return (Class)&panel_host_class;
}
static id
panel_configuration(id root, BOOL menubar_only)
{
	const char *env = getenv("MAK4_MENU_CONFIG"), *err;
	char msg[PATH_MAX + 64];
	id parsed =
		(menubar_only && (!env || !*env)) ?
			mak4_surface_read(
				mak4_path_join(root, "config/menubar.json"),
				0) :
			mak4_surface_configuration(root, 0);
	if (!mak4_kind(parsed, "NSDictionary")) {
		snprintf(msg, sizeof(msg), "%s is missing or invalid",
		         env && *env  ? env :
		         menubar_only ? "config/menubar.json" :
		                        "config/panel.json");
		host_need(0, msg);
	}
	err = mak4_surface_validate(parsed);
	host_need(!err, err);
	return parsed;
}
static CFDataRef
host_status_reply(CFMessagePortRef local, SInt32 message, CFDataRef request,
                  void *context)
{
	id host = (id)context, data;
	id arg = request && message != 8 ?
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
	if (!mak4_try_log(label, ^{
	      if (message == 1)
		      text = host_status(host, NULL);
	      else if (message == 8 && !host_state(host)->menubar_only)
		      raw = mak4_minimize_targets_query(host, request);
	      else if (message == 6 && arg)
		      host_menu_changed(host, arg);
	      else if (message == 9 && arg)
		      host_handle_popup_state(host, arg, 0);
	      else if (message == 4 && arg) {
		      id d = mak4_remote_decode(arg);
		      if (mak4_kind(d, "NSDictionary"))
			      host_remote_changed(host, NULL,
				                  mak4_get(d, "message"),
				                  mak4_get(d, "kind"));
	      } else if (message == 2 && arg)
		      text = host_snapshot(host, NULL, arg);
	    })) {
		if (raw) {
			mak4_rel(arg);
			return raw;
		}
		if (text && (data = mak4_ns_utf8(text)))
			out = CFDataCreate(
				NULL, MSG(const UInt8 *, data, "bytes"),
				(CFIndex)MSG(unsigned long, data, "length"));
	}
	mak4_rel(arg);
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
		      "with mak4 panel on.\n",
		      stderr);
		return 1;
	}
	result = CFMessagePortSendRequest(remote, message,
	                                  (CFDataRef)mak4_ns_utf8(argument), 1,
	                                  5, kCFRunLoopDefaultMode, &reply);
	CFRelease(remote);
	if (result != kCFMessagePortSuccess || !reply) {
		mak4_rel((id)reply);
		fputs("ERROR: panel host is not responding.\n", stderr);
		return 1;
	}
	fwrite(CFDataGetBytePtr(reply), 1, (size_t)CFDataGetLength(reply),
	       stdout);
	CFRelease(reply);
	return 0;
}
static int
run_host(id root, double duration, int thickness, BOOL menubar_only)
{
	id app, configuration, host;
	struct mak4_panel_config config;
	CFMessagePortContext context;
	CFMessagePortRef port;
	CFRunLoopSourceRef source;
	host_started = mak4_uptime();
	app = MC("NSApplication", "sharedApplication");
	MSG1(BOOL, app, "setActivationPolicy:", long, POLICY_PROHIBITED);
	configuration = panel_configuration(root, menubar_only);
	if (thickness) {
		id ov = MID(configuration, "mutableCopy");
		mak4_put(ov, "thickness", mak4_integer(thickness));
		configuration = mak4_ar(ov);
	}
	host_need(mak4_count(mak4_screens()) > 0, "No display available");
	config = mak4_surface_config(configuration);
	host_need((config.location == MAK4_PANEL_LOCATION_TOP ||
	           config.location == MAK4_PANEL_LOCATION_BOTTOM) &&
	                  config.length == MAK4_PANEL_FILL,
	          "The replacement panel uses the full-width top or bottom "
	          "edge");
	host = MSG3(id, MID((id)mak4_panel_host_class(), "alloc"),
	            "initWithRoot:configuration:menubarOnly:", id, root, id,
	            configuration, BOOL, menubar_only);
	context = (CFMessagePortContext){ 0, host, NULL, NULL, NULL };
	port = CFMessagePortCreateLocal(NULL, host_port_name,
	                                host_status_reply, &context, NULL);
	host_need(port != NULL,
	          "Another panel host already owns the session endpoint");
	MV1(host, "setOwnsSessionEndpoint:", BOOL, YES);
	milestone("configured");
	source = CFMessagePortCreateRunLoopSource(NULL, port, 0);
	CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
	host_start(host, NULL);
	milestone("started");
	fprintf(stderr,
	        "%s, build %s %s, %d pt body, %s desktop / attached "
	        "fullscreen.\nStop with Ctrl-C (or SIGTERM).\n",
	        menubar_only ? "KDE menu bar" : "KDE integrated panel",
	        __DATE__, __TIME__, config.thickness,
	        config.floating ? "floating" : "attached");
	runUntilStopped(duration);
	host_stop(host, NULL);
	CFMessagePortInvalidate(port);
	CFRunLoopRemoveSource(CFRunLoopGetMain(), source,
	                      kCFRunLoopCommonModes);
	CFRelease(source);
	CFRelease(port);
	CFRelease(host);
	mak4_panel_cache_clear();
	return 0;
}

int
runIntegratedPanel(id root, double duration, int thickness)
{
	return run_host(root, duration, thickness, NO);
}

int
runMenuBarPanel(id root, double duration, int thickness)
{
	return run_host(root, duration, thickness, YES);
}
