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

struct host_state {
	id root, presentation_key, configuration, model, badges;
	unsigned badge_restarts;
	id windows, screens;
	struct mak4_space_target *space_targets;
	size_t space_target_count, panel_reveal_count, panel_reveal_cap;
	id background;
	struct mak4_host_state host_state;
	id space_topology, coverage, fallback_items, tray_layout,
		current_panels, fs_pool;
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
	id coverage_spaces, space_coverage, tray_surfaces, menu_surfaces,
		tray_pixels, owner_exits, status_rebinds, unoccluded_windows;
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
#define G mak4_get
#define CNT mak4_count
#define AT mak4_at
#define K mak4_kind
#define CS mak4_cstr
#define INT mak4_integer
#define DBL mak4_double
#define FLG mak4_flag
#define ADD mak4_add
#define HAS mak4_has
#define SLEN mak4_length
#define PUT mak4_put
#define ASN mak4_assign
#define NOW() CACurrentMediaTime()
#define OF(f) offsetof(HS, f)
#define SIZEVAL(sz) MSG1(id, CLS("NSValue"), "valueWithSize:", CGSize, (sz))
#define RSTR(r) CS(NSStringFromRect(r))
static const uint16_t host_slot_offs[] = { OF(root),
                                           OF(presentation_key),
                                           OF(configuration),
                                           OF(model),
                                           OF(windows),
                                           OF(screens),
                                           OF(background),
                                           OF(space_topology),
                                           OF(coverage),
                                           OF(fallback_items),
                                           OF(tray_layout),
                                           OF(current_panels),
                                           OF(fs_pool),
                                           OF(status_pending),
                                           OF(observers),
                                           OF(coverage_spaces),
                                           OF(space_coverage),
                                           OF(tray_surfaces),
                                           OF(menu_surfaces),
                                           OF(tray_pixels),
                                           OF(owner_exits),
                                           OF(status_rebinds),
                                           OF(unoccluded_windows),
                                           OF(fade_sources),
                                           OF(source_layouts),
                                           OF(elig_cache) };
#define PREFIX(s, p) ((s) && MSG1(BOOL, (s), "hasPrefix:", id, STR(p)))
#define APPS(b)                               \
        MSG1(id, CLS("NSRunningApplication"), \
             "runningApplicationsWithBundleIdentifier:", id, STR(b))
#define DISTPOST(n, o) mak4_dnc_post((n), (o), nil)
#define ISCLS(o, c) MSG1(BOOL, (o), "isKindOfClass:", id, (id)(c))
#define IDXHAS(s, i) MSG1(BOOL, (s), "containsIndex:", unsigned long, (i))
#define S1(o, m, v) MV1((o), (m), id, (v))
#define SB(o, m, v) MV1((o), (m), BOOL, (v))
#define SF(o, m, v) MV1((o), (m), CGFloat, (v))
#define SL(o, m, v) MV1((o), (m), long, (v))
#define SU(o, m, v) MV1((o), (m), unsigned long, (v))
#define NEW_DICT() MC("NSMutableDictionary", "new")
#define NEW_ARR() MC("NSMutableArray", "new")
#define NEW_SET() MC("NSMutableSet", "new")
#define MSET() MC("NSMutableSet", "set")
#define NEW_STR() MC("NSMutableString", "string")
#define EMPTY_ARR() MC("NSArray", "array")
#define RM_OBJ(c, o) S1((c), "removeObject:", (o))
#define IDX_OF(a, o)                                                     \
        ((a) ? MSG1(unsigned long, (a), "indexOfObjectIdenticalTo:", id, \
                    (o)) :                                               \
               (unsigned long)LONG_MAX)
#define STOP_PTR(fn, p)     \
        do {                \
                fn(p);      \
                (p) = NULL; \
        } while (0)
#define PBG(x) mak4_panel_bg_##x
#define SP(x) mak4_space_##x
#define ST(x) mak4_status_##x
#define MH(x) mak4_host_##x
#define PMOT(x) mak4_panel_motion_##x
#define RW CGRectGetWidth
#define RH CGRectGetHeight
#define RMINX CGRectGetMinX
#define RMINY CGRectGetMinY
#define RMAXX CGRectGetMaxX
#define RMAXY CGRectGetMaxY
#define TX_FLUSH() MV(CLS("CATransaction"), "flush")
#define MAINQ dispatch_get_main_queue()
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
#define FIRST first_obj
#define DGET dget
#define DSET dset
#define DDEL ddel
#define NSINT nsint
#define NSPTR nsptr
#define APPPID apppid
#define HOST_OV(s) mak4_overview_active(&(s)->overview)
#define HOST_BOT(s)                                          \
        (mak4_surface_config((s)->configuration).location == \
         MAK4_PANEL_LOCATION_BOTTOM)
#define HOST_CUR(s, t) (mak4_space_current((t), (s)->space_topology) != 0)
#define HOST_SURF(s, scr, fs) PBG(surface)((s)->configuration, (scr), (fs))
#define Q(x) sel_isEqual(cmd, sel_registerName(x))
#define FN(R, n, a, ...)     \
        R n a                \
        {                    \
                __VA_ARGS__; \
        }

FN(static id, new_obj, (Class cls),
   return cls ? MID(MID((id)cls, "alloc"), "init") : nil)
FN(static void, assign_owned, (id * slot, id v), id old = *slot; *slot = v;
   mak4_rel(old))
FN(static void, weak_release_async, (void *ctx), mak4_weak_release(ctx))
FN(static id, create_source_layouts, (void),
   Class cls = objc_lookUpClass("MAK4SourceLayouts");
   if (!cls) cls = mak4_source_layouts_stub.initializer(
	   (void *)&mak4_source_layouts_stub, 0);
   return new_obj(cls))
FN(static id, host_text_color, (HS * s),
   return mak4_surface_color(G(s->configuration, "text"),
                             MC("NSColor", "whiteColor")))
FN(static struct mak4_panel_config, host_popup_cfg, (HS * s, const SPT *t),
   return mak4_surface_config(PBG(presentation_config)(s->configuration,
                                                       t->fullscreen != 0)))
FN(static void, set_reveal, (HS * s, size_t i, double v),
   if (s->panel_reveals && i < s->panel_reveal_count) s->panel_reveals[i] = v)
FN(static void, clear_link, (id * slot), if (*slot) MV(*slot, "invalidate"),
   ASN(slot, nil))
FN(static void, pause_link, (id link), if (link) SB(link, "setPaused:", YES))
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
		RM_OBJ(s->unoccluded_windows, w);
	S1(w, "orderOut:", nil);
	PBG(set_visible)(w, NO);
}
FN(static void, host_stop_badges, (HS * s),
   if (s->badges) mak4_dock_badges_stop(s->badges), ASN(&s->badges, nil))
FN(static void, host_clear_links, (HS * s),
   clear_link(&s->floating_display_link);
   clear_link(&s->bottom_reveal_link);
   s->bottom_reveal_motion = (PM){ 0, 0, 0 })
FN(static pid_t, frontmost_pid, (void),
   return APPPID(MID(mak4_ws(), "frontmostApplication")))
static pid_t
host_finder_pid(HS *s)
{
	if (!s->finder_pid_valid)
		s->finder_pid = APPPID(FIRST(APPS("com.apple.finder"))),
		s->finder_pid_valid = YES;
	return s->finder_pid;
}
FN(static void, host_weak_run, (MW * w, void (^fn)(id owner)),
   id owner = mak4_weak_load(w);
   if (!owner) return; fn(owner); CFRelease(owner))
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
FN(static void, host_weak_try, (MW * w, const char *tag, void (^fn)(id owner)),
   host_weak_run(w, ^(id owner) {
     mak4_try_log(tag, ^{
       fn(owner);
     });
   }))
FN(static void, host_weak_try_rel,
   (MW * w, const char *tag, void (^fn)(id owner)), host_weak_try(w, tag, fn);
   mak4_weak_release(w))
static void
host_main_async(MW *weak_ref, const char *tag, void (^fn)(id owner))
{
	MW *w = mak4_weak_retain(weak_ref);
	dispatch_async(MAINQ, ^{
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
	  dispatch_async(MAINQ, ^{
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
		dispatch_source_t src = dispatch_source_create(
			DISPATCH_SOURCE_TYPE_TIMER, 0, 0, MAINQ);
		if (!src)
			return mak4_weak_release(wr), 0;
		dispatch_source_set_event_handler(src, ^{
		  host_weak_try(wr, tag, fn);
		});
		dispatch_source_set_cancel_handler(src, ^{
		  mak4_weak_release(wr);
		});
		*slot = src;
		dispatch_source_set_timer(src, when, DISPATCH_TIME_FOREVER,
		                          leeway);
		return dispatch_resume(src), 1;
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
FN(static CGRect, dict_rect, (id item, double dx),
   return CGRectMake(dx + DBL(G(item, "x")), DBL(G(item, "y")),
                     DBL(G(item, "width")), DBL(G(item, "height"))))
FN(static BOOL, host_has_active_float_anim, (HS * s),
   return PMOT(active)(s->floating_animation, NOW()) != 0 ||
          (s->floating_display_link &&
           !MB(s->floating_display_link, "isPaused")))
FN(static void, host_link_frame,
   (id self, id link, const char *tag, void (^fn)(void)),
   HS *s = host_state(self);
   if (!s->running || HOST_OV(s) || mak4_try_log(tag, fn))
           SB(link, "setPaused:", YES))
static void
ensure_panel_reveals(HS *s, size_t n)
{
	double *p;
	if (!s->panel_reveals)
		s->panel_reveal_cap = 0;
	if (n > s->panel_reveal_cap) {
		if (!(p = realloc(s->panel_reveals, n * sizeof(*p))))
			return (void)(s->panel_reveal_count = 0);
		s->panel_reveals = p, s->panel_reveal_cap = n;
	}
	if (n)
		memset(s->panel_reveals, 0, n * sizeof(*s->panel_reveals));
	s->panel_reveal_count = n;
}
FN(static void, milestone, (const char *name),
   const char *env = getenv("MAK4_TIMING");
   if (env && *env) fprintf(stderr, "panel host %6.1f ms %s\n",
                            (mak4_uptime() - host_started) * 1000.0, name))
FN(static void, host_need, (int cond, const char *reason),
   if (!cond) mak4_raise(NSGenericException,
                         reason ? reason : "Panel host error"))
static void __attribute__((format(printf, 2, 3)))
appendf(id mstr, const char *fmt, ...)
{
	char buf[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	S1(mstr, "appendString:", STR(buf));
}
FN(static SPT, space_target, (id window), SPT t = { 0 };
   return SP(binding)(window, &t), t)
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
	        CS(bg_err) ? CS(bg_err) : "unknown error");
	return NO;
}
static int
space_targets_match_frames(const SPT *a, size_t na, const SPT *b, size_t nb)
{
	size_t i;
	if (!SP(targets_equal)(a, na, b, nb))
		return 0;
	for (i = 0; i < na; i++)
		if (!CGRectEqualToRect(a[i].frame, b[i].frame))
			return 0;
	return 1;
}
static SPT *
copy_space_targets(id topology, size_t *count_out, BOOL active_only,
                   BOOL *deferred_out)
{
	size_t n = SP(targets)(topology, NULL, 0), i, out, keep = 0;
	SPT *t = n ? calloc(n, sizeof(*t)) : NULL;
	if (deferred_out)
		*deferred_out = NO;
	out = t ? SP(targets)(topology, t, n) : 0;
	if (active_only && out) {
		for (i = 0; i < out; i++)
			keep += SP(current)(&t[i], topology) != 0;
		if (keep && keep < out) {
			for (keep = 0, i = 0; i < out; i++)
				if (SP(current)(&t[i], topology))
					t[keep++] = t[i];
			out = keep;
			if (deferred_out)
				*deferred_out = YES;
		}
	}
	if (!out)
		free(t), t = NULL;
	return *count_out = out, t;
}
static BOOL
host_targets_changed(HS *s, SPT **out_t, size_t *out_n)
{
	size_t n = 0;
	SPT *t = copy_space_targets(s->space_topology, &n, NO, NULL);
	BOOL ch = n && !space_targets_match_frames(t, n, s->space_targets,
	                                           s->space_target_count);
	if (out_t)
		*out_t = t, *out_n = n;
	else
		free(t);
	return ch;
}
static id
desktop_key_in(const SPT *t, size_t n, id topology)
{
	size_t i;
	char key[48];
	for (i = 0; i < n; i++)
		if (!t[i].fullscreen && SP(current)(&t[i], topology))
			return SP(key)(&t[i], key), STR(key);
	return STR("");
}
static id
child_with_id(id parent, id identifier)
{
	id subs = parent ? MID(parent, "subviews") : nil;
	unsigned long i, n = CNT(subs);
	for (i = 0; i < n; i++)
		if (mak4_eq(MID(AT(subs, i), "identifier"), identifier))
			return AT(subs, i);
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
	return ADD(list, (id)p), CFRelease(p), YES;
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
static BOOL host_update_touching_impl(id, id),
	host_position_reveal_window(id, size_t, id, SPT, double);
static double host_status_total(id);
static id host_tray_layout(id);
FN(static int, host_cfg_floating, (HS * s),
   return mak4_surface_config(s->configuration).floating != 0)
static void
host_stop_dock_session(HS *s)
{
	STOP_PTR(mak4_dock_session_stop, s->dock_session);
	STOP_PTR(mak4_owner_watch_stop, s->dock_watch);
	s->dock_pid = 0, s->dock_ready = NO;
}
static void
clear_bottom_reveal_timer(HS *s)
{
	id *mons[2] = { &s->bottom_global_monitor, &s->bottom_local_monitor };
	size_t i;
	clear_link(&s->bottom_reveal_link);
	s->bottom_reveal_motion = (PM){ 0, 0, 0 };
	if (HOST_BOT(s) && s->panel_reveals)
		for (i = 0;
		     i < s->space_target_count && i < s->panel_reveal_count;
		     i++)
			if (s->space_targets[i].fullscreen)
				s->panel_reveals[i] = 0.0;
	for (i = 0; i < 2; i++)
		if (*mons[i])
			S1(CLS("NSEvent"), "removeMonitor:", *mons[i]),
				assign_owned(mons[i], nil);
}
static void
clear_display_reconfig(HS *s)
{
	if (s->display_reconfig_registered)
		CGDisplayRemoveReconfigurationCallback(
			host_display_reconfig_cb, s->display_reconfig_ctx),
			s->display_reconfig_registered = NO;
	if (s->display_reconfig_ctx)
		STOP_PTR(mak4_weak_release, s->display_reconfig_ctx);
}
static void
host_stop_handles(id self, BOOL post_layouts)
{
	HS *s = host_state(self);
	id vals = s->owner_exits ? MID(s->owner_exits, "allValues") : nil;
	unsigned long i, n = CNT(vals);
	STOP_PTR(mak4_menu_query_stop, s->fallback_query);
	host_stop_dock_session(s);
	host_stop_awaiting_dock(self);
	if (s->watching_applets)
		tray_applets_unwatch(), s->watching_applets = NO;
	STOP_PTR(ST(launches_stop), s->status_launches);
	STOP_PTR(ST(host_stop), s->tray_transport);
	for (i = 0; i < n; i++)
		mak4_owner_watch_stop(NSPTR(AT(vals, i)));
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
	STOP_PTR(ST(notice_stop), s->status_registrations);
	STOP_PTR(mak4_window_events_stop, s->window_events);
	STOP_PTR(mak4_window_moves_destroy, s->moves);
	STOP_PTR(mak4_reveal_events_stop, s->reveal_events);
	mak4_docking_clear(&s->docking);
	SP(clear)(&s->space_state);
}
FN(static void, disarm_measure_throttle, (HS * s),
   if (s->measure_throttle_source)
           dispatch_source_set_timer(s->measure_throttle_source,
                                     DISPATCH_TIME_FOREVER,
                                     DISPATCH_TIME_FOREVER, 0);
   s->measure_throttle_pending = NO)
FN(static BOOL, host_has_menu_surfaces, (HS * s, pid_t pid),
   return pid > 0 && CNT(DGET(s->menu_surfaces, INT(pid))) > 0)
static BOOL
host_coverage_eligible(HS *s, pid_t pid)
{
	id k = pid > 0 ? INT(pid) : nil, v;
	BOOL ok;
	if (!k)
		return NO;
	if ((v = DGET(s->elig_cache, k)))
		return FLG(v) != 0;
	ok = mak4_coverage_owner_eligible(pid) != 0;
	return DSET(s->elig_cache, k, mak4_boolean(ok)), ok;
}
FN(static BOOL, host_needs_moves, (HS * s),
   return (FLG(G(s->configuration, "integrated")) && host_cfg_floating(s)) ||
          mak4_coverage_needed((CFDictionaryRef)s->configuration) != 0)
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
	double now = NOW(), elapsed = now - s->measure_last_time;
	int64_t ns;
	if (!s->running)
		return;
	if (s->measure_last_time <= 0.0 ||
	    elapsed >= HOST_MEASURE_THROTTLE_SEC)
		return disarm_measure_throttle(s),
		       host_fire_move_measure(owner, s, now);
	if (s->measure_throttle_pending)
		return;
	ns = (int64_t)((HOST_MEASURE_THROTTLE_SEC - elapsed) *
	               (double)NSEC_PER_SEC);
	if (!arm_timer(&s->measure_throttle_source, s->weak_self,
	               "throttledMeasure", ns, 4 * NSEC_PER_MSEC, ^(id o) {
			 HS *hs = host_state(o);
			 if (hs->running && hs->measure_throttle_pending)
				 disarm_measure_throttle(hs),
					 host_fire_move_measure(o, hs, NOW());
		       }))
		return host_fire_move_measure(owner, s, now);
	s->measure_throttle_pending = YES;
}
static void
host_sync_moves(id self, HS *s)
{
	MW *w = s->weak_self;
	(void)self;
	if (!s->running || !host_needs_moves(s))
		STOP_PTR(mak4_window_moves_destroy, s->moves);
	else if (!s->moves)
		s->moves = mak4_window_moves_create(^{
		  host_weak_try(w, "windowMoves", ^(id o) {
		    host_window_moves(o);
		  });
		}),
		host_watch_running_apps(s);
}
FN(
	static void, clear_observers, (HS * s), unsigned long i,
	n = CNT(s->observers);
	for (i = 0; i < n; i++) {
		id pair = AT(s->observers, i);
		S1(AT(pair, 0), "removeObserver:", AT(pair, 1));
	} ASN(&s->observers, nil))
FN(static void, reset_floating_motion, (HS * s),
   double base = host_cfg_floating(s) ? 1.0 : 0.0;
   s->floating_animation = (PM){ base, base, 0 }, PBG(set_floatingness)(base))
static void
host_dealloc(id self, SEL cmd)
{
	HS *s = host_state(self);
	size_t i;
	host_teardown_popups(self);
	if (s->weak_self)
		objc_storeWeak(&s->weak_self->target, nil),
			dispatch_async_f(MAINQ, s->weak_self,
			                 weak_release_async),
			s->weak_self = NULL;
	clear_link(&s->floating_display_link);
	host_cancel_status_startup_watch(self), clear_observers(s),
		host_stop_badges(s);
	if (s->fs_pool)
		host_close_windows(self, MID(s->fs_pool, "allValues"), NO),
			MV(s->fs_pool, "removeAllObjects");
	host_stop_handles(self, NO), MH(state_clear)(&s->host_state);
	free(s->space_targets), free(s->panel_reveals), free(s->last_layouts);
	for (i = 0; i < LEN(host_slot_offs); i++)
		ASN((char *)s + host_slot_offs[i], nil);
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
		OF(tray_surfaces), OF(tray_pixels),   OF(status_rebinds),
		OF(owner_exits),   OF(menu_surfaces), OF(fs_pool),
		OF(elig_cache)
	};
	HS *s;
	id config, path;
	char resolved[PATH_MAX], legacy[PATH_MAX];
	size_t i, nkeys = menubar_only ? 1 : 2;
	(void)cmd;
	if (!(self = MSUPER(id, self, objc_getClass("NSObject"),
	                    sel_registerName("init"))))
		return nil;
	s = host_state(self), s->weak_self = mak4_weak_new(self);
	mak4_popup_session_init(&s->popup_session, &host_popup_ops,
	                        sizeof(struct panel_popup_target), self);
	config =
		configuration ? MID(configuration, "mutableCopy") : NEW_DICT();
	s->menubar_only = menubar_only, ASN(&s->root, root);
	for (i = 0; i < nkeys; i++) {
		if (!(path = mak4_get_string(config, assets[i].k)))
			path = mak4_asset_dir(mak4_fsrep(root), assets[i].r,
			                      resolved, sizeof(resolved)) ?
			               STR(resolved) :
			               STR(assets[i].d);
		host_need(K(path, "NSString") && SLEN(path) > 0,
		          "theme asset directory must be a path");
		path = STR(mak4_asset_path(mak4_fsrep(path), legacy,
		                           sizeof(legacy)));
		PUT(config, assets[i].k,
		    MB(path, "isAbsolutePath") ?
		            path :
		            MSG1(id, root,
		                 "stringByAppendingPathComponent:", id, path));
	}
	assign_owned(&s->configuration, config), reset_floating_motion(s);
	if (!menubar_only)
		ASN(&s->model, mak4_dock_items_create());
	assign_owned(&s->windows, NEW_ARR()),
		ASN(&s->background, PBG(create)());
	s->coordinates_status = YES;
	ASN(&s->fade_sources, mak4_fade_sources_create());
	assign_owned(&s->source_layouts, create_source_layouts());
	for (i = 0; i < LEN(dict_offs); i++)
		assign_owned((id *)((char *)s + dict_offs[i]), NEW_DICT());
	ASN(&s->unoccluded_windows,
	    MSG1(id, CLS("NSHashTable"),
	         "hashTableWithOptions:", unsigned long, PTR_WEAK_POINTER));
	return self;
}
FN(static id, host_init_root_cfg, (id self, SEL cmd, id root, id cfg),
   return host_init_root_cfg_menubar(self, cmd, root, cfg, NO))
FN(static BOOL, host_bool_get, (id self, SEL cmd), HS *s = host_state(self);
   return Q("overviewActive")    ? HOST_OV(s) != 0 :
          Q("menubarOnly")       ? s->menubar_only :
          Q("coordinatesStatus") ? s->coordinates_status :
                                   s->owns_session_endpoint)
static void host_apply_docking(id, BOOL);
static void
host_bool_set(id self, SEL cmd, BOOL v)
{
	HS *s = host_state(self);
	if (Q("setCoordinatesStatus:"))
		s->coordinates_status = v != 0;
	else if (Q("setOwnsSessionEndpoint:"))
		s->owns_session_endpoint = v != 0;
	else if (host_cfg_floating(s) && mak4_docking_touch(&s->docking, v))
		host_apply_docking(self, v);
}
FN(static id, host_composition_in, (id w),
   return w ? child_with_id(MID(w, "contentView"), STR("mak4.panel-body")) :
              nil)
static char fallback_left_key;
FN(static id, host_fallback_in, (id w),
   return w ? mak4_assoc(w, &fallback_key) : nil)
FN(static void, set_layer_view, (id v), SB(v, "setWantsLayer:", YES);
   SL(v, "setLayerContentsRedrawPolicy:", REDRAW_ON_SET_NEEDS_DISPLAY))
FN(static id, make_layer_view, (CGRect f, const char *ident),
   id v = MSG1(id, MID(CLS("NSView"), "alloc"), "initWithFrame:", CGRect, f);
   if (ident) S1(v, "setIdentifier:", STR(ident)); set_layer_view(v); return v)
static void
host_foreach_win_rv(id win, void (^fn)(id v))
{
	Class rv_cls = mak4_remote_surface_view_class();
	id comp = host_composition_in(win),
	   subs = comp ? MID(comp, "subviews") : nil;
	unsigned long i, n = CNT(subs);
	for (i = 0; i < n; i++)
		if (ISCLS(AT(subs, i), rv_cls))
			fn(AT(subs, i));
}
FN(static void, host_foreach_rv, (HS * s, void (^fn)(id v)), unsigned long i,
   n = CNT(s->windows);
   for (i = 0; i < n; i++) host_foreach_win_rv(AT(s->windows, i), fn))
static id
host_ensure_fallback_in(id self, id window)
{
	HS *s = host_state(self);
	id fb = host_fallback_in(window), comp, fn, fg, ln;
	if (fb || !window || !(comp = host_composition_in(window)))
		return fb;
	fb = MSG1(id, MID((id)mak4_ax_menu_view_class(), "alloc"),
	          "initWithFrame:", CGRect, mak4_bounds(comp));
	set_layer_view(fb), mak4_setassoc(window, &fallback_key, fb);
	fn = G(s->configuration, "fontSize");
	S1(fb, "setFont:",
	   MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat,
	        fmin(fmax(fn ? DBL(fn) : 14.0, 8.0), 32.0)));
	fg = host_text_color(s), S1(fb, "setForeground:", fg);
	S1(fb, "setPanelAssets:", G(s->configuration, "panelAssets"));
	S1(fb, "setHighlightedText:", mak4_applet_hover_foreground(fg));
	ln = mak4_assoc(window, &fallback_left_key);
	SF(fb, "setContentLeft:", ln ? DBL(ln) : 0.0);
	host_bind_popup_prepare(fb, s->weak_self, MAK4_PS_MENU);
	return S1(comp, "addSubview:", fb), CFRelease(fb), fb;
}
static void
host_apply_fallback_win(id self, HS *s, id win, const SPT *target, pid_t pid,
                        BOOL allow_front)
{
	char tkey[48];
	pid_t owner;
	id fb;
	SP(key)(target, tkey);
	if ((owner = SP(owner)(&s->space_state, tkey)) <= 0 && allow_front)
		owner = SP(front)(&s->space_state, tkey);
	if (owner != pid)
		return;
	fb = host_ensure_fallback_in(self, win);
	if (fb && (allow_front || !MB(fb, "showsOwner")))
		S1(fb, "showItems:",
		   s->fallback_items ? s->fallback_items : EMPTY_ARR()),
			MV1(fb, "setOwner:", pid_t, pid);
}
static id
host_view_in(id self, SEL cmd, id window)
{
	id comp = host_composition_in(window),
	   subs = comp ? MID(comp, "subviews") : nil;
	Class pv_cls = mak4_panel_preview_class();
	unsigned long i, n = CNT(subs);
	for ((void)self, (void)cmd, i = 0; i < n; i++)
		if (ISCLS(AT(subs, i), pv_cls))
			return AT(subs, i);
	return nil;
}
static id
host_current_window(id self, SPT *out)
{
	HS *s = host_state(self);
	unsigned long i, n = CNT(s->windows);
	for (i = 0; i < n; i++) {
		id w = AT(s->windows, i);
		SPT t = space_target(w);
		if (HOST_CUR(s, &t))
			return (out ? (*out = t, (void)0) : (void)0), w;
	}
	return nil;
}
FN(static id, host_surface_port, (id map, pid_t pid),
   id f = FIRST(DGET(map, INT(pid))), p = f ? G(f, "port") : nil;
   return K(p, "NSString") ? p : nil)
static double *
host_copy_poses_at(id self, double now)
{
	HS *s = host_state(self);
	double *poses = s->space_target_count ?
	                        calloc(s->space_target_count, sizeof(*poses)) :
	                        NULL;
	if (poses)
		MH(poses)(&s->docking, s->space_targets, s->space_target_count,
		          s->floating_animation, now, host_cfg_floating(s),
		          poses);
	return poses;
}
static void
host_close_windows(id self, id windows, BOOL finish_menu)
{
	HS *s = host_state(self);
	unsigned long i, n = CNT(windows);
	for (i = 0; i < n; i++) {
		id w = AT(windows, i), fb = host_fallback_in(w), v, ta;
		if (s->unoccluded_windows)
			RM_OBJ(s->unoccluded_windows, w);
		if (fb)
			MV1(fb, "setPopupPrepare:", void (^)(pid_t, uint64_t),
			    nil),
				MV(fb, "clear");
		if (finish_menu && fb)
			MV(fb, "finishMenuWork");
		else if (!finish_menu)
			S1(w, "setIdentifier:", nil);
		host_foreach_win_rv(w, ^(id rv) {
		  MV1(rv, "setPopupPrepare:", void (^)(pid_t, uint64_t), nil);
		  MV1(rv, "setPopupOpen:", BOOL(^)(id, double), nil);
		});
		if ((v = host_view_in(self, NULL, w))) {
			if ((ta = MID(v, "taskApplet")))
				MV1(ta, "setPopupOpen:", BOOL(^)(id, double),
				    nil),
					MV1(ta,
					    "setPopupPrepare:", void (^)(id),
					    nil);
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
	if (HOST_BOT(s)) {
		if (G(s->configuration, "fullscreenReveal") &&
		    !FLG(G(s->configuration, "fullscreenReveal")))
			return 0.0;
		v = fmin(
			fmax(PMOT(value)(s->bottom_reveal_motion, NOW()), 0.0),
			1.0);
		if (s->bottom_reveal_motion.target > 0.0)
			v = fmax(v, 1e-6);
		return isfinite(v) && v > 0.0 ? v : 0.0;
	}
	SP(key)(&target, key);
	v = SP(reveal_default)(&s->space_state, key, target.space,
	                       refresh ? 1 : 0, 0.0);
	return isfinite(v) && v > 0.0 ? v : 0.0;
}
FN(static void, host_refresh_mat, (id w),
   mak4_panel_material_refresh(MID(w, "contentView")))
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
	PBG(set_visible)(window, want && on_space);
	visible = mak4_visible(window);
	if (!want) {
		if (s->unoccluded_windows)
			RM_OBJ(s->unoccluded_windows, window);
		if (!visible)
			return NO;
		return defer_order && order_out ? ADD(order_out, window) :
		                                  host_order_out(self, window),
		       YES;
	}
	if (visible)
		return NO;
	if (defer_order && order_in)
		ADD(order_in, window);
	else {
		host_refresh_mat(window), MV(window, "displayIfNeeded"),
			TX_FLUSH(), MV(window, "orderFrontRegardless");
		if (on_space && s->unoccluded_windows)
			ADD(s->unoccluded_windows, window);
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
	if (mak4_panel_input_region((uint32_t)wnum,
	                            CGRectMake(RMINX(body),
	                                       RH(wf) - RMAXY(body), RW(body),
	                                       RH(body))))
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
		    !(screen = FIRST(mak4_screens())))
			return;
		ASN(slot, MSG2(id, screen, "displayLinkWithTarget:selector:",
		               id, self, SEL, sel_registerName(sel)));
		MV2(*slot, "addToRunLoop:forMode:", id,
		    MC("NSRunLoop", "mainRunLoop"), id, NSRunLoopCommonModes);
	}
	SB(*slot, "setPaused:", NO);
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
	target = space_target(window), idx = IDX_OF(s->windows, window);
	if (target.fullscreen) {
		BOOL on_space = HOST_CUR(s, &target);
		double rv = s->panel_reveals && idx < s->panel_reveal_count ?
		                    s->panel_reveals[idx] :
		                    0.0;
		if (!on_space || !(isfinite(rv) && rv > 0.0)) {
			set_reveal(s, idx, 0.0);
			if (host_set_vis(self, window, &target, on_space, 0.0))
				SP(reveals_invalidate)(&s->space_state),
					host_post_source_layouts(self);
			return;
		}
	}
	visible = mak4_visible(window) &&
	          (MSG(unsigned long, window, "occlusionState") &
	           OCCLUSION_VISIBLE) != 0;
	if (visible == (HAS(s->unoccluded_windows, window) != 0))
		return;
	PBG(set_visible)(window, visible);
	if (visible) {
		ADD(s->unoccluded_windows, window);
		if (!target.fullscreen)
			host_refresh_mat(window), TX_FLUSH();
	} else
		RM_OBJ(s->unoccluded_windows, window);
}
static id
host_fade_windows(id self, SEL cmd)
{
	HS *s = host_state(self);
	id res = NEW_STR();
	uint64_t current = 0;
	unsigned long i, n = CNT(s->windows);
	for ((void)cmd, i = 0; i < n; i++) {
		id window = AT(s->windows, i);
		SPT target = space_target(window);
		if (s->space_target_count &&
		    target.display == s->space_targets[0].display &&
		    HOST_CUR(s, &target))
			current = target.parent;
		appendf(res, "%u %llu\n", (uint32_t)mak4_winnum(window),
		        (unsigned long long)target.parent);
	}
	if (s->running)
		S1(res, "appendString:",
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
	id report = NEW_STR();
	double *poses = host_copy_poses_at(self, NOW());
	id first_scr = FIRST(mak4_screens());
	CGFloat top = first_scr ? RMAXY(mak4_frame(first_scr)) : 0.0;
	unsigned long i, nwin = CNT(s->windows), nscr = CNT(s->screens);
	(void)cmd;
	appendf(report,
	        "PASS: panel host replies; pid=%d space=%llu front=%d "
	        "overview=%d\n",
	        getpid(), (unsigned long long)mak4_native_space(),
	        frontmost_pid(), HOST_OV(s));
	if (!s->menubar_only) {
		id docks = APPS("com.apple.dock");
		appendf(report,
		        "  nativeDock=%s pid=%d replacement=%s "
		        "appDockMenus=%zu\n",
		        CNT(docks) ? "running" : "stopped",
		        APPPID(FIRST(docks)),
		        s->dock_ready ? "retired" : "pending",
		        mak4_app_menu_port_count());
	}
	appendf(report, "  animationFrames=%lu animationMaxMs=%.3f\n",
	        s->animation_frames, s->animation_max * 1000.0);
	for (i = 0; i < nwin && i < nscr && i < s->space_target_count; i++) {
		id window = AT(s->windows, i), scr = AT(s->screens, i), view;
		uint32_t display = mak4_screen_display(scr);
		CGRect win_frame = mak4_frame(window);
		SPT t = s->space_targets[i];
		struct mak4_surface surf =
			mak4_surface_for(s->configuration, mak4_frame(scr),
			                 t.fullscreen, poses ? poses[i] : 0.0);
		__block unsigned long tray_l = 0, menu_l = 0, raster_l = 0,
				      applet_l = 0;
		id trays = NEW_STR();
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
		        RSTR(win_frame), poses ? poses[i] : -1.0,
		        surf.thickness, mak4_native_menubar_height(display),
		        (int)s->docked, s->dockings, s->coverage_notices,
		        mak4_window_moves_count(s->moves), s->snapshots);
		host_foreach_win_rv(window, ^(id child) {
		  id cid = MID(child, "identifier");
		  if (PREFIX(cid, "tray/")) {
			  CGRect f = view_screen_rect(window, child);
			  const char *sh;
			  tray_l++;
			  raster_l += (MID(child, "pixels") != nil);
			  applet_l += MB(child, "hasAppletLayer") != 0;
			  appendf(trays, " %s={%g,%g %gx%g}", CS(cid),
				  f.origin.x, top - RMAXY(f), f.size.width,
				  f.size.height);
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
		        CS(trays));
		view = host_view_in(self, NULL, window);
		if (!s->menubar_only)
			appendf(report, "tasks=%s ",
			        RSTR(view ? MRECT(view, "tasksFrame") :
			                    CGRectZero));
		appendf(report, "menuStart=%g statusWidth=%g trayRight=%g",
		        view ? MD(view, "menuStart") : 0.0,
		        host_status_total(self),
		        win_frame.origin.x +
		                (view ? MD(view, "trayRight") : 0.0));
		if (!s->menubar_only) {
			id ta = view ? MID(view, "taskApplet") : nil;
			id btns = ta ? MID(ta, "taskButtons") : nil;
			unsigned long k, nbtn = CNT(btns);
			for (k = 0; k < nbtn; k++) {
				id btn = AT(btns, k),
				   irv = MSG1(id, btn, "valueForKey:", id,
				              STR("iconRect"));
				appendf(report, " [%s icon=%s]",
				        RSTR(mak4_frame(btn)),
				        RSTR(irv ? MRECT(irv, "rectValue") :
				                   CGRectZero));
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
	id written = NEW_STR();
	id empty = MC("NSDictionary", "dictionary");
	unsigned long i, n = CNT(s->windows);
	char name[64];
	(void)cmd;
	MSG4(BOOL, MC("NSFileManager", "defaultManager"),
	     "createDirectoryAtPath:withIntermediateDirectories:"
	     "attributes:error:",
	     id, directory, BOOL, YES, id, nil, id *, NULL);
	for (i = 0; i < n; i++) {
		id content = MID(AT(s->windows, i), "contentView"), path, png;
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
			appendf(written, "%s %ldx%ld px for %s\n", CS(path),
			        ML(rep, "pixelsWide"), ML(rep, "pixelsHigh"),
			        CS(NSStringFromSize(bounds.size)));
	}
	return written;
}
FN(static void, host_display_reconfig_cb,
   (CGDirectDisplayID display, CGDisplayChangeSummaryFlags flags, void *ctx),
   if ((void)display, !(flags & kCGDisplayBeginConfigurationFlag))
           host_main_async(ctx, "displayReconfig", ^(id owner) {
	     if (host_state(owner)->running)
		     host_dismiss_active_popup(owner),
			     host_schedule_build_windows(owner);
	   }))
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
	if (hide)
		host_order_out(self, w), SL(w, "setLevel:", 0L);
	else {
		SL(w, "setLevel:", MAK4_PANEL_BG_LEVEL);
		if (s->unoccluded_windows)
			RM_OBJ(s->unoccluded_windows, w);
	}
}
static void
host_sync_current_panels(id self, BOOL apply_vis, pid_t front, pid_t finder)
{
	HS *s = host_state(self);
	id cur = MC("NSMutableIndexSet", "new");
	unsigned long nwin = CNT(s->windows);
	size_t i;
	ensure_panel_reveals(s, s->space_target_count);
	for (i = 0; i < s->space_target_count; i++) {
		BOOL active = HOST_CUR(s, &s->space_targets[i]);
		double rv = host_effective_reveal(s, i, active, 1);
		if (active)
			SU(cur, "addIndex:", i);
		set_reveal(s, i, rv);
		if (apply_vis && i < nwin)
			host_set_vis(self, AT(s->windows, i),
			             &s->space_targets[i], active, rv);
		else if (!apply_vis) {
			char key[48];
			SP(key)(&s->space_targets[i], key);
			SP(select_owner)(&s->space_state, key,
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
	struct mak4_surface surface =
		HOST_SURF(s, target.screen, target.fullscreen != 0);
	MW *weak_host = s->weak_self;
	id window =
		MSG4(id, MID(CLS("NSPanel"), "alloc"),
		     "initWithContentRect:styleMask:backing:defer:", CGRect,
		     surface.window, unsigned long,
		     STYLE_BORDERLESS | STYLE_NONACTIVATING, unsigned long,
		     BACKING_BUFFERED, BOOL, NO);
	id clip, comp, view, body_config, ta;
	size_t bi;
	S1(window, "setIdentifier:", STR("mak4.panel"));
	SL(window, "setAnimationBehavior:", 2L);
	for (bi = 0; bi < LEN(wbools); bi++)
		SB(window, wbools[bi], NO);
	SB(window, "setAcceptsMouseMovedEvents:", YES);
	S1(window, "setBackgroundColor:", MC("NSColor", "clearColor"));
	SL(window, "setLevel:", MAK4_PANEL_BG_LEVEL);
	SP(bind)(window, &target), milestone("panel window bound");
	clip = make_layer_view(
		CGRectMake(0, 0, RW(surface.window), RH(surface.window)),
		NULL);
	comp = make_layer_view(
		CGRectMake(0, 0, RW(surface.frame), surface.thickness),
		"mak4.panel-body");
	S1(clip, "addSubview:", comp);
	view = MSG2(id, MID((id)mak4_panel_preview_class(), "alloc"),
	            "initWithRoot:model:", id, s->root, id, s->model);
	milestone("panel preview initialized"), set_layer_view(view);
	SB(view, "setDrawsChrome:", YES), SB(view, "setDrawsBackground:", NO);
	mak4_setframe(view, mak4_bounds(comp));
	S1(view, "setAccessibilityLabel:", STR("Panel"));
	body_config = MID(s->configuration, "mutableCopy");
	PUT(body_config, "floating", mak4_boolean(0));
	S1(view, "setSurfaceConfiguration:", body_config),
		CFRelease(body_config);
	MV1(view, "setTrayChanged:", void (^)(void), ^{
	  host_weak_run(weak_host, ^(id owner) {
	    if (!PMOT(active)(host_state(owner)->floating_animation, NOW()))
		    host_schedule_reveal_measure(owner);
	  });
	});
	SU(view, "setAutoresizingMask:", AUTORESIZE_NONE);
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
	S1(comp, "addSubview:", view), S1(window, "setContentView:", clip);
	host_update_popup_edge(self, window, target, surface,
	                       target.fullscreen ? 0.0 : 1.0);
	if (s->fallback_pid > 0)
		host_apply_fallback_win(self, s, window, &target,
		                        s->fallback_pid, YES);
	MV(view, "start"), milestone("panel preview started");
	return CFRelease(view), CFRelease(comp), CFRelease(clip), window;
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
		ASN(&s->space_topology, mak4_native_managed_displays());
	SP(reveals_reset)(&s->space_state);
	if (!(targets = copy_space_targets(s->space_topology, &ntargets,
	                                   active_only, &deferred))) {
		fprintf(stderr, "Panel: native menu-Space topology "
		                "unavailable; awaiting display update\n");
		return;
	}
	s->lazy_desktop_pending = active_only ? deferred : NO;
	host_clear_links(s), mak4_cancel_source(&s->reveal_settle_source);
	previous = s->windows ? MID(s->windows, "mutableCopy") : NEW_ARR();
	assign_owned(&s->windows, NEW_ARR()), ASN(&s->presentation_key, nil);
	free(s->space_targets), s->space_targets = targets,
				s->space_target_count = ntargets;
	expanded = NEW_ARR(), live_spaces = NEW_SET();
	for (i = 0; i < ntargets; i++) {
		char key[48];
		ADD(expanded, s->space_targets[i].screen);
		SP(key)(&s->space_targets[i], key), ADD(live_spaces, STR(key));
	}
	SP(retain)(&s->space_state, &s->docking, (CFSetRef)live_spaces);
	CFRelease(live_spaces);
	if (!active_only && !s->fronts_seeded)
		SP(seed_fronts)(&s->space_state, s->space_topology),
			s->fronts_seeded = YES;
	assign_owned(&s->screens, expanded);
	for (i = 0; i < ntargets; i++) {
		SPT target = s->space_targets[i];
		id existing = nil, fs_cand = nil, window, dkey;
		BOOL reused_fs = NO, from_pool = NO;
		unsigned long j, nprev = CNT(previous);
		for (j = 0; j < nprev; j++) {
			id cand = AT(previous, j);
			SPT bound = space_target(cand);
			if (SP(targets_equal)(&bound, 1, &target, 1)) {
				existing = cand;
				break;
			}
			if (!fs_cand && target.fullscreen &&
			    bound.fullscreen &&
			    bound.display == target.display)
				fs_cand = cand;
		}
		if (!existing && fs_cand)
			existing = fs_cand, reused_fs = YES;
		if (!existing && target.fullscreen && s->fs_pool &&
		    (existing =
		             DGET(s->fs_pool, (dkey = INT(target.display)))))
			CFRetain(existing), DDEL(s->fs_pool, dkey),
				reused_fs = from_pool = YES;
		if (existing) {
			if (reused_fs)
				host_recycle_fs_window(self, s, existing, NO);
			SP(bind)(existing, &target), ADD(s->windows, existing);
			if (from_pool)
				CFRelease(existing);
			else
				S1(previous,
				   "removeObjectIdenticalTo:", existing);
			continue;
		}
		window = host_make_panel_window(self, target);
		ADD(s->windows, window), CFRelease(window);
	}
	to_close = mak4_arr();
	for (p = 0, nleft = CNT(previous); p < nleft; p++) {
		id w = AT(previous, p), dkey;
		SPT bound = space_target(w);
		if (bound.fullscreen && s->fs_pool &&
		    !DGET(s->fs_pool, (dkey = INT(bound.display))))
			host_recycle_fs_window(self, s, w, YES),
				DSET(s->fs_pool, dkey, w);
		else
			ADD(to_close, w);
	}
	host_close_windows(self, to_close, NO), CFRelease(previous);
	poses = host_copy_poses_at(self, NOW());
	if (!host_bg_update(s, poses, "background update"))
		return free(poses);
	free(poses), milestone("panel backgrounds updated");
	ensure_panel_reveals(s, ntargets);
	cur_panels = MC("NSMutableIndexSet", "new");
	s->input_regions_deferred = YES;
	for (i = 0; i < CNT(s->windows) && i < s->space_target_count; i++) {
		id w = AT(s->windows, i);
		SPT t = s->space_targets[i];
		BOOL cur = HOST_CUR(s, &t);
		double rv = host_effective_reveal(s, i, cur, 1);
		if (cur)
			SU(cur_panels, "addIndex:", i);
		set_reveal(s, i, rv);
		if (t.fullscreen)
			host_position_reveal_window(self, i, w, t, rv),
				host_set_vis(self, w, &t, cur, rv);
		else
			PBG(set_visible)(w, cur && mak4_visible(w));
	}
	assign_owned(&s->current_panels, cur_panels);
	host_sync_reveal_settle(self);
	host_publish_fade_windows(self, NULL), s->appearance_switch = YES;
	host_schedule_measure(self);
}
FN(static void, host_build_windows, (id self, SEL cmd), (void)cmd;
   host_build_windows_impl(self, NO, YES))
FN(static id, host_current_desktop, (id self), HS *s = host_state(self);
   return desktop_key_in(s->space_targets, s->space_target_count,
                         s->space_topology))
FN(static BOOL, host_prefers_floating_applets, (id self, id window),
   HS *s = host_state(self);
   SPT t = space_target(window); char key[48]; SP(key)(&t, key);
   return !t.fullscreen && !mak4_docking_saved(&s->docking, key) &&
          host_popup_cfg(s, &t).floating)
static void
host_adopt_desktop(id self, SEL cmd, id key)
{
	HS *s = host_state(self);
	const char *ks = CS(key);
	BOOL empty = !ks || !*ks;
	double tgt;
	if ((void)cmd,
	    !mak4_docking_adopt(&s->docking, empty ? "" : ks) && !empty)
		return;
	s->docked = empty || s->docking.docked != 0,
	PBG(set_docked)(s->docked);
	tgt = (empty || !host_cfg_floating(s) || s->docked) ? 0.0 : 1.0;
	s->floating_animation = (PM){ tgt, tgt, 0 },
	PBG(set_floatingness)(tgt);
	pause_link(s->floating_display_link);
}
static void
host_apply_docking(id self, BOOL touching)
{
	HS *s = host_state(self);
	s->docked = s->docking.docked != 0, PBG(set_docked)(s->docked);
	s->dockings++, PMOT(retarget)(&s->floating_animation, touching, NOW());
	if (s->appearance_switch)
		PMOT(settle)(&s->floating_animation, touching);
}
FN(static double, host_reveal_shift,
   (struct mak4_panel_config config, double thickness, double reveal),
   double tr = mak4_reveal_travel(isfinite(reveal) && reveal > 0.0 ? reveal :
                                                                     0.0,
                                  thickness, 0, 0, 0);
   return config.location == MAK4_PANEL_LOCATION_BOTTOM ? -tr : tr)
static void
host_update_popup_edge(id self, id window, SPT target,
                       struct mak4_surface surface, double reveal)
{
	HS *s = host_state(self);
	struct mak4_panel_config cfg;
	BOOL fl;
	double shift, sp;
	CGFloat edge;
	id view, ta;
	if (!window || !target.screen)
		return;
	cfg = host_popup_cfg(s, &target);
	fl = host_prefers_floating_applets(self, window);
	sp = fl ? (double)MAK4_PANEL_LARGE_SPACING : 0.0;
	shift = target.fullscreen || reveal < 1.0 ?
	                host_reveal_shift(cfg, surface.thickness, reveal) :
	                0.0;
	edge = (cfg.location == MAK4_PANEL_LOCATION_BOTTOM ?
	                RMAXY(surface.frame) :
	                RMINY(surface.frame)) +
	       shift;
	mak4_panel_popup_set(window, edge, sp);
	if ((view = host_view_in(self, NULL, window)) &&
	    (ta = MID(view, "taskApplet")))
		SF(ta, "setPopupEdge:", edge), SF(ta, "setPopupSpacing:", sp);
}
static BOOL
host_position_reveal_window(id self, size_t i, id win, SPT target,
                            double amount)
{
	HS *s = host_state(self);
	struct mak4_surface surface =
		HOST_SURF(s, target.screen, target.fullscreen != 0);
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
	right = MD(view, "trayRight"), items = host_tray_layout(self);
	for (i = 0, n = CNT(items); i < n; i++) {
		id item = AT(items, i), key = G(item, "key"),
		   child = key ? child_with_id(comp, key) : nil;
		if (child && ISCLS(child, rv_cls))
			mak4_set_frame_if(child, dict_rect(item, right));
	}
}
static void
host_flush_deferred_input_regions(id self)
{
	HS *s = host_state(self);
	unsigned long i, n = CNT(s->windows);
	if (!s->input_regions_deferred)
		return;
	for (s->input_regions_deferred = NO, i = 0;
	     i < n && i < s->space_target_count; i++) {
		id w = AT(s->windows, i), comp = host_composition_in(w);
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
		s->last_layouts = p, s->last_layout_cap = nwin, changed = YES;
	}
	for (i = 0; i < nwin; i++) {
		id w = AT(s->windows, i);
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
	return s->last_layout_count = nwin, s->last_layouts_valid = YES,
	       changed;
}
static void
host_layout_panels_impl(id self, double now, BOOL anim_only)
{
	HS *s = host_state(self);
	double started = now, display_time = 0, content_time = 0,
	       remote_time = 0;
	double *poses = host_copy_poses_at(self, started);
	double current = PBG(floatingness)(), bg_end, commit_start;
	BOOL animating =
		anim_only || PMOT(active)(s->floating_animation, started) != 0;
	BOOL active_only = !anim_only && s->move_measure;
	id key, order_in = anim_only ? nil : mak4_arr();
	id order_out = anim_only ? nil : mak4_arr();
	unsigned long i, nwin = CNT(s->windows), nscr = CNT(s->screens);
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
				host_layout_panels_impl(self, NOW(), NO);
				return;
			}
			if (!host_bg_update(s, poses,
			                    "layout background update"))
				return free(poses),
				       PBG(set_floatingness)(current),
				       mak4_tx_commit();
		}
		ASN(&s->presentation_key, key);
	}
	bg_end = NOW();
	for (i = 0; i < nwin && i < nscr && i < s->space_target_count; i++) {
		id window = AT(s->windows, i), comp, view, fb, ta;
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
		PBG(set_floatingness)(target.fullscreen ? 0.0 :
		                      poses             ? poses[i] :
		                                          current);
		if (!anim_only)
			input_changed = host_position_reveal_window(
				self, i, window, target, reveal);
		if (!(comp = host_composition_in(window)))
			goto apply_vis;
		t0 = NOW();
		body = MSG1(CGRect, s->background,
		            "panelFrameAtIndex:", size_t, i);
		if (CGRectIsEmpty(body)) {
			struct mak4_surface sf;
			CGRect bf;
			if (anim_only)
				continue;
			sf = HOST_SURF(s, AT(s->screens, i),
			               target.fullscreen != 0);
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
				HOST_SURF(s, AT(s->screens, i),
				          target.fullscreen != 0),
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
		SP(key)(&target, target_key);
		owner = SP(owner)(&s->space_state, target_key);
		if ((ta = MID(view, "taskApplet"))) {
			S1(ta, "setActivePID:", INT(owner));
			if (!anim_only)
				SF(ta, "setPopupEdge:",
				   mak4_panel_popup_edge(window)),
					SF(ta, "setPopupSpacing:",
					   mak4_panel_popup_spacing(window));
			SB(ta, "setTopEdge:", !HOST_BOT(s));
		}
		fb = host_fallback_in(window);
		SF(view, "setMenuEnd:",
		   MH(menu_end_get)(&s->host_state, owner, &menu_end) ?
		           menu_end :
		           (fb ? MD(fb, "menuEnd") : 0.0));
		SF(view, "setStatusWidth:",
		   target.display == s->space_targets[0].display ?
		           host_status_total(self) :
		           0.0);
		MV(view, "layoutSubtreeIfNeeded");
		content_time += NOW() - t0;
		t0 = NOW();
		if (anim_only)
			host_reposition_remote_tray(self, window);
		else
			host_layout_remote_tray(self, window);
		host_layout_remote_menu(self, window, owner);
		remote_time += NOW() - t0;
		if ((fb = host_fallback_in(window))) {
			ff = cbounds;
			ff.origin.x =
				MD(view, "menuStart") - MD(fb, "contentLeft");
			ff.size.width = fmax(0.0, (double)RMAXX(cbounds) -
			                                  ff.origin.x);
			mak4_set_frame_if(fb, ff);
		}
		if (anim_only)
			continue;
		t0 = NOW();
		if ((!animating || !mak4_visible(window)) && on_space &&
		    isfinite(reveal) && reveal > 0.0)
			MV(MID(window, "contentView"), "displayIfNeeded");
		display_time += NOW() - t0;
apply_vis:
		if (!anim_only)
			host_apply_panel_visibility(self, window, &target,
			                            on_space, reveal, YES,
			                            order_in, order_out);
	}
	free(poses), PBG(set_floatingness)(current);
	commit_start = NOW(), mak4_tx_commit();
	if (anim_only)
		return (void)(s->source_layouts_deferred = YES);
	if (CNT(order_in)) {
		unsigned long nin = CNT(order_in);
		for (i = 0; i < nin; i++)
			host_refresh_mat(AT(order_in, i));
		for (TX_FLUSH(), i = 0; i < nin; i++)
			MV(AT(order_in, i), "orderFrontRegardless");
	} else if (!animating)
		TX_FLUSH();
	for (i = 0; i < CNT(order_out); i++)
		host_order_out(self, AT(order_out, i));
	if (!animating)
		s->input_regions_deferred = NO;
	{
		BOOL changed = host_layouts_changed(s, nwin),
		     has_ord = CNT(order_in) || CNT(order_out);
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
		        (NOW() - commit_start) * 1000.0,
		        (NOW() - started) * 1000.0);
}
FN(static void, host_layout_panels, (id self, SEL cmd), (void)cmd;
   host_layout_panels_impl(self, NOW(), NO))
static void
host_animate_panel(id self)
{
	HS *s = host_state(self);
	double started, prev, next, el;
	BOOL active;
	if (!s->running || HOST_OV(s))
		return;
	started = NOW(), prev = PBG(floatingness)();
	next = PMOT(value)(s->floating_animation, started);
	active = PMOT(active)(s->floating_animation, started) != 0;
	PBG(set_floatingness)(next);
	if (fabs(next - prev) > 1e-6 ||
	    (!active && s->input_regions_deferred)) {
		host_layout_panels_impl(self, started, active);
		s->animation_frames++;
		if ((el = NOW() - started) > s->animation_max)
			s->animation_max = el;
	}
	host_schedule_floating_frame(self);
}
static id
host_windows_for_space(id self, uint64_t space)
{
	HS *s = host_state(self);
	id key, list;
	CFArrayRef arr;
	if (s->coverage)
		return s->coverage;
	if (!space)
		return nil;
	if (!s->space_coverage)
		assign_owned(&s->space_coverage, NEW_DICT());
	key = mak4_u64(space);
	if (!(list = DGET(s->space_coverage, key)) &&
	    (arr = SP(coverage_windows)(space)))
		DSET(s->space_coverage, key, (list = mak4_ar((id)arr)));
	return list;
}
static BOOL
host_covers_touching(id self, id list, CGRect region, uint64_t space,
                     uint32_t **touching, size_t *count, size_t *cap)
{
	HS *s = host_state(self);
	double reference = mak4_coverage_primary_height();
	BOOL covered = NO;
	unsigned long i, n = CNT(list);
	for (i = 0; i < n; i++) {
		id info = AT(list, i),
		   owner_pid = mak4_get_key(info, kCGWindowOwnerPID), window;
		BOOL here = !space;
		if (!mak4_window_covers((CFDictionaryRef)info, region,
		                        reference) ||
		    (owner_pid &&
		     !host_coverage_eligible(s, NSINT(owner_pid))))
			continue;
		window = mak4_get_key(info, kCGWindowNumber);
		if (!here) {
			id spaces = DGET(s->coverage_spaces, window);
			unsigned long j, ns;
			if (!spaces) {
				CFArrayRef ws = mak4_window_spaces(MSG(
					uint32_t, window, "unsignedIntValue"));
				if (!ws)
					continue;
				DSET(s->coverage_spaces, window,
				     (spaces = mak4_ar((id)ws)));
			}
			for (j = 0, ns = CNT(spaces); j < ns && !here; j++)
				here = mak4_u64v(AT(spaces, j)) == space;
		}
		if (!here)
			continue;
		if ((covered = YES, !touching))
			return YES;
		if (*count >= *cap) {
			size_t next = *cap ? *cap * 2 : 16;
			uint32_t *grown =
				realloc(*touching, next * sizeof(**touching));
			if (!grown)
				continue;
			*touching = grown, *cap = next;
		}
		(*touching)[(*count)++] =
			MSG(uint32_t, window, "unsignedIntValue");
	}
	return covered;
}
static void
host_measure(id self, SEL cmd)
{
	HS *s = host_state(self);
	BOOL move_only, coverage_ran, apply_appearance, touch_changed = NO,
							op_changed;
	pid_t front;
	(void)cmd;
	mak4_update_begin(&s->updates, MAK4_UPDATE_MEASURE, 0);
	if (!s->running || HOST_OV(s))
		return;
	move_only = s->move_measure, host_sync_moves(self, s);
	if ((!move_only || !s->space_targets || !s->space_target_count) &&
	    host_targets_changed(s, NULL, NULL))
		host_build_windows_impl(self, NO, YES), move_only = NO;
	host_adopt_desktop(self, NULL, host_current_desktop(self));
	coverage_ran = mak4_update_coverage(&s->updates) != 0;
	apply_appearance = coverage_ran || s->appearance_switch;
	op_changed = s->appearance_switch;
	if (coverage_ran)
		s->snapshots++, assign_owned(&s->coverage_spaces, NEW_DICT()),
			assign_owned(&s->space_coverage, NEW_DICT()),
			touch_changed =
				host_update_touching_impl(self, s->coverage);
	PBG(set_floatingness)(PMOT(value)(s->floating_animation, NOW()));
	host_schedule_floating_frame(self);
	if (!move_only || !s->current_panels ||
	    s->panel_reveal_count != s->space_target_count ||
	    s->appearance_switch) {
		front = frontmost_pid();
		if (front > 0 && MH(menu_end_has)(&s->host_state, front) &&
		    !DGET(s->menu_surfaces, INT(front)))
			DISTPOST(STR("org.mak4.panel.menu-request"), nil);
		host_update_fallback(
			self, host_has_menu_surfaces(s, front) ? 0 : front);
		host_sync_current_panels(self, NO, front, host_finder_pid(s));
		sync_bottom_reveal_timer(self);
		host_sync_reveal_settle(self);
	}
	if (apply_appearance) {
		struct ns_range range = { 0, CNT(s->windows) };
		id inactive = MSG1(
			id, CLS("NSMutableIndexSet"),
			"indexSetWithIndexesInRange:", struct ns_range, range);
		double op_before = MD(s->background, "panelOpacity");
		__block uint64_t cov_mask = 0;
		__block unsigned cov_bit = 0;
		BOOL (^cov_blk)(CGRect, uint64_t) = ^BOOL(CGRect region,
		                                          uint64_t space) {
		  BOOL cov;
		  if (!mak4_coverage_needed((CFDictionaryRef)s->configuration))
			  return NO;
		  cov = host_covers_touching(
			  self,
			  s->coverage ? s->coverage :
					host_windows_for_space(self, space),
			  region, s->coverage ? space : 0, NULL, NULL, NULL);
		  if (cov && cov_bit < 64)
			  cov_mask |= 1ULL << cov_bit;
		  return cov_bit++, cov;
		};
		void (^apply_app)(id, BOOL) = ^(id idx, BOOL anim) {
		  MSG5(void, s->background,
		       "applyAppearance:coverage:indices:covered:animate:", id,
		       s->configuration, id, nil, id, idx,
		       BOOL (^)(CGRect, uint64_t), cov_blk, BOOL, anim);
		};
		S1(inactive, "removeIndexes:", s->current_panels);
		apply_app(s->current_panels, !s->appearance_switch);
		if (fabs(MD(s->background, "panelOpacity") - op_before) >
		            1e-6 ||
		    !s->cov_mask_valid || cov_mask != s->cov_mask)
			op_changed = YES;
		s->cov_mask = cov_mask, s->cov_mask_valid = YES;
		if (!move_only && CNT(inactive))
			apply_app(inactive, NO);
	}
	s->appearance_switch = NO;
	if (move_only && !touch_changed && !op_changed &&
	    !host_has_active_float_anim(s))
		return (void)(s->move_measure = NO);
	host_layout_panels(self, NULL), s->move_measure = NO;
	host_post_status_layout(self), host_schedule_floating_frame(self);
}
static BOOL
host_update_touching_impl(id self, id coverage)
{
	HS *s = host_state(self);
	BOOL need_dock =
		FLG(G(s->configuration, "integrated")) && host_cfg_floating(s);
	BOOL need_op =
		mak4_coverage_needed((CFDictionaryRef)s->configuration) != 0;
	BOOL changed = NO;
	uint32_t *windows = NULL;
	size_t count = 0, cap = 0, i;
	id regions;
	unsigned long nreg;
	host_sync_moves(self, s);
	if (!need_dock && !need_op)
		return mak4_window_events_watch(s->window_events, NULL, 0), NO;
	regions = s->background ? MID(s->background, "regions") : nil;
	nreg = CNT(regions);
	for (i = 0; i < s->space_target_count; i++) {
		SPT target = s->space_targets[i];
		id list;
		unsigned long j, nl;
		CGRect region;
		BOOL touching;
		char key[48];
		if (target.fullscreen || !target.screen ||
		    (s->move_measure && !coverage && !HOST_CUR(s, &target)))
			continue;
		list = coverage ? coverage :
		                  host_windows_for_space(self, target.space);
		for (j = 0, nl = CNT(list); j < nl && s->moves; j++) {
			id win = AT(list, j),
			   layer = mak4_get_key(win, kCGWindowLayer);
			pid_t pid;
			if (layer && NSINT(layer) == 0 &&
			    host_coverage_eligible(
				    s, (pid = NSINT(mak4_get_key(
						win, kCGWindowOwnerPID)))))
				mak4_window_moves_watch(s->moves, pid);
		}
		region = i < nreg ? MRECT(AT(regions, i), "rectValue") :
		                    PBG(coverage_region)(s->configuration,
		                                         target.screen, NO);
		touching = host_covers_touching(self, list, region,
		                                coverage ? target.space : 0,
		                                &windows, &count, &cap);
		if (!need_dock)
			continue;
		SP(key)(&target, key);
		if (mak4_docking_set(&s->docking, key, touching)) {
			changed = YES;
			if (mak4_docking_current(&s->docking, key))
				host_apply_docking(self, touching);
		}
	}
	return mak4_window_events_watch(s->window_events, windows, count),
	       free(windows), changed;
}
FN(static void, host_update_touching, (id self, SEL cmd, id coverage),
   (void)cmd;
   host_update_touching_impl(self, coverage))
static void
host_schedule_floating_frame(id self)
{
	HS *s = host_state(self);
	if (PMOT(active)(s->floating_animation, NOW()))
		return ensure_display_link(self, &s->floating_display_link,
		                           "floatingFrame:");
	pause_link(s->floating_display_link);
	if (s->running && !HOST_OV(s)) {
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
	BOOL fl = Q("floatingFrame:");
	host_link_frame(self, link, fl ? "floatingFrame" : "bottomRevealFrame",
	                ^{
			  fl ? host_animate_panel(self) :
			       host_step_bottom_reveal(self, NOW());
			});
}
static void
host_record_front(id self)
{
	HS *s = host_state(self);
	pid_t pid = frontmost_pid(), finder;
	size_t ntargets = 0, i;
	SPT *targets;
	if (pid <= 0)
		return;
	finder = host_finder_pid(s);
	if (s->moves && host_coverage_eligible(s, pid))
		mak4_window_moves_watch(s->moves, pid);
	targets = copy_space_targets(s->space_topology, &ntargets, NO, NULL);
	for (i = 0; i < ntargets; i++) {
		char key[48];
		int on_space = 0;
		pid_t owner, prev;
		if (!HOST_CUR(s, &targets[i]))
			continue;
		SP(key)(&targets[i], key);
		owner = SP(window_owner)(s->space_topology, &targets[i], pid,
		                         &on_space);
		prev = SP(front)(&s->space_state, key);
		if (on_space || owner > 0 || prev <= 0 || pid == finder)
			SP(set_front)(&s->space_state, key,
			              on_space  ? pid :
			              owner > 0 ? owner :
			                          pid);
	}
	free(targets);
}
static void
host_seed_fronts(id self)
{
	HS *s = host_state(self);
	id topo = s->space_topology ? (id)CFRetain(s->space_topology) : nil;
	__block struct mak4_space_state seeded = { 0 };
	s->fronts_seeded = YES;
	host_record_front(self);
	host_bg_work(
		s, QOS_CLASS_USER_INITIATED, "seedFronts", "seedFronts main",
		^{
		  SP(seed_fronts)(&seeded, topo);
		  mak4_rel(topo);
		},
		^(id owner) {
		  HS *os = host_state(owner);
		  if (os->running &&
		      SP(merge_fronts)(&os->space_state, &seeded))
			  host_schedule_measure(owner);
		},
		^{
		  SP(clear)(&seeded);
		});
}
static int
host_tray_thickness(id self)
{
	HS *s = host_state(self);
	SPT target = { 0 };
	if (host_current_window(self, &target))
		return (int)lround(
			HOST_SURF(s, target.screen, target.fullscreen != 0)
				.thickness);
	return mak4_surface_config(s->configuration).thickness;
}
static id
host_tray_layout(id self)
{
	HS *s = host_state(self);
	int thickness = host_tray_thickness(self);
	id groups, empty, g, surf;
	size_t i;
	if (thickness != s->tray_thickness)
		s->tray_thickness = thickness, ASN(&s->tray_layout, nil);
	if (!s->tray_layout) {
		groups = mak4_arr(), empty = EMPTY_ARR();
		for (i = 0; i < s->host_state.status_count; i++) {
			id key = INT(s->host_state.statuses[i].pid);
			g = mak4_dict(), PUT(g, "pid", key);
			surf = DGET(s->tray_surfaces, key);
			PUT(g, "surfaces", surf ? surf : empty);
			ADD(groups, g);
		}
		if (s->running)
			mak4_tray_add_keyboard(groups, s->keyboard_active);
		ASN(&s->tray_layout,
		    mak4_tray_layout(groups, thickness, &s->tray_width));
	}
	return s->tray_layout;
}
FN(static double, host_status_total, (id self), host_tray_layout(self);
   return host_state(self)->tray_width)
FN(static BOOL, host_send_status_command,
   (id self, id port, const char *verb, id argument), HS *s = host_state(self);
   int direct = SLEN(port) ? ST(host_command)(s->tray_transport, CS(port),
                                              verb, CS(argument)) :
                             -1;
   return direct >= 0 ? direct != 0 :
                        mak4_remote_command(port, verb, argument) != 0)
FN(static struct panel_popup_target, make_popup_target,
   (int kind, uint64_t idv, id view),
   return (struct panel_popup_target){ kind, 0, idv, view })
FN(static int, ts_close, (double a, double b),
   return a > 0.0 && b > 0.0 && fabs(a - b) < 0.01)
FN(static void, host_record_click, (HS * s, double ts),
   id ev = ts > 0.0 ? nil : (NSApp ? MID(NSApp, "currentEvent") : nil);
   double t = ts > 0.0 ? ts : (ev ? MD(ev, "timestamp") : 0.0);
   if (t > 0.0) s->direct_click_ts = t)
FN(static void, host_set_active_popup,
   (HS * s, enum mak4_popup_surface kind, pid_t pid, uint64_t idv, int has_id,
    id port),
   s->active_popup.kind = kind, s->active_popup.pid = pid,
   s->active_popup.id = idv, s->active_popup.has_id = has_id,
   mak4_assign_copy(&s->active_popup.port, port))
FN(static void, host_clear_active_popup, (HS * s),
   if (PS_REMOTE(s->active_popup.kind))
           s->last_popup_pid = s->active_popup.pid,
   s->last_popup_closed_at = mak4_uptime();
   host_set_active_popup(s, MAK4_PS_NONE, 0, 0, 0, nil))
FN(static void, host_clear_popup_replay, (HS * s),
   ASN(&s->popup_replay.window, nil), ASN(&s->popup_replay.target_view, nil),
   memset(&s->popup_replay, 0, sizeof(s->popup_replay)))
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
		if (SLEN((tp = SLEN(port) ? port :
		                            host_surface_port(s->menu_surfaces,
		                                              pid))))
			mak4_remote_command(tp, "remote-close", STR(""));
	} else if (kind == MAK4_PS_TRAY) {
		if ((pid <= 0 ||
		     ST(host_command_pid)(s->tray_transport, pid,
		                          "remote-popup-close", "") < 0) &&
		    SLEN((tp = SLEN(port) ? port :
		                            host_surface_port(s->tray_surfaces,
		                                              pid))))
			host_send_status_command(
				self, tp, "remote-popup-close", STR(""));
	} else if (kind != MAK4_PS_NONE ||
	           mak4_popup_session_active(&s->popup_session))
		mak4_popup_session_cancel(&s->popup_session, 1);
	mak4_rel(port);
}
FN(static void, host_teardown_popups, (id self), HS *s = host_state(self);
   host_dismiss_active_popup(self),
   mak4_popup_session_teardown(&s->popup_session), ASN(&s->session_menu, nil),
   host_clear_active_popup(s))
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
			S1(view, sel[ph][bi], ev);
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
			if (cs[k] && ISCLS(v, cs[k]))
				return *kind_out = k, v;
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
	unsigned long i, n = CNT(s->windows);
	for (i = 0; i < n; i++) {
		id w = AT(s->windows, i), comp, cv, sup;
		SPT target;
		CGPoint wpt, hpt;
		if (!mak4_visible(w) ||
		    ((target = space_target(w)).space &&
		     !(s->current_panels ? IDXHAS(s->current_panels, i) :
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
	id xo = G(dict, "x"), yo = G(dict, "y"), bo = G(dict, "btn"),
	   mo = G(dict, "mods"), to = G(dict, "ts"), fo = G(dict, "from");
	CGPoint pt;
	unsigned long btn, mods;
	double ts, now = mak4_uptime();
	int aok = s->active_popup.pid == pid &&
	          PS_REMOTE(s->active_popup.kind),
	    from_menu;
	if (!s->running || HOST_OV(s) ||
	    mak4_popup_session_active(&s->popup_session) ||
	    !K(xo, "NSNumber") || !K(yo, "NSNumber") ||
	    (!aok && !(s->last_popup_pid == pid &&
	               now - s->last_popup_closed_at < 1.0)))
		return;
	if (aok)
		host_clear_active_popup(s);
	pt = CGPointMake(DBL(xo), DBL(yo));
	btn = K(bo, "NSNumber") ? (unsigned long)mak4_u64v(bo) : 0UL;
	mods = K(mo, "NSNumber") ? (unsigned long)mak4_u64v(mo) : 0UL;
	ts = K(to, "NSNumber") ? DBL(to) : 0.0;
	if (!isfinite(pt.x) || !isfinite(pt.y) ||
	    (ts > 0.0 && (now - ts > 1.0 || ts_close(ts, s->direct_click_ts) ||
	                  ts_close(ts, s->fwd_click_ts))))
		return;
	if (ts > 0.0)
		s->fwd_click_ts = ts;
	from_menu = K(fo, "NSString") && mak4_eqs(fo, "menu");
	host_main_async(s->weak_self, "popupClick", ^(id owner) {
	  HS *os = host_state(owner);
	  id w = nil, comp = nil, hit, v;
	  int k = -1;
	  if (!os->running || HOST_OV(os) ||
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
	id dict = K(obj, "NSDictionary") ? obj : mak4_remote_decode(obj), po,
	   ko, oo, io, pto;
	enum mak4_popup_surface kind;
	pid_t pid;
	int has_id;
	if (!K(dict, "NSDictionary") ||
	    !K((po = G(dict, "pid")), "NSNumber") ||
	    !K((ko = G(dict, "kind")), "NSString") ||
	    (pid = (pid_t)NSINT(po)) <= 0 ||
	    (verified_pid > 0 && pid != verified_pid))
		return;
	if (mak4_eqs(ko, "click"))
		return host_handle_popup_click(self, dict, pid);
	if (!K((oo = G(dict, "open")), "NSNumber") ||
	    (kind = mak4_eqs(ko, "menu") ? MAK4_PS_MENU :
	            mak4_eqs(ko, "tray") ? MAK4_PS_TRAY :
	                                   MAK4_PS_NONE) == MAK4_PS_NONE)
		return;
	io = G(dict, "id"), has_id = K(io, "NSNumber") != 0;
	pto = K(G(dict, "port"), "NSString") ? G(dict, "port") : nil;
	if (NSINT(oo)) {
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
	unsigned long i, n = CNT(s->windows);
	if (!view || (kind == MAK4_PS_TRAY_LOCAL &&
	              (!ISCLS(view, mak4_remote_surface_view_class()) ||
	               !mak4_remote_view_is_local_keyboard(view))))
		return NO;
	for (i = 0; i < n; i++) {
		id w = AT(s->windows, i), p, list = nil;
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
FN(static void, host_set_popup_replay,
   (HS * s, id win, id view, int kind, CGPoint pt, unsigned long btn,
    unsigned long mods),
   host_clear_popup_replay(s);
   s->popup_replay = (struct panel_popup_replay){ 1, kind, nil, nil, pt, btn,
                                                  mods };
   ASN(&s->popup_replay.window, win), ASN(&s->popup_replay.target_view, view))
static void
host_dispatch_popup_replay(id self)
{
	HS *s = host_state(self);
	struct panel_popup_replay r;
	MW *w;
	if (!s->popup_replay.pending)
		return;
	r = s->popup_replay,
	memset(&s->popup_replay, 0, sizeof(s->popup_replay));
	w = mak4_weak_retain(s->weak_self);
	dispatch_async(MAINQ, ^{
	  host_weak_try_rel(w, "popupReplay", ^(id owner) {
	    HS *os = host_state(owner);
	    if (os->running && !HOST_OV(os) &&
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
	if (!s->running || HOST_OV(s) || !view ||
	    !host_owns_popup_view(s, t->kind, view))
		return;
	CFRetain(view);
	mak4_try_log("panel popup present", ^{
	  struct mak4_popup_anchor a = { 0 };
	  id m = t->kind == MAK4_PS_APP ?
		         mak4_task_button_popup(view, &a) :
		 t->kind == MAK4_PS_TRAY_LOCAL ?
		         mak4_remote_view_keyboard_popup(view, &a) :
		         nil;
	  if (m)
		  ASN(&s->session_menu, m),
			  mak4_popup_menu_present_anchored(m, &a);
	});
	ASN(&s->session_menu, nil), CFRelease(view);
}
FN(static id, host_popup_active_menu, (const void *t, void *ctx),
   return (void)t, host_state((id)ctx)->session_menu)
FN(static int, host_popup_owns_menu, (id menu, void *ctx),
   id sm = host_state((id)ctx)->session_menu;
   for (; menu && sm; menu = MID(menu, "supermenu")) if (menu == sm) return 1;
   return 0)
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
	if (!(v = host_target_view(hit, comp, &k)))
		return host_clear_popup_replay(s), MAK4_POPUP_HIT_CANCEL;
	if (k == 2 || (k == 0 && !IS_CTX_CLICK(btn, mods)) ||
	    (k == 1 && !mak4_remote_view_is_local_keyboard(v)))
		return (k == 1 || btn == 0UL ?
		                host_set_popup_replay(s, w, v, k, pt, btn,
		                                      mods) :
		                host_clear_popup_replay(s)),
		       MAK4_POPUP_HIT_CANCEL;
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
	if (!s->running || HOST_OV(s) || !view)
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
	host_clear_popup_replay(s), CFRetain(self);
	mak4_popup_session_open(&s->popup_session, &t);
	return host_dispatch_popup_replay(self), CFRelease(self), YES;
}
static BOOL
host_apply_menu_end(id self, double end, pid_t pid, id surfaces,
                    BOOL update_menus)
{
	HS *s = host_state(self);
	id key = INT(pid);
	if (end < 0) {
		BOOL ch = MH(menu_end_has)(&s->host_state, pid) != 0;
		DDEL(s->menu_surfaces, key);
		MH(menu_end_erase)(&s->host_state, pid);
		return host_release_idle_owner(self, pid), ch;
	}
	if (update_menus)
		DSET(s->menu_surfaces, key, surfaces);
	host_watch_owner(self, pid);
	return MH(menu_end_set)(&s->host_state, pid, end) != 0;
}
FN(static void, host_refresh_fade, (id self, HS *s),
   if (mak4_fade_sources_update(s->fade_sources, s->tray_surfaces))
           host_publish_fade_windows(self, NULL))
FN(static void, host_dirty_measure, (id self), HS *s = host_state(self);
   s->move_measure = s->last_layouts_valid = NO;
   host_schedule_reveal_measure(self))
FN(static void, host_attach_pid, (id self, pid_t pid),
   host_attach_status_owners(self, MSG1(id, CLS("NSSet"), "setWithObject:", id,
                                        INT(pid))))
static void
host_remote_changed(id self, SEL cmd, id message, id kind)
{
	HS *s = host_state(self);
	id data = mak4_remote_decode(message), pid_obj, surfaces, end_obj;
	pid_t pid;
	if ((void)cmd, !K(data, "NSDictionary"))
		return;
	pid_obj = G(data, "pid"), surfaces = G(data, "surfaces");
	if (!K(pid_obj, "NSNumber") || !K(surfaces, "NSArray") ||
	    (pid = NSINT(pid_obj)) <= 0)
		return;
	if (mak4_eqs(kind, "tray")) {
		if (!s->receiving_status_capability &&
		    ST(host_has_pid)(s->tray_transport, pid))
			return;
		if (s->coordinates_status) {
			id wanted = MSET(), pkey = INT(pid), pixels;
			CFArrayRef retired;
			unsigned long i, n = CNT(surfaces);
			BOOL hosted = DGET(s->tray_surfaces, pkey) != nil ||
			              ST(host_has_pid)(s->tray_transport, pid);
			DSET(s->tray_surfaces, pkey, surfaces);
			host_watch_owner(self, pid);
			host_refresh_fade(self, s), ASN(&s->tray_layout, nil);
			for (i = 0; i < n; i++) {
				id item = AT(surfaces, i), port, win;
				if (!K(item, "NSDictionary"))
					continue;
				if (K((port = G(item, "port")), "NSString"))
					S1(s->source_layouts,
					   "forgetPort:", port);
				if (FLG(G(item, "raster")) &&
				    (win = G(item, "window")))
					ADD(wanted, win);
			}
			pixels = DGET(s->tray_pixels, pkey);
			if ((retired = mak4_retired_set_keys(
				     (CFDictionaryRef)pixels,
				     (CFSetRef)wanted))) {
				if (CFArrayGetCount(retired) && pixels)
					S1(pixels, "removeObjectsForKeys:",
					   (id)retired);
				CFRelease(retired);
			}
			if (!hosted && s->owns_session_endpoint)
				host_attach_pid(self, pid);
		}
	} else if (mak4_eqs(kind, "menu") &&
	           K((end_obj = G(data, "end")), "NSNumber"))
		host_apply_menu_end(self, DBL(end_obj), pid, surfaces, YES);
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
	id list = DGET(s->menu_surfaces, INT(pid)), selected = nil, comp,
	   remote, titles, view, port, titles_arr;
	Class rv_cls = mak4_remote_surface_view_class();
	unsigned long i, n = CNT(list);
	SP(key)(&target, target_key);
	for (i = 0; i < n && !selected; i++)
		if (mak4_eqs(G(AT(list, i), "target"), target_key))
			selected = AT(list, i);
	if (!selected)
		selected = FIRST(list);
	comp = host_composition_in(window),
	remote = child_with_id(comp, STR("remote-menu"));
	titles = host_fallback_in(window),
	view = host_view_in(self, NULL, window);
	if (!view || !MB(view, "contentFits") || !selected) {
		if (remote)
			MV(remote, "removeFromSuperview");
		if (titles) {
			if (!view || !MB(view, "contentFits"))
				MV(titles, "removeFromSuperview");
			else {
				if (!MID(titles, "superview"))
					S1(comp, "addSubview:", titles);
				if (MB(titles, "showsOwner"))
					MV(titles, "clear");
			}
		}
		return;
	}
	if (!titles)
		titles = host_ensure_fallback_in(self, window);
	else if (!MID(titles, "superview"))
		S1(comp, "addSubview:", titles);
	if (!remote)
		remote = new_obj(rv_cls),
		S1(remote, "setIdentifier:", STR("remote-menu")),
		S1(comp, "addSubview:", remote), CFRelease(remote);
	MV1(remote, "setOwner:", pid_t, pid);
	port = G(selected, "port");
	S1(remote, "setPort:", K(port, "NSString") ? port : nil);
	SL(remote, "setSourceWindow:", mak4_int(G(selected, "window")));
	mak4_setframe(remote, CGRectMake(MD(view, "menuStart") -
	                                         DBL(G(selected, "inset")),
	                                 0, DBL(G(selected, "width")),
	                                 DBL(G(selected, "height"))));
	titles_arr = G(selected, "titles");
	if (titles)
		MSG5(void, titles,
		     "showOwnerTitles:port:window:open:offset:", id,
		     K(titles_arr, "NSArray") ? titles_arr : EMPTY_ARR(), id,
		     MID(remote, "port"), long, ML(remote, "sourceWindow"),
		     long, mak4_int(G(selected, "open")), CGFloat,
		     MSG(CGFloat, titles, "contentLeft") -
		             DBL(G(selected, "inset"))),
			MV1(titles, "setOwner:", pid_t, pid);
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
			EMPTY_ARR();
	CGRect vb = view ? mak4_bounds(view) : CGRectZero;
	MW *w = s->weak_self;
	Class rv_cls = mak4_remote_surface_view_class();
	unsigned long i, n;
	if (!view || !comp ||
	    !mak4_panel_tray_changed(
		    comp, items, CGRectMake(right, 0, RW(vb), RH(vb)), color))
		return;
	for (wanted = MSET(), i = 0, n = CNT(items); i < n; i++) {
		id item = AT(items, i), key = G(item, "key"),
		   win_key = G(item, "window");
		id pdict = DGET(s->tray_pixels, INT(NSINT(G(item, "pid")))),
		   pix = DGET(pdict, win_key);
		id remote = mak4_panel_child(comp, key, ^id {
		  return mak4_ar(new_obj(rv_cls));
		});
		id ap;
		ADD(wanted, key);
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
		if ((ap = MID(remote, "applet")) &&
		    !SLEN(MID(remote, "port"))) {
			id rr = remote;
			if (!MID(remote, "popupEdge"))
				MV1(remote, "setPopupEdge:", CGFloat(^)(void),
				    ^CGFloat {
				      return mak4_panel_popup_edge(
					      MID(rr, "window"));
				    });
			if (!MID(remote, "popupSpacing"))
				MV1(remote,
				    "setPopupSpacing:", CGFloat(^)(void),
				    ^CGFloat {
				      return mak4_panel_popup_spacing(
					      MID(rr, "window"));
				    });
		}
		if (!MID(remote, "popupPrepare"))
			host_bind_popup_prepare(remote, w, MAK4_PS_TRAY);
		if (!MID(remote, "popupOpen"))
			host_bind_popup_open(remote, w, MAK4_PS_TRAY_LOCAL);
		if (ap && pix)
			DDEL(pdict, win_key);
		mak4_setframe(remote, dict_rect(item, right));
		if (ap)
			SB(remote, "setTopEdge:", !HOST_BOT(s)),
				S1(remote, "setAppletColor:", color),
				MV(remote, "drawApplet");
	}
	mak4_panel_remove_children(comp, wanted);
}
static void
host_post_source_layouts(id self)
{
	HS *s = host_state(self);
	id layouts = mak4_dict(), tray_ports = MSET(), hidden_scale = nil;
	id groups[2] = { s->tray_surfaces, s->menu_surfaces };
	size_t gi;
	unsigned long wi, nwin;
	__block BOOL ok = YES;
	s->source_layouts_deferred = NO;
	for (gi = 0; gi < 2; gi++) {
		id keys = groups[gi] ? MID(groups[gi], "allKeys") : nil;
		unsigned long ki, nk = CNT(keys), ii, ni;
		for (ki = 0; ki < nk; ki++) {
			id list = DGET(groups[gi], AT(keys, ki));
			for (ii = 0, ni = CNT(list); ii < ni; ii++) {
				id port = G(AT(list, ii), "port");
				if (!K(port, "NSString") || !SLEN(port))
					continue;
				if (!DGET(layouts, port))
					DSET(layouts, port, mak4_arr());
				if (gi == 0)
					ADD(tray_ports, port);
			}
		}
	}
	if (s->running && !HOST_OV(s)) {
		for (wi = 0, nwin = CNT(s->windows); wi < nwin && ok; wi++) {
			id window = AT(s->windows, wi);
			SPT target;
			__block id scale = nil, spacing = nil, popup = nil;
			if (!mak4_visible(window))
				continue;
			target = space_target(window);
			if (target.space &&
			    !(s->current_panels ?
			              IDXHAS(s->current_panels, wi) :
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
			  plist = DGET(layouts, rport);
			  if (!(is_tray || mak4_eqs(cid, "remote-menu")) ||
			      !SLEN(rport) || !plist || MB(child, "isHidden"))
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
				         SIZEVAL(mak4_bounds(child).size) :
				         nil;
			  if (!append_placement(
				      plist, INT(ML(child, "sourceWindow")),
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
		unsigned long ti, nt = CNT(tlayout);
		for (ti = 0; ti < nt; ti++) {
			id item = AT(tlayout, ti), port = G(item, "port");
			id plist = DGET(layouts, port),
			   win = G(item, "window");
			if (!FLG(G(item, "raster")) || !K(port, "NSString") ||
			    !plist ||
			    mak4_layout_has_window((CFArrayRef)plist,
			                           (CFTypeRef)win))
				continue;
			if (!hidden_scale) {
				id src = CNT(s->windows) ?
				                 FIRST(s->windows) :
				                 MC("NSScreen", "mainScreen");
				hidden_scale = mak4_number(
					src ? MD(src, "backingScaleFactor") :
					      1.0);
			}
			if (!append_placement(
				    plist, win, CGRectZero, hidden_scale, nil,
				    nil, SIZEVAL(dict_rect(item, 0.0).size), 0,
				    mak4_panel_tray_applet(item) != nil))
				return;
		}
	}
	MV2(s->source_layouts, "publish:sender:", id, layouts, BOOL(^)(id, id),
	    ^BOOL(id port, id frames) {
	      id payload;
	      if (host_send_status_command(self, port, "remote-layout",
		                           mak4_remote_encode(frames)))
		      return YES;
	      if (ST(host_has)(s->tray_transport, CS(port)) ||
		  !HAS(tray_ports, port))
		      return NO;
	      payload = mak4_dict();
	      PUT(payload, "port", port);
	      PUT(payload, "frames", frames);
	      DISTPOST(mak4_remote_channel("org.mak4.panel.source-layout"),
		       mak4_remote_encode(payload));
	      return YES;
	    });
}
static void
host_post_status_layout(id self)
{
	HS *s = host_state(self);
	SPT target = { 0 };
	id window;
	int thickness;
	BOOL visible;
	size_t i;
	if (!s->coordinates_status ||
	    !(window = host_current_window(self, &target)))
		return;
	thickness = host_tray_thickness(self), visible = mak4_visible(window);
	for (i = 0; i < s->host_state.status_count; i++) {
		pid_t pid = s->host_state.statuses[i].pid;
		char msg[160];
		int direct;
		snprintf(msg, sizeof(msg), "%d %.2f %.2f %.2f %d %llu %d", pid,
		         0.0, 0.0, (double)thickness, visible ? 1 : 0,
		         (unsigned long long)target.parent,
		         HOST_OV(s) ? 1 : 0);
		if (!strcmp(MH(status_sent)(&s->host_state, pid), msg))
			continue;
		direct = ST(host_command_pid)(s->tray_transport, pid,
		                              "remote-status-layout", msg);
		if (direct < 0 &&
		    !host_send_status_command(
			    self, host_surface_port(s->tray_surfaces, pid),
			    "remote-status-layout", STR(msg)))
			DISTPOST(STR("org.mak4.panel.status-layout"),
			         STR(msg));
		if (direct != 0)
			MH(status_mark_sent)(&s->host_state, pid, msg);
	}
}
FN(static id, host_status_state, (id self), char buf[PATH_MAX];
   MH(status_state_dir_for)(host_state(self)->menubar_only ? "menu-bar-host" :
                                                             "panel",
                            buf, sizeof(buf));
   return STR(buf))
FN(static void, host_stop_owner_watch, (HS * s, id key),
   id w = DGET(s->owner_exits, key);
   if (w) mak4_owner_watch_stop(NSPTR(w)); DDEL(s->owner_exits, key))
static void
host_owner_exited(id self, pid_t pid)
{
	HS *s = host_state(self);
	char path[PATH_MAX], msg[32];
	id key = INT(pid), mstr;
	if (pid == s->finder_pid)
		s->finder_pid_valid = NO;
	if (s->active_popup.pid == pid && PS_REMOTE(s->active_popup.kind))
		host_clear_active_popup(s);
	host_stop_owner_watch(s, key);
	mak4_window_moves_forget(s->moves, pid);
	SP(forget_pid)(&s->space_state, pid);
	snprintf(msg, sizeof(msg), "%d -1", pid), mstr = STR(msg);
	host_menu_changed(self, mstr);
	DDEL(s->status_rebinds, key), ST(host_forget)(s->tray_transport, pid);
	snprintf(path, sizeof(path), "%s/status.pids",
	         mak4_fsrep(host_status_state(self)));
	ST(record_forget)(path, pid), host_status_changed(self, mstr);
	host_schedule_frame_refresh(self);
}
static void
host_watch_owner(id self, pid_t pid)
{
	HS *s = host_state(self);
	id key = INT(pid);
	struct mak4_owner_watch *prev = NSPTR(DGET(s->owner_exits, key)), *w;
	MW *wk = s->weak_self;
	w = mak4_owner_watch_update(
		prev, pid, ^(const struct mak4_owner_watch *tok) {
		  host_weak_run(wk, ^(id owner) {
		    if (NSPTR(DGET(host_state(owner)->owner_exits,
			           INT(pid))) == tok)
			    host_owner_exited(owner, pid);
		  });
		});
	if (!w)
		DDEL(s->owner_exits, key);
	else if (w != prev)
		DSET(s->owner_exits, key,
		     MSG1(id, CLS("NSValue"),
		          "valueWithPointer:", const void *, w));
}
FN(static void, host_release_idle_owner, (id self, pid_t pid),
   HS *s = host_state(self);
   id key = INT(pid);
   if (!MH(menu_end_has)(&s->host_state, pid) &&
       !DGET(s->menu_surfaces, key) && !DGET(s->tray_surfaces, key) &&
       !DGET(s->tray_pixels, key) && !MH(status_has)(&s->host_state, pid))
           host_stop_owner_watch(s, key))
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
	if (CNT(parts) != 2)
		return;
	pid = (pid_t)NSINT(AT(parts, 0)), width = DBL(AT(parts, 1));
	if (pid <= 0 || !isfinite(width) ||
	    (!s->receiving_status_capability &&
	     ST(host_has_pid)(s->tray_transport, pid)))
		return;
	ASN(&s->tray_layout, nil);
	if (width < 0) {
		id key = INT(pid);
		DDEL(s->status_rebinds, key),
			MH(status_remove)(&s->host_state, pid);
		DDEL(s->tray_surfaces, key), DDEL(s->tray_pixels, key);
		host_refresh_fade(self, s), host_release_idle_owner(self, pid);
	} else
		MH(status_add)(&s->host_state, pid),
			MH(status_invalidate)(&s->host_state, pid),
			host_watch_owner(self, pid);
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
	ASN(&s->fallback_items, nil);
	s->fallback_pid = pid;
	token = ++s->fallback_token;
	for (i = 0, n = CNT(s->windows); i < n; i++) {
		id fb = host_fallback_in(AT(s->windows, i));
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
		      ASN(&hs->fallback_items, (id)items);
		      for (j = 0, nw = CNT(hs->windows); j < nw; j++) {
			      id win = AT(hs->windows, j);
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
FN(static void, host_schedule_reveal_measure, (id self),
   host_state(self)->move_measure = NO;
   host_schedule_update(self, MAK4_UPDATE_MEASURE, NO, ^(id o) {
     host_measure(o, NULL);
   }))
FN(static void, host_schedule_measure, (id self),
   mak4_update_invalidate(&host_state(self)->updates);
   host_schedule_reveal_measure(self))
FN(static void, host_schedule_frame_refresh_cov, (id self, BOOL changed),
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
	     ASN(&os->space_topology, mak4_native_managed_displays());
     }
     if (os->front_dirty) {
	     os->front_dirty = NO;
	     SP(reveals_invalidate)(&os->space_state);
	     host_record_front(owner);
     }
     host_schedule_reveal_measure(owner);
   }))
FN(static void, host_schedule_frame_refresh, (id self),
   host_schedule_frame_refresh_cov(self, YES))
FN(static void, host_schedule_build_windows, (id self),
   host_state(self)->windows_dirty = YES;
   host_schedule_frame_refresh(self))
static void
host_menu_changed(id self, id object)
{
	struct Mak4MenuNotice notice;
	if (!mak4_menu_notice(CS(object), &notice))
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
	if (!s->running || HOST_BOT(s) || HOST_OV(s) || !s->space_targets ||
	    !s->panel_reveals || !s->current_panels) {
		mak4_cancel_source(&s->reveal_settle_source);
		return;
	}
	for (i = 0; i < s->space_target_count && i < s->panel_reveal_count;
	     i++) {
		double rv = s->panel_reveals[i];
		if (s->space_targets[i].fullscreen &&
		    IDXHAS(s->current_panels, i) && rv > 0.0 && rv < 1.0) {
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
	int bot = HOST_BOT(s);
	size_t i, matched = 0;
	unsigned long nwin = CNT(s->windows);
	(void)cmd;
	if (!s->running)
		return;
	if (s->panel_reveal_count != s->space_target_count ||
	    (s->space_target_count && !s->panel_reveals)) {
		SP(reveals_invalidate)(&s->space_state);
		host_schedule_reveal_measure(self);
		return;
	}
	for (i = 0; i < s->space_target_count && i < nwin; i++) {
		SPT target = s->space_targets[i];
		id win = AT(s->windows, i);
		BOOL is_cur =
			s->current_panels && IDXHAS(s->current_panels, i);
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
		if (HOST_OV(s))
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
	if (!HOST_OV(s) &&
	    ((space && !matched) || (!space && !changed && !partial_fs))) {
		id topo = mak4_native_managed_displays();
		size_t nt = 0, j;
		SPT *tg = copy_space_targets(topo, &nt, NO, NULL);
		BOOL found = NO, same_t = NO, same_c = NO;
		if (topo && tg) {
			for (j = 0; space && !found && j < nt; j++)
				found = tg[j].space == space ||
				        tg[j].parent == space;
			same_c = same_t =
				nt == s->space_target_count &&
				SP(targets_equal)(tg, nt, s->space_targets,
				                  s->space_target_count);
			for (j = 0; !space && same_c && j < nt; j++)
				if ((s->current_panels &&
				     IDXHAS(s->current_panels, j)) !=
				    (SP(current)(&tg[j], topo) != 0))
					same_c = NO;
		}
		free(tg);
		if (topo && (space ? found : (!same_t || !same_c))) {
			ASN(&s->space_topology, topo);
			SP(reveals_invalidate)(&s->space_state);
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
	if (!s->running || HOST_OV(s) || !s->panel_reveals ||
	    s->panel_reveal_count != s->space_target_count) {
		pause_link(s->bottom_reveal_link);
		return;
	}
	amount = fmin(fmax(PMOT(value)(s->bottom_reveal_motion, now), 0.0),
	              1.0);
	show_reveal = s->bottom_reveal_motion.target > 0.0 ?
	                      fmax(amount, 1e-6) :
	                      amount;
	nwin = CNT(s->windows);
	for (i = 0; i < s->space_target_count && i < nwin; i++) {
		SPT target = s->space_targets[i];
		id win;
		if (!target.screen || !target.fullscreen ||
		    !IDXHAS(s->current_panels, i))
			continue;
		s->panel_reveals[i] = show_reveal;
		win = AT(s->windows, i);
		if (host_position_reveal_window(self, i, win, target, amount))
			s->input_regions_deferred = YES;
		if (host_set_vis(self, win, &target, HOST_CUR(s, &target),
		                 show_reveal))
			vis_changed = YES;
	}
	settled = !PMOT(active)(s->bottom_reveal_motion, now);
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
	if (!s->running || HOST_OV(s) || !s->panel_reveals ||
	    s->panel_reveal_count != s->space_target_count)
		return;
	pt = MSG(CGPoint, CLS("NSEvent"), "mouseLocation");
	buttons = MSG(unsigned long, CLS("NSEvent"), "pressedMouseButtons");
	nwin = CNT(s->windows);
	want = s->bottom_reveal_motion.target > 0.0 ? 1 : 0;
	for (i = 0; i < s->space_target_count && i < nwin; i++) {
		SPT target = s->space_targets[i];
		CGRect sf;
		BOOL in_x;
		if (!target.screen || !target.fullscreen ||
		    !IDXHAS(s->current_panels, i))
			continue;
		found = YES;
		sf = mak4_frame(target.screen);
		in_x = pt.x >= RMINX(sf) && pt.x <= RMAXX(sf);
		if (in_x && pt.y <= RMINY(sf) + 2.0)
			want = 1;
		else if (!buttons &&
		         (!in_x ||
		          pt.y > RMINY(sf) +
		                          HOST_SURF(s, target.screen, YES)
		                                  .thickness +
		                          16.0))
			want = 0;
	}
	if (!found || (double)want == s->bottom_reveal_motion.target)
		return;
	now = NOW();
	PMOT(retarget)(&s->bottom_reveal_motion, !want, now);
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
	if (s->running && HOST_BOT(s) && s->current_panels &&
	    (!(frv = G(s->configuration, "fullscreenReveal")) || FLG(frv)))
		for (i = 0; i < s->space_target_count && !need; i++)
			need = s->space_targets[i].screen &&
			       s->space_targets[i].fullscreen &&
			       IDXHAS(s->current_panels, i);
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
FN(static BOOL, host_can_attach_status, (HS * s),
   return s->running && s->owns_session_endpoint && s->coordinates_status &&
          !ST(startup_pending)(&s->status_startup))
static id
host_hosted_status_owners(id self, BOOL with_tray)
{
	id record = mak4_path_join(host_status_state(self), "status.pids");
	id hosted = MSET();
	id contents = MSG3(id, CLS("NSString"),
	                   "stringWithContentsOfFile:encoding:error:", id,
	                   record, unsigned long, UTF8_ENCODING, id *, NULL);
	id lines = contents ? MSG1(id, contents,
	                           "componentsSeparatedByString:", id,
	                           STR("\n")) :
	                      nil;
	unsigned long i, n = CNT(lines);
	for (i = 0; i < n; i++) {
		int v = NSINT(AT(lines, i));
		if (v > 0)
			ADD(hosted, INT(v));
	}
	if (with_tray)
		S1(hosted, "addObjectsFromArray:",
		   MID(host_state(self)->tray_surfaces, "allKeys"));
	return hosted;
}
static void
host_attach_status_owners(id self, id discovered)
{
	HS *s = host_state(self);
	id state = host_status_state(self);
	id hosted = host_hosted_status_owners(self, NO);
	id owners = discovered ? MID(discovered, "mutableCopy") : NEW_SET();
	id list;
	unsigned long i, n;
	MW *w = s->weak_self;
	S1(owners, "addObjectsFromArray:", MID(s->tray_surfaces, "allKeys"));
	if (!s->status_pending)
		assign_owned(&s->status_pending, NEW_SET());
	list = MID(owners, "allObjects");
	for (i = 0, n = CNT(list); i < n; i++) {
		id pid_obj = AT(list, i);
		pid_t pid = NSINT(pid_obj);
		id port = host_surface_port(s->tray_surfaces, pid), rebind;
		char path[PROC_PIDPATHINFO_MAXSIZE] = { 0 };
		uint64_t birth;
		if ((SLEN(port) &&
		     ST(host_has)(s->tray_transport, CS(port))) ||
		    (HAS(hosted, pid_obj) && !SLEN(port)) ||
		    HAS(s->status_pending, pid_obj) || pid == getpid() ||
		    proc_pidpath(pid, path, sizeof(path)) <= 0 ||
		    strstr(path, "WindowServer") || MH(disposable_owner)(pid))
			continue;
		birth = ST(owner_birth)(pid);
		rebind = DGET(s->status_rebinds, pid_obj);
		if (!birth ||
		    (SLEN(port) && rebind && mak4_u64v(rebind) == birth))
			continue;
		if (SLEN(port))
			DSET(s->status_rebinds, pid_obj, mak4_u64(birth));
		ADD(s->status_pending, pid_obj);
		host_watch_owner(self, pid);
		if (!ST(launch)(
			    s->status_launches, s->root, state, pid,
			    ^(int success) {
			      host_weak_run(w, ^(id owner) {
				id key = INT(pid);
				RM_OBJ(host_state(owner)->status_pending, key);
				if (!success)
					DDEL(host_state(owner)->status_rebinds,
					     key);
			      });
			    }))
			RM_OBJ(s->status_pending, pid_obj),
				DDEL(s->status_rebinds, pid_obj);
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
	if (s->status_scan_pending)
		return (void)(s->status_scan_queued = YES);
	s->status_scan_pending = YES, s->status_scan_queued = NO;
	gen = s->generation;
	hosted_ref = (CFSetRef)CFRetain(host_hosted_status_owners(self, YES));
	host_bg_work(
		s, QOS_CLASS_UTILITY, "statusItemsChanged",
		"statusItemsChanged main",
		^{
		  owners = ST(discover)(hosted_ref);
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
		ST(host_command_pid)(hs->tray_transport, items[j].owner,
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
		  kern_return_t res =
			  ST(receive_pixels)(s->tray_pixel_port, 0, &pid,
			                     &identity, &surface, &control);
		  BOOL admitted, known = NO, drawn = NO;
		  id tlist, pkey;
		  unsigned long ti, nt;
		  if (res == MACH_RCV_TIMED_OUT)
			  break;
		  if (res != KERN_SUCCESS)
			  continue;
		  admitted = !control ||
			     ST(host_accepts)(s->tray_transport, pid, control);
		  pkey = INT(pid);
		  tlist = DGET(s->tray_surfaces, pkey);
		  for (ti = 0, nt = CNT(tlist); ti < nt; ti++) {
			  id item = AT(tlist, ti);
			  if (FLG(G(item, "raster")) &&
			      mak4_u64v(G(item, "window")) == identity) {
				  known = YES;
				  drawn = mak4_panel_tray_applet(item) != nil;
				  break;
			  }
		  }
		  if (!admitted || !known) {
			  s->tray_pixel_rejects++;
			  if (admitted && !known && control)
				  ST(host_retry)(s->tray_transport, pid,
					         control, identity);
		  }
		  if (MACH_PORT_VALID(control))
			  mach_port_deallocate(mach_task_self(), control);
		  if (admitted && known && !drawn) {
			  id pdict = DGET(s->tray_pixels, pkey),
			     id_key = mak4_u64(identity);
			  IOSurfaceRef old;
			  if (!pdict)
				  pdict = mak4_dict(),
				  DSET(s->tray_pixels, pkey, pdict);
			  old = (IOSurfaceRef)DGET(pdict, id_key);
			  if (old && old != surface && nreleased < 32)
				  released[nreleased++] =
					  (struct released_frame){
						  pid, identity,
						  IOSurfaceGetID(old)
					  };
			  DSET(pdict, id_key, (id)surface);
			  host_foreach_rv(s, ^(id v) {
			    if (MSG(pid_t, v, "owner") == pid &&
				ML(v, "sourceWindow") == (long)identity)
				    S1(v, "setPixels:", (id)surface);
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
	MH(status_invalidate)(&hs->host_state, pid);
	S1(hs->source_layouts, "forgetPort:", port);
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
	host_need(ST(pixels_listen)(CS(name), &s->tray_pixel_port) ==
	                  KERN_SUCCESS,
	          "Cannot register status-pixel receiver");
	s->tray_pixel_source = dispatch_source_create(
		DISPATCH_SOURCE_TYPE_MACH_RECV, s->tray_pixel_port, 0, MAINQ);
	host_need(s->tray_pixel_source != NULL,
	          "Cannot create status-pixel event source");
	s->tray_transport = ST(host_start)(
		CS(mak4_remote_channel("org.mak4.panel.status-control")),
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
		    else if (!strcmp(verb, "status") && NSINT(arg_str) == pid)
			    host_status_changed(host, arg_str);
		    else if (!strcmp(verb, "tray")) {
			    id data = mak4_remote_decode(arg_str);
			    if (K(data, "NSDictionary") &&
				NSINT(G(data, "pid")) == pid)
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
	  ST(pixels_close)(port);
	});
	dispatch_resume(s->tray_pixel_source);
	mak4_panel_serving();
}
FN(static void, host_stop_awaiting_dock, (id self), HS *s = host_state(self);
   if (!s->awaiting_dock) return; s->awaiting_dock = NO;
   MV2(mak4_ws(), "removeObserver:forKeyPath:", id, self, id,
       STR("runningApplications")))
static void
host_repair_dock(id self, SEL cmd, id app)
{
	HS *s = host_state(self);
	(void)cmd;
	if (s->menubar_only || !s->owns_session_endpoint || !s->running)
		return;
	mak4_try_log("repairDock", ^{
	  id target_app = app ? app : FIRST(APPS("com.apple.dock"));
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
	  pid = APPPID(target_app);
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
		  ASN(&s->tray_layout, nil);
		  host_schedule_reveal_measure(host);
	  }
	  host_foreach_rv(s, ^(id v) {
	    if (MID(v, "applet"))
		    MV(v, "drawApplet");
	  });
	});
}
FN(static void, badges_changed_cb, (id badges, void *ctx),
   host_weak_run(ctx, ^(id owner) {
     if (host_state(owner)->model)
	     S1(host_state(owner)->model, "setBadges:", badges);
   }))
static void
host_start_badges(HS *s, const char *verb)
{
	id err = nil;
	if (!mak4_dock_badges_start(s->badges, &err))
		fprintf(stderr, "Panel: cannot %s mak4-dockd: %s\n", verb,
		        CS(MID(err, "localizedDescription")));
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
		ASN(&s->badges, mak4_dock_badges_create(CS(daemon), svc));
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
FN(static void, host_cancel_status_startup_watch, (id self),
   HS *s = host_state(self);
   STOP_PTR(mak4_owner_watch_stop, s->status_startup_watch);
   if (s->status_startup_watched) notify_cancel(s->status_startup_token),
   s->status_startup_watched = NO)
FN(static void, host_finish_status_startup, (id self),
   HS *s = host_state(self);
   if (!ST(startup_finish)(&s->status_startup)) return;
   host_cancel_status_startup_watch(self); mak4_panel_ready_release();
   host_main_async(s->weak_self, "finishStatusStartup", ^(id owner) {
     host_status_items_changed(owner);
     host_compact_memory(owner);
   }))
static void
host_begin_status_startup(id self)
{
	HS *s = host_state(self);
	MW *w = s->weak_self;
	host_need(ST(startup_begin)(&s->status_startup,
	                            getenv("MAK4_STATUS_SETUP")),
	          "Invalid status-startup token");
	if (!ST(startup_pending)(&s->status_startup))
		return;
	mak4_panel_ready_hold();
	s->status_startup_watched =
		notify_register_dispatch(s->status_startup.notice,
		                         &s->status_startup_token, MAINQ,
		                         ^(int token) {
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
FN(static void, host_cancel_menus, (HS * s), unsigned long i,
   n = CNT(s->windows);
   id fb;
   for (i = 0; i < n; i++) if ((fb = host_fallback_in(AT(s->windows, i))))
           MV(fb, "cancelMenu"))
static void
host_handle_active_space_changed(id self)
{
	HS *s = host_state(self);
	BOOL refreshed = NO;
	int bot = HOST_BOT(s);
	SPT *wanted;
	size_t nwanted = 0;
	unsigned long i, n;
	if (!s->running)
		return;
	host_dismiss_active_popup(self);
	s->move_measure = s->last_layouts_valid = NO;
	mak4_cancel_source(&s->reveal_settle_source);
	ASN(&s->space_topology, mak4_native_managed_displays());
	SP(reveals_reset)(&s->space_state);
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
		for (i = 0, n = CNT(s->windows);
		     i < n && i < s->space_target_count; i++) {
			SPT t = space_target(AT(s->windows, i));
			if (HOST_CUR(s, &t))
				SU(cur, "addIndex:", i);
		}
		assign_owned(&s->current_panels, cur);
		for (i = 0, n = CNT(s->windows); i < n; i++) {
			id w = AT(s->windows, i);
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
				PBG(set_visible)(w, NO);
			}
			if (want_mat)
				host_refresh_mat(w), refreshed = YES;
		}
		if (refreshed)
			TX_FLUSH();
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
	pid_t pid = APPPID(app);
	s->finder_pid_valid = NO;
	mak4_overview_refresh(&s->overview, 0);
	if (!s->menubar_only)
		host_repair_dock(self, NULL, app);
	if (pid > 0 && host_can_attach_status(s) &&
	    !HAS(host_hosted_status_owners(self, YES), INT(pid))) {
		unsigned long gen = s->generation;
		__block int found = 0;
		host_bg_work(
			s, QOS_CLASS_UTILITY, "appLaunched probe",
			"appLaunched probe main",
			^{
			  found = ST(probe_pid)(pid);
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
	id tag_str = STR(CS(name) ? CS(name) : "unknown");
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
			assign_owned(&s->observers, NEW_ARR());
		ADD(s->observers,
		    MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *,
		         pair, unsigned long, 2));
	}
}
static void
host_watch_running_apps(HS *s)
{
	id apps = s->moves ? MID(mak4_ws(), "runningApplications") : nil;
	unsigned long i, n = CNT(apps);
	for (i = 0; i < n; i++) {
		pid_t pid = APPPID(AT(apps, i));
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
	host_clear_links(s), mak4_overview_refresh(&s->overview, 0);
	host_sync_moves(self, s), host_watch_running_apps(s);
	s->front_dirty = YES, host_schedule_frame_refresh(self);
}
FN(static void, host_clear_elig, (HS * s),
   if (s->elig_cache) MV(s->elig_cache, "removeAllObjects"))
static void
host_on_note(id o, int kind, id n)
{
	HS *os = host_state(o);
	id obj = MID(n, "object"),
	   app = DGET(MID(n, "userInfo"), NSWorkspaceApplicationKey);
	if (kind == 6 || kind == 8 || kind == 9 || kind == 10)
		host_clear_elig(os);
	if (kind == 0) {
		if (os->running && K(obj, "NSPanel") &&
		    IDX_OF(os->windows, obj) != (unsigned long)LONG_MAX)
			host_update_occlusion(o, obj);
	} else if (kind == 1) {
		if (K(obj, "NSString"))
			host_status_changed(o, obj);
	} else if (kind == 2 || kind == 3)
		host_remote_changed(o, NULL, obj,
		                    STR(kind == 2 ? "tray" : "menu"));
	else if (kind == 4) {
		if (K(obj, "NSString"))
			host_menu_changed(o, obj);
	} else if (kind == 5 || kind == 6)
		os->front_dirty = YES,
		host_schedule_frame_refresh_cov(o, kind == 6);
	else if (kind == 7)
		host_handle_active_space_changed(o);
	else if (kind == 8)
		host_handle_app_launched(o, app);
	else if (kind == 9)
		os->finder_pid_valid = NO, host_owner_exited(o, APPPID(app));
	else if (kind == 10)
		host_handle_wake(o);
	else if (kind == 12)
		host_handle_popup_state(o, obj, 0);
	else
		host_dismiss_active_popup(o), host_schedule_build_windows(o);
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
		s->status_launches = ST(launches_create)();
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
	s->status_registrations = ST(notice_start)(^{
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
		    unsigned long i, n = CNT(os->windows);
		    for (i = 0; i < n; i++)
			    host_refresh_mat(AT(os->windows, i));
	    }
	    DISTPOST(STR("org.mak4.panel.overview"), STR(active ? "1" : "0"));
	    if (!active) {
		    ASN(&os->space_topology, mak4_native_managed_displays());
		    os->appearance_switch = YES;
	    }
	    os->last_layouts_valid = NO;
	    SP(reveals_invalidate)(&os->space_state);
	    mak4_update_invalidate(&os->updates);
	    host_measure(owner, NULL);
	    host_post_source_layouts(owner);
	  });
	});
	assign_owned(&s->observers, NEW_ARR());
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
	host_sync_moves(self, s);
	milestone("moves");
	host_seed_fronts(self);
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
		DISTPOST(STR("org.mak4.panel.status-request"), nil);
	DISTPOST(STR("org.mak4.panel.menu-request"), nil);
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
	ST(startup_finish)(&s->status_startup);
	host_cancel_status_startup_watch(self), ASN(&s->fallback_items, nil);
	if (!s->menubar_only)
		host_stop_badges(s);
	s->keyboard_active = NO, s->tray_pixel_port = MACH_PORT_NULL;
	host_stop_handles(self, YES), s->docked = NO, PBG(set_docked)(NO);
	reset_floating_motion(s), mak4_update_cancel(&s->updates);
	s->generation++, DISTPOST(STR("org.mak4.panel.overview"), STR("0"));
	clear_observers(s), ASN(&s->tray_layout, nil);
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
	ASN(&s->coverage_spaces, nil), ASN(&s->space_coverage, nil);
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
		{ (IMP)host_update_touching, "v@:@|updateTouching:" },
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
FN(Class, mak4_panel_host_class, (void), register_panel_host_methods();
   return (Class)&panel_host_class)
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
	if (!K(parsed, "NSDictionary")) {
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
		      if (K(d, "NSDictionary"))
			      host_remote_changed(host, NULL, G(d, "message"),
				                  G(d, "kind"));
	      } else if (message == 2 && arg)
		      text = host_snapshot(host, NULL, arg);
	    })) {
		if (raw)
			return mak4_rel(arg), raw;
		if (text && (data = mak4_ns_utf8(text)))
			out = CFDataCreate(
				NULL, MSG(const UInt8 *, data, "bytes"),
				(CFIndex)MSG(unsigned long, data, "length"));
	}
	return mak4_rel(arg), out;
}
int
panelHostStatus(int message, id argument)
{
	CFMessagePortRef remote =
		CFMessagePortCreateRemote(NULL, host_port_name);
	CFDataRef reply = NULL;
	SInt32 result;
	if (!remote)
		return fputs("ERROR: panel host endpoint unavailable; restart "
		             "with mak4 panel on.\n",
		             stderr),
		       1;
	result = CFMessagePortSendRequest(remote, message,
	                                  (CFDataRef)mak4_ns_utf8(argument), 1,
	                                  5, kCFRunLoopDefaultMode, &reply);
	CFRelease(remote);
	if (result != kCFMessagePortSuccess || !reply)
		return mak4_rel((id)reply),
		       fputs("ERROR: panel host is not responding.\n", stderr),
		       1;
	fwrite(CFDataGetBytePtr(reply), 1, (size_t)CFDataGetLength(reply),
	       stdout);
	return CFRelease(reply), 0;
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
		PUT(ov, "thickness", INT(thickness));
		configuration = mak4_ar(ov);
	}
	host_need(CNT(mak4_screens()) > 0, "No display available");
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
	SB(host, "setOwnsSessionEndpoint:", YES);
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
	runUntilStopped(duration), host_stop(host, NULL);
	CFMessagePortInvalidate(port);
	CFRunLoopRemoveSource(CFRunLoopGetMain(), source,
	                      kCFRunLoopCommonModes);
	CFRelease(source), CFRelease(port), CFRelease(host);
	return mak4_panel_cache_clear(), 0;
}
FN(int, runIntegratedPanel, (id root, double duration, int thickness),
   return run_host(root, duration, thickness, NO))
FN(int, runMenuBarPanel, (id root, double duration, int thickness),
   return run_host(root, duration, thickness, YES))
