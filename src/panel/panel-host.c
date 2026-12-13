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

extern id objc_initWeak(id *location, id val);
extern id objc_storeWeak(id *location, id val);
extern void objc_destroyWeak(id *location);

extern double CACurrentMediaTime(void);
extern id NSStringFromRect(CGRect rect);
extern id NSStringFromSize(CGSize size);
extern id NSTemporaryDirectory(void);

extern id NSGenericException;
extern id NSRunLoopCommonModes;
extern id NSWindowDidChangeOcclusionStateNotification;
extern id NSWorkspaceDidActivateApplicationNotification;
extern id NSWorkspaceDidHideApplicationNotification;
extern id NSWorkspaceDidUnhideApplicationNotification;
extern id NSWorkspaceActiveSpaceDidChangeNotification;
extern id NSWorkspaceDidLaunchApplicationNotification;
extern id NSWorkspaceDidTerminateApplicationNotification;
extern id NSWorkspaceDidWakeNotification;
extern id NSWorkspaceScreensDidWakeNotification;
extern id NSWorkspaceSessionDidBecomeActiveNotification;
extern id NSWorkspaceApplicationKey;
extern id NSApplicationDidChangeScreenParametersNotification;

AXError (*mak4_panel_host_ax_copy)(AXUIElementRef, CFStringRef, CFTypeRef *) =
	AXUIElementCopyAttributeValue;

/* MAK4_TIMING=1: milliseconds since host start at each milestone. */
static double host_started;
static char fallback_key;
static CFStringRef const host_port_name = CFSTR("org.mak4.panel.host");

struct ns_range {
	unsigned long location;
	unsigned long length;
};

struct released_frame {
	pid_t owner;
	uint64_t identity;
	uint32_t surface;
};

#define HOST_ELIG_CAP 64
#define HOST_MEASURE_THROTTLE_SEC 0.032

struct host_elig_entry {
	pid_t pid;
	uint8_t ok;
};

struct panel_layout_snap {
	CGRect frame;
	double popup_edge;
	uint8_t visible;
};

struct host_state {
	id root;
	id presentation_key;
	id configuration;
	id model;
	id badges;
	unsigned badge_restarts;
	id windows;
	id screens;
	struct mak4_space_target *space_targets;
	size_t space_target_count;
	size_t panel_reveal_count;
	size_t panel_reveal_cap;
	id background;
	struct mak4_host_state host_state;
	id space_topology;
	id coverage;
	id fallback_items;
	id tray_layout;
	id current_panels;
	id fs_pool;
	BOOL coordinates_status;
	BOOL owns_session_endpoint;
	BOOL running;
	BOOL windows_dirty;
	BOOL front_dirty;
	BOOL appearance_switch;
	BOOL status_scan_pending;
	BOOL status_scan_queued;
	BOOL source_layouts_deferred;
	BOOL input_regions_deferred;
	BOOL status_startup_watched;
	BOOL docked;
	BOOL dock_ready;
	BOOL watching_applets;
	BOOL keyboard_active;
	BOOL awaiting_dock;
	BOOL receiving_status_capability;
	BOOL menubar_only;
	BOOL display_reconfig_registered;
	BOOL move_measure;
	BOOL finder_pid_valid;
	BOOL last_layouts_valid;
	BOOL lazy_desktop_pending;
	struct mak4_update_schedule updates;
	struct mak4_status_notice *status_registrations;
	dispatch_source_t tray_pixel_source;
	id status_pending;
	struct mak4_status_launches *status_launches;
	struct mak4_status_startup status_startup;
	struct mak4_owner_watch *status_startup_watch;
	struct mak4_owner_watch *dock_watch;
	int status_startup_token;
	int tray_thickness;
	struct mak4_window_events *window_events;
	id observers;
	struct mak4_window_moves *moves;
	struct mak4_space_state space_state;
	struct mak4_docking docking;
	struct mak4_dock_session *dock_session;
	pid_t dock_pid;
	pid_t fallback_pid;
	pid_t finder_pid;
	struct mak4_panel_motion floating_animation;
	struct mak4_panel_motion bottom_reveal_motion;
	id floating_display_link;
	id bottom_reveal_link;
	id bottom_global_monitor;
	id bottom_local_monitor;
	double *panel_reveals;
	struct panel_layout_snap *last_layouts;
	size_t last_layout_count;
	size_t last_layout_cap;
	double animation_max;
	double tray_width;
	unsigned long animation_frames;
	unsigned long snapshots;
	unsigned long dockings;
	unsigned long coverage_notices;
	unsigned long tray_pixel_rejects;
	id coverage_spaces;
	id space_coverage;
	id tray_surfaces;
	id menu_surfaces;
	id tray_pixels;
	id owner_exits;
	id status_rebinds;
	id unoccluded_windows;
	struct mak4_reveal_events *reveal_events;
	unsigned long generation;
	unsigned long fallback_token;
	struct mak4_menu_query *fallback_query;
	id fade_sources;
	mach_port_t tray_pixel_port;
	struct mak4_status_host *tray_transport;
	id source_layouts;
	struct mak4_overview overview;
	struct mak4_weak *weak_self;
	struct mak4_weak *display_reconfig_ctx;
	struct host_elig_entry elig_cache[HOST_ELIG_CAP];
	size_t elig_count;
	BOOL elig_active;
	double measure_last_time;
	dispatch_source_t measure_throttle_source;
	BOOL measure_throttle_pending;
	dispatch_source_t reveal_settle_source;
};

struct c_ivar {
	int32_t *offset;
	const char *name;
	const char *type;
	uint32_t alignment_raw;
	uint32_t size;
};

struct c_class_ro {
	uint32_t flags;
	uint32_t instance_start;
	uint32_t instance_size;
	uint32_t reserved;
	const void *ivar_layout;
	const char *name;
	const void *base_methods;
	const void *base_protocols;
	const void *ivars;
	const void *weak_ivar_layout;
	const void *base_properties;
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

static int32_t iv_docked = HOST_OFF(docked);
static int32_t iv_running = HOST_OFF(running);
static int32_t iv_floating_animation = HOST_OFF(floating_animation);
static int32_t iv_floating_display_link = HOST_OFF(floating_display_link);
static int32_t iv_space_topology = HOST_OFF(space_topology);
static int32_t iv_windows = HOST_OFF(windows);
static int32_t iv_screens = HOST_OFF(screens);
static int32_t iv_current_panels = HOST_OFF(current_panels);
static int32_t iv_space_targets = HOST_OFF(space_targets);
static int32_t iv_space_target_count = HOST_OFF(space_target_count);
static int32_t iv_panel_reveals = HOST_OFF(panel_reveals);
static int32_t iv_panel_reveal_count = HOST_OFF(panel_reveal_count);
static int32_t iv_background = HOST_OFF(background);

struct host_ivar_list {
	uint32_t entsize;
	uint32_t count;
	struct c_ivar ivars[13];
};

static const struct host_ivar_list panel_host_ivars = {
	(uint32_t)sizeof(struct c_ivar),
	13,
	{
		{ &iv_docked, "_docked", "B", 0, 1 },
		{ &iv_running, "_running", "B", 0, 1 },
		{ &iv_floating_animation, "_floatingAnimation",
		  "{mak4_panel_motion=ddd}", 3,
		  (uint32_t)sizeof(struct mak4_panel_motion) },
		{ &iv_floating_display_link, "_floatingDisplayLink", "@", 3,
		  8 },
		{ &iv_space_topology, "_spaceTopology", "@", 3, 8 },
		{ &iv_windows, "_windows", "@", 3, 8 },
		{ &iv_screens, "_screens", "@", 3, 8 },
		{ &iv_current_panels, "_currentPanels", "@", 3, 8 },
		{ &iv_space_targets, "_spaceTargets", "^v", 3, 8 },
		{ &iv_space_target_count, "_spaceTargetCount", "Q", 3, 8 },
		{ &iv_panel_reveals, "_panelReveals", "^d", 3, 8 },
		{ &iv_panel_reveal_count, "_panelRevealCount", "Q", 3, 8 },
		{ &iv_background, "_background", "@", 3, 8 },
	}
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

static struct host_state *
host_state(id self)
{
	return (struct host_state *)((char *)self + sizeof(void *));
}

static void
assign_owned(id *slot, id value)
{
	if (*slot)
		CFRelease(*slot);
	*slot = value;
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
	return cls ? MID(MID((id)cls, "alloc"), "init") : nil;
}

#define NSUTF8(s) \
        ((s) ? MSG1(id, (s), "dataUsingEncoding:", unsigned long, 4UL) : nil)
#define FSREP(s) ((s) ? MSG(const char *, (s), "fileSystemRepresentation") : 0)
#define PATHJOIN(b, c) \
        MSG1(id, (b), "stringByAppendingPathComponent:", id, (c))
#define FIRST(a) ((a) ? MID((a), "firstObject") : nil)
#define DGET(d, k) ((d) && (k) ? MSG1(id, (d), "objectForKey:", id, (k)) : nil)
#define DSET(d, k, v) ((d) && (k) && (v) ? mak4_set((d), (k), (v)) : (void)0)
#define DDEL(d, k) ((d) && (k) ? mak4_del((d), (k)) : (void)0)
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
#define FN(R, n, a, ...)     \
        R n a                \
        {                    \
                __VA_ARGS__; \
        }

FN(static pid_t, frontmost_pid, (void),
   id app = MID(mak4_ws(), "frontmostApplication");
   return app ? MSG(pid_t, app, "processIdentifier") : 0)
static pid_t
host_finder_pid(struct host_state *s)
{
	if (!s->finder_pid_valid) {
		id app = FIRST(APPS("com.apple.finder"));
		s->finder_pid = app ? MSG(pid_t, app, "processIdentifier") : 0;
		s->finder_pid_valid = YES;
	}
	return s->finder_pid;
}
FN(static void, host_weak_try,
   (struct mak4_weak * w, const char *tag, void (^fn)(id owner)),
   id owner = mak4_weak_load(w);
   if (!owner) return; mak4_try_log(tag,
                                    ^{
				      fn(owner);
				    });
   CFRelease(owner))
FN(static void, host_weak_try_rel,
   (struct mak4_weak * w, const char *tag, void (^fn)(id owner)),
   host_weak_try(w, tag, fn);
   mak4_weak_release(w))
FN(static void, cancel_timer, (dispatch_source_t * slot),
   if (*slot) dispatch_source_cancel(*slot), dispatch_release(*slot),
   *slot = NULL)
static int
arm_timer(dispatch_source_t *slot, struct mak4_weak *w, const char *tag,
          int64_t ns, uint64_t leeway, void (^fn)(id owner))
{
	dispatch_time_t when = dispatch_time(DISPATCH_TIME_NOW, ns);

	if (!*slot) {
		struct mak4_weak *wr = mak4_weak_retain(w);
		dispatch_source_t src =
			dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0,
			                       0, dispatch_get_main_queue());
		if (!src)
			return mak4_weak_release(wr), 0;
		dispatch_source_set_event_handler(src, ^{
		  host_weak_try(wr, tag, fn);
		});
		dispatch_source_set_cancel_handler(src, ^{
		  mak4_weak_release(wr);
		});
		dispatch_source_set_timer(src, when, DISPATCH_TIME_FOREVER,
		                          leeway);
		return *slot = src, dispatch_resume(src), 1;
	}
	dispatch_source_set_timer(*slot, when, DISPATCH_TIME_FOREVER, leeway);
	return 1;
}
static void
ensure_panel_reveals(struct host_state *s, size_t n)
{
	if (!s->panel_reveals)
		s->panel_reveal_cap = 0;
	if (n > s->panel_reveal_cap) {
		double *p = realloc(s->panel_reveals, n * sizeof(*p));
		if (!p) {
			s->panel_reveal_count = 0;
			return;
		}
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
FN(static struct mak4_space_target, space_target, (id window),
   struct mak4_space_target t = { 0 };
   return mak4_space_binding(window, &t), t)
FN(static void, clear_floating_display_link, (struct host_state * s),
   if (s->floating_display_link) MV(s->floating_display_link, "invalidate"),
   mak4_assign(&s->floating_display_link, nil))
static CGRect
view_screen_rect(id win, id v)
{
	CGRect wf = MSG2(CGRect, v, "convertRect:toView:", CGRect,
	                 mak4_bounds(v), id, nil);

	return MSG1(CGRect, win, "convertRectToScreen:", CGRect, wf);
}
static BOOL
host_bg_update(struct host_state *s, const char *ctx_msg)
{
	id bg_err = nil;

	if (MSG6(BOOL, s->background,
	         "updateWithConfig:targets:count:hosts:"
	         "updateAppearance:error:",
	         id, s->configuration, const struct mak4_space_target *,
	         s->space_targets, size_t, s->space_target_count, id,
	         s->windows, BOOL, NO, id *, &bg_err))
		return YES;
	fprintf(stderr, "Panel: %s failed: %s\n", ctx_msg,
	        mak4_cstr(bg_err) ? mak4_cstr(bg_err) : "unknown error");
	return NO;
}

static int
space_targets_match_frames(const struct mak4_space_target *a, size_t na,
                           const struct mak4_space_target *b, size_t nb)
{
	size_t i;

	if (!mak4_space_targets_equal(a, na, b, nb))
		return 0;
	for (i = 0; i < na; i++)
		if (!CGRectEqualToRect(a[i].frame, b[i].frame))
			return 0;
	return 1;
}

static struct mak4_space_target *
copy_space_targets(id topology, size_t *count_out, BOOL active_only,
                   BOOL *deferred_out)
{
	size_t n = mak4_space_targets(topology, NULL, 0);
	struct mak4_space_target *t = n ? calloc(n, sizeof(*t)) : NULL;
	size_t i, out = 0;

	if (deferred_out)
		*deferred_out = NO;
	n = t ? mak4_space_targets(topology, t, n) : 0;
	for (i = 0; i < n; i++)
		if (!t[i].fullscreen || mak4_space_current(&t[i], topology))
			t[out++] = t[i];
	if (active_only && out) {
		size_t keep = 0;

		for (i = 0; i < out; i++)
			if (mak4_space_current(&t[i], topology))
				keep++;
		if (keep && keep < out) {
			keep = 0;
			for (i = 0; i < out; i++)
				if (mak4_space_current(&t[i], topology))
					t[keep++] = t[i];
			out = keep;
			if (deferred_out)
				*deferred_out = YES;
		}
	}
	if (!out) {
		free(t);
		t = NULL;
	}
	*count_out = out;
	return t;
}

static id
desktop_key_in(const struct mak4_space_target *t, size_t n, id topology)
{
	size_t i;
	char key[48];

	for (i = 0; i < n; i++) {
		if (!t[i].fullscreen && mak4_space_current(&t[i], topology)) {
			mak4_space_key(&t[i], key);
			return STR(key);
		}
	}
	return STR("");
}

static id
child_with_id(id parent, id identifier)
{
	id subs = parent ? MID(parent, "subviews") : nil;
	unsigned long i, n = mak4_count(subs);
	id v, vid;

	for (i = 0; i < n; i++) {
		v = mak4_at(subs, i);
		vid = MID(v, "identifier");
		if (vid && MSG1(BOOL, vid, "isEqual:", id, identifier))
			return v;
	}
	return nil;
}

static BOOL
append_placement(id list, id window, CGRect frame, id scale, id spacing,
                 id popup, id cell, int visible, BOOL applet)
{
	id fv = MSG1(id, CLS("NSValue"), "valueWithRect:", CGRect, frame);
	CFDictionaryRef p = mak4_layout_placement(
		(CFTypeRef)window, (CFTypeRef)fv, (CFTypeRef)scale,
		(CFTypeRef)spacing, (CFTypeRef)popup, (CFTypeRef)cell, visible,
		applet);

	if (!p)
		return NO;
	MV1(list, "addObject:", id, (id)p);
	CFRelease(p);
	return YES;
}

static id
format_presentation_key(const double *poses, size_t count)
{
	char buf[1024];
	char *out = buf;
	size_t cap = sizeof(buf);
	size_t i, len = 0;
	int n;
	id key;

	if (!poses || !count)
		return STR("");
	if (count > (sizeof(buf) - 1) / 48) {
		cap = count * 48 + 1;
		out = malloc(cap);
		if (!out)
			return STR("");
	}
	out[0] = '\0';
	for (i = 0; i < count; i++) {
		n = snprintf(out + len, cap - len, "%.6f:%d,", poses[i],
		             poses[i] > 1e-6 ? 1 : 0);
		if (n < 0 || (size_t)n >= cap - len)
			break;
		len += (size_t)n;
	}
	key = STR(out);
	if (out != buf)
		free(out);
	return key;
}

/* Forward declarations for internal functions referenced before definition. */
static id host_init_root_cfg_menubar(id self, SEL cmd, id root,
                                     id configuration, BOOL menubar_only);
static void host_cancel_status_startup_watch(id self);
static void host_stop_awaiting_dock(id self);
static void host_schedule_build_windows(id self);
static void host_schedule_measure(id self);
static void host_schedule_reveal_measure(id self);
static void host_schedule_frame_refresh(id self);
static void host_schedule_frame_refresh_cov(id self, BOOL changed);
static void host_schedule_floating_frame(id self);
static void host_post_source_layouts(id self);
static void host_post_status_layout(id self);
static void host_layout_remote_menu(id self, id window, pid_t pid);
static void host_layout_remote_tray(id self, id window);
static void host_watch_applets(id self);
static void host_serve_dock(id self);
static void host_owner_exited(id self, pid_t pid);
static void host_status_owner_exited(id self, pid_t pid);
static void host_release_idle_owner(id self, pid_t pid);
static int host_cfg_floating(struct host_state *s);
static void host_attach_status_owners(id self, id discovered);
static void host_status_items_changed(id self);
static void host_status_changed(id self, id object);
static void host_menu_changed(id self, id object);
static void host_watch_owner(id self, pid_t pid);
static void host_update_fallback(id self, pid_t pid);
static void host_build_windows_impl(id self, BOOL active_only,
                                    BOOL refresh_topo);
static void host_measure(id self, SEL cmd);
static void host_layout_panels(id self, SEL cmd);
static void host_adopt_desktop(id self, SEL cmd, id key);
static void host_update_touching(id self, SEL cmd, id coverage);
static void host_repair_dock(id self, SEL cmd, id app);
static void host_reveal_space(id self, SEL cmd, uint64_t space);
static void host_remote_changed(id self, SEL cmd, id message, id kind);
static double host_status_total(id self);
static id host_tray_layout(id self);
static BOOL host_send_status_command(id self, id port, const char *verb,
                                     id argument);

static void
host_stop_owned_handles(id self)
{
	struct host_state *s = host_state(self);
	id vals;
	unsigned long i, n;

	mak4_menu_query_stop(s->fallback_query);
	s->fallback_query = NULL;
	mak4_dock_session_stop(s->dock_session);
	s->dock_session = NULL;
	mak4_owner_watch_stop(s->dock_watch);
	s->dock_watch = NULL;
	s->dock_pid = 0;
	s->dock_ready = NO;
	host_stop_awaiting_dock(self);
	if (s->watching_applets) {
		tray_applets_unwatch();
		s->watching_applets = NO;
	}
	mak4_status_launches_stop(s->status_launches);
	s->status_launches = NULL;
	mak4_status_host_stop(s->tray_transport);
	s->tray_transport = NULL;
	vals = s->owner_exits ? MID(s->owner_exits, "allValues") : nil;
	n = mak4_count(vals);
	for (i = 0; i < n; i++)
		mak4_owner_watch_stop(
			MSG(void *, mak4_at(vals, i), "pointerValue"));
	if (s->owner_exits)
		MV(s->owner_exits, "removeAllObjects");
	cancel_timer(&s->tray_pixel_source);
}

static void
clear_bottom_reveal_link(struct host_state *s)
{
	if (s->bottom_reveal_link) {
		MV(s->bottom_reveal_link, "invalidate");
		mak4_assign(&s->bottom_reveal_link, nil);
	}
	s->bottom_reveal_motion = (struct mak4_panel_motion){ 0.0, 0.0, 0.0 };
}

static void
clear_bottom_reveal_timer(struct host_state *s)
{
	id *mons[2] = { &s->bottom_global_monitor, &s->bottom_local_monitor };
	size_t i;

	clear_bottom_reveal_link(s);
	for (i = 0; i < 2; i++) {
		if (*mons[i]) {
			MV1(CLS("NSEvent"), "removeMonitor:", id, *mons[i]);
			assign_owned(mons[i], nil);
		}
	}
}

static void host_display_reconfig_cb(CGDirectDisplayID display,
                                     CGDisplayChangeSummaryFlags flags,
                                     void *ctx);

static void
clear_display_reconfig(struct host_state *s)
{
	if (s->display_reconfig_registered) {
		CGDisplayRemoveReconfigurationCallback(
			host_display_reconfig_cb, s->display_reconfig_ctx);
		s->display_reconfig_registered = NO;
	}
	if (s->display_reconfig_ctx) {
		mak4_weak_release(s->display_reconfig_ctx);
		s->display_reconfig_ctx = NULL;
	}
}

static void sync_bottom_reveal_timer(id self);
static void host_watch_running_apps(struct host_state *s);

static void
disarm_measure_throttle(struct host_state *s)
{
	if (s->measure_throttle_source)
		dispatch_source_set_timer(s->measure_throttle_source,
		                          DISPATCH_TIME_FOREVER,
		                          DISPATCH_TIME_FOREVER, 0);
	s->measure_throttle_pending = NO;
}

static void
host_elig_reset(struct host_state *s, BOOL active)
{
	s->elig_count = 0;
	s->elig_active = active;
}

static void
host_elig_end(struct host_state **sp)
{
	if (*sp)
		host_elig_reset(*sp, NO);
}

static BOOL
host_has_menu_surfaces(struct host_state *s, pid_t pid)
{
	return pid > 0 &&
	       mak4_count(DGET(s->menu_surfaces, mak4_integer(pid))) > 0;
}

static BOOL
host_coverage_eligible(struct host_state *s, pid_t pid)
{
	size_t i;
	int ok;

	if (pid <= 0)
		return NO;
	if (s->elig_active) {
		for (i = 0; i < s->elig_count; i++)
			if (s->elig_cache[i].pid == pid)
				return s->elig_cache[i].ok != 0;
	}
	ok = mak4_coverage_owner_eligible(pid) != 0;
	if (s->elig_active && s->elig_count < HOST_ELIG_CAP)
		s->elig_cache[s->elig_count++] =
			(struct host_elig_entry){ pid, (uint8_t)ok };
	return ok != 0;
}

static BOOL
host_needs_moves(struct host_state *s)
{
	return (mak4_flag(mak4_get(s->configuration, "integrated")) &&
	        host_cfg_floating(s)) ||
	       mak4_coverage_needed((CFDictionaryRef)s->configuration) != 0;
}

static void
host_window_moves(id owner)
{
	struct host_state *s = host_state(owner);
	double now = CACurrentMediaTime();
	double elapsed = now - s->measure_last_time;
	int64_t ns;

	if (!s->running)
		return;
	if (s->measure_last_time <= 0.0 ||
	    elapsed >= HOST_MEASURE_THROTTLE_SEC) {
		disarm_measure_throttle(s);
		s->measure_last_time = now;
		s->move_measure = YES;
		host_schedule_measure(owner);
		return;
	}
	if (s->measure_throttle_pending)
		return;
	ns = (int64_t)((HOST_MEASURE_THROTTLE_SEC - elapsed) *
	               (double)NSEC_PER_SEC);
	if (!arm_timer(&s->measure_throttle_source, s->weak_self,
	               "throttledMeasure", ns, 4 * NSEC_PER_MSEC, ^(id o) {
			 struct host_state *hs = host_state(o);

			 if (!hs->running || !hs->measure_throttle_pending)
				 return;
			 disarm_measure_throttle(hs);
			 hs->measure_last_time = CACurrentMediaTime();
			 hs->move_measure = YES;
			 host_schedule_measure(o);
		       })) {
		s->measure_last_time = now;
		s->move_measure = YES;
		host_schedule_measure(owner);
		return;
	}
	s->measure_throttle_pending = YES;
}

static void
host_sync_moves(id self, struct host_state *s)
{
	struct mak4_weak *w = s->weak_self;

	(void)self;
	if (!s->running || !host_needs_moves(s)) {
		if (s->moves) {
			mak4_window_moves_destroy(s->moves);
			s->moves = NULL;
		}
		return;
	}
	if (!s->moves) {
		s->moves = mak4_window_moves_create(^{
		  host_weak_try(w, "windowMoves", ^(id o) {
		    host_window_moves(o);
		  });
		});
		host_watch_running_apps(s);
	}
}

static void
host_stop_event_handles(id self)
{
	struct host_state *s = host_state(self);

	clear_bottom_reveal_timer(s);
	cancel_timer(&s->reveal_settle_source);
	cancel_timer(&s->measure_throttle_source);
	s->measure_throttle_pending = NO;
	clear_display_reconfig(s);
	mak4_overview_stop(&s->overview);
	mak4_status_notice_stop(s->status_registrations);
	s->status_registrations = NULL;
	mak4_window_events_stop(s->window_events);
	s->window_events = NULL;
	mak4_window_moves_destroy(s->moves);
	s->moves = NULL;
	mak4_reveal_events_stop(s->reveal_events);
	s->reveal_events = NULL;
	mak4_docking_clear(&s->docking);
	mak4_space_clear(&s->space_state);
}

static void
clear_observers(struct host_state *s)
{
	unsigned long i, n = mak4_count(s->observers);

	for (i = 0; i < n; i++) {
		id pair = mak4_at(s->observers, i);

		MV1(mak4_at(pair, 0), "removeObserver:", id, mak4_at(pair, 1));
	}
	mak4_assign(&s->observers, nil);
}

static void
reset_floating_motion(struct host_state *s)
{
	double base = host_cfg_floating(s) ? 1.0 : 0.0;

	s->floating_animation = (struct mak4_panel_motion){ base, base, 0 };
	mak4_panel_bg_set_floatingness(base);
}

static void host_close_windows(id self, id windows, BOOL finish_menu);

static void
host_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSObject") };
	struct host_state *s = host_state(self);
	id *slots[] = { &s->root,
	                &s->presentation_key,
	                &s->configuration,
	                &s->model,
	                &s->windows,
	                &s->screens,
	                &s->background,
	                &s->space_topology,
	                &s->coverage,
	                &s->fallback_items,
	                &s->tray_layout,
	                &s->current_panels,
	                &s->fs_pool,
	                &s->status_pending,
	                &s->observers,
	                &s->coverage_spaces,
	                &s->space_coverage,
	                &s->tray_surfaces,
	                &s->menu_surfaces,
	                &s->tray_pixels,
	                &s->owner_exits,
	                &s->status_rebinds,
	                &s->unoccluded_windows,
	                &s->fade_sources,
	                &s->source_layouts };
	size_t i;

	if (s->weak_self) {
		objc_storeWeak(&s->weak_self->target, nil);
		dispatch_async_f(dispatch_get_main_queue(), s->weak_self,
		                 weak_release_async);
		s->weak_self = NULL;
	}
	clear_floating_display_link(s);
	host_cancel_status_startup_watch(self);
	clear_observers(s);
	if (s->badges) {
		mak4_dock_badges_stop(s->badges);
		mak4_assign(&s->badges, nil);
	}
	if (s->fs_pool) {
		host_close_windows(self, MID(s->fs_pool, "allValues"), NO);
		MV(s->fs_pool, "removeAllObjects");
	}
	host_stop_owned_handles(self);
	host_stop_event_handles(self);
	mak4_host_state_clear(&s->host_state);
	free(s->space_targets);
	s->space_targets = NULL;
	free(s->panel_reveals);
	s->panel_reveals = NULL;
	free(s->last_layouts);
	s->last_layouts = NULL;
	for (i = 0; i < LEN(slots); i++)
		mak4_assign(slots[i], nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

FN(static id, host_init_root_cfg, (id self, SEL cmd, id root, id cfg),
   return host_init_root_cfg_menubar(self, cmd, root, cfg, NO))

static int
host_cfg_floating(struct host_state *s)
{
	return mak4_surface_config(s->configuration).floating != 0;
}

static id
host_init_root_cfg_menubar(id self, SEL cmd, id root, id configuration,
                           BOOL menubar_only)
{
	struct objc_super super = { self, objc_getClass("NSObject") };
	struct host_state *s;
	static const char *const keys[2] = { "panelAssets", "taskAssets" };
	static const char *const roles[2] = { "panel", "tasks" };
	static const char *const defs[2] = { "assets/panel", "assets/tasks" };
	id config, path, abs_path;
	char resolved[PATH_MAX], legacy[PATH_MAX];
	size_t i, nkeys;

	(void)cmd;
	self = ((id (*)(struct objc_super *, SEL))objc_msgSendSuper)(
		&super, sel_registerName("init"));
	if (!self)
		return nil;
	s = host_state(self);
	s->weak_self = mak4_weak_new(self);
	config = configuration ? MID(configuration, "mutableCopy") :
	                         MC("NSMutableDictionary", "new");
	s->menubar_only = menubar_only;
	mak4_assign(&s->root, root);
	nkeys = menubar_only ? 1 : 2;
	for (i = 0; i < nkeys; i++) {
		path = mak4_get_string(config, keys[i]);
		if (!path)
			path = mak4_asset_dir(FSREP(root), roles[i], resolved,
			                      sizeof(resolved)) ?
			               STR(resolved) :
			               STR(defs[i]);
		host_need(mak4_kind(path, "NSString") && mak4_length(path) > 0,
		          "theme asset directory must be a path");
		path = STR(
			mak4_asset_path(FSREP(path), legacy, sizeof(legacy)));
		abs_path = MSG(BOOL, path, "isAbsolutePath") ?
		                   path :
		                   PATHJOIN(root, path);
		mak4_put(config, keys[i], abs_path);
	}
	assign_owned(&s->configuration, config);
	reset_floating_motion(s);
	if (!menubar_only)
		mak4_assign(&s->model, mak4_dock_items_create());
	assign_owned(&s->windows, MC("NSMutableArray", "new"));
	mak4_assign(&s->background, mak4_panel_bg_create());
	s->coordinates_status = YES;
	mak4_assign(&s->fade_sources, mak4_fade_sources_create());
	assign_owned(&s->source_layouts, create_source_layouts());
	{
		id *dicts[] = { &s->tray_surfaces,  &s->tray_pixels,
		                &s->status_rebinds, &s->owner_exits,
		                &s->menu_surfaces,  &s->fs_pool };
		for (i = 0; i < LEN(dicts); i++)
			assign_owned(dicts[i],
			             MC("NSMutableDictionary", "new"));
	}
	mak4_assign(&s->unoccluded_windows,
	            MSG1(id, CLS("NSHashTable"), "hashTableWithOptions:",
	                 unsigned long, PTR_WEAK_POINTER));
	return self;
}

FN(static BOOL, host_overview_active, (id self, SEL cmd), (void)cmd;
   return mak4_overview_active(&host_state(self)->overview) != 0)
FN(static BOOL, host_menubar_only, (id self, SEL cmd), (void)cmd;
   return host_state(self)->menubar_only)
FN(static BOOL, host_coordinates_status, (id self, SEL cmd), (void)cmd;
   return host_state(self)->coordinates_status)
FN(static void, host_set_coordinates_status, (id self, SEL cmd, BOOL v),
   (void)cmd;
   host_state(self)->coordinates_status = v != 0)
FN(static BOOL, host_owns_session_endpoint, (id self, SEL cmd), (void)cmd;
   return host_state(self)->owns_session_endpoint)
FN(static void, host_set_owns_session_endpoint, (id self, SEL cmd, BOOL v),
   (void)cmd;
   host_state(self)->owns_session_endpoint = v != 0)
FN(static id, host_composition_in, (id w),
   return w ? child_with_id(MID(w, "contentView"), STR("mak4.panel-body")) :
              nil)
static char fallback_left_key;
FN(static id, host_fallback_in, (id w),
   return w ? objc_getAssociatedObject(w, &fallback_key) : nil)
static void
set_layer_view(id v)
{
	SB(v, "setWantsLayer:", YES);
	SL(v, "setLayerContentsRedrawPolicy:", REDRAW_ON_SET_NEEDS_DISPLAY);
}
static id
make_layer_view(CGRect f, const char *ident)
{
	id v = MSG1(id, MID(CLS("NSView"), "alloc"), "initWithFrame:", CGRect,
	            f);

	if (ident)
		S1(v, "setIdentifier:", STR(ident));
	set_layer_view(v);
	return v;
}
static void
host_foreach_rv(struct host_state *s, void (^fn)(id v))
{
	Class rv_cls = mak4_remote_surface_view_class();
	unsigned long wi, nwin = mak4_count(s->windows), si, ns;

	for (wi = 0; wi < nwin; wi++) {
		id comp = host_composition_in(mak4_at(s->windows, wi));
		id subs = comp ? MID(comp, "subviews") : nil;

		for (si = 0, ns = mak4_count(subs); si < ns; si++) {
			id v = mak4_at(subs, si);
			if (ISCLS(v, rv_cls))
				fn(v);
		}
	}
}

static id
host_ensure_fallback_in(id self, id window)
{
	struct host_state *s = host_state(self);
	id fb = host_fallback_in(window), comp, font_num, font, fg, left_num;
	double font_sz;
	Class ax_cls;

	if (fb || !window)
		return fb;
	comp = host_composition_in(window);
	if (!comp)
		return nil;
	ax_cls = mak4_ax_menu_view_class();
	fb = MSG1(id, MID((id)ax_cls, "alloc"), "initWithFrame:", CGRect,
	          mak4_bounds(comp));
	set_layer_view(fb);
	objc_setAssociatedObject(window, &fallback_key, fb,
	                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	font_num = mak4_get(s->configuration, "fontSize");
	font_sz =
		fmin(fmax(font_num ? mak4_double(font_num) : 14.0, 8.0), 32.0);
	font = MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat, font_sz);
	MV1(fb, "setFont:", id, font);
	fg = mak4_surface_color(mak4_get(s->configuration, "text"),
	                        MC("NSColor", "whiteColor"));
	MV1(fb, "setForeground:", id, fg);
	MV1(fb, "setPanelAssets:", id,
	    mak4_get(s->configuration, "panelAssets"));
	MV1(fb, "setHighlightedText:", id, mak4_applet_hover_foreground(fg));
	left_num = objc_getAssociatedObject(window, &fallback_left_key);
	MV1(fb, "setContentLeft:", CGFloat,
	    left_num ? mak4_double(left_num) : 0.0);
	MV1(comp, "addSubview:", id, fb);
	CFRelease(fb);
	return fb;
}

static id
host_view_in(id self, SEL cmd, id window)
{
	id comp = host_composition_in(window);
	id subs = comp ? MID(comp, "subviews") : nil;
	Class pv_cls = mak4_panel_preview_class();
	unsigned long i, n = mak4_count(subs);
	id v;

	(void)self;
	(void)cmd;
	for (i = 0; i < n; i++) {
		v = mak4_at(subs, i);
		if (MSG1(BOOL, v, "isKindOfClass:", id, (id)pv_cls))
			return v;
	}
	return nil;
}

static id
host_current_window(id self, struct mak4_space_target *out)
{
	struct host_state *s = host_state(self);
	unsigned long i, n = mak4_count(s->windows);
	id w;
	struct mak4_space_target t;

	for (i = 0; i < n; i++) {
		w = mak4_at(s->windows, i);
		t = space_target(w);
		if (mak4_space_current(&t, s->space_topology)) {
			if (out)
				*out = t;
			return w;
		}
	}
	return nil;
}

static id
host_tray_port_for_pid(id self, pid_t pid)
{
	struct host_state *s = host_state(self);
	id first = FIRST(DGET(s->tray_surfaces, mak4_integer(pid)));
	id port = first ? mak4_get(first, "port") : nil;

	return mak4_kind(port, "NSString") ? port : nil;
}

static double *
host_copy_poses_at(id self, double now)
{
	struct host_state *s = host_state(self);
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
	struct host_state *s = host_state(self);
	unsigned long i, n = mak4_count(windows);
	id w, fb, v;

	for (i = 0; i < n; i++) {
		w = mak4_at(windows, i);
		fb = host_fallback_in(w);
		if (s->unoccluded_windows)
			S1(s->unoccluded_windows, "removeObject:", w);
		if (fb)
			MV(fb, "clear");
		if (finish_menu) {
			if (fb)
				MV(fb, "finishMenuWork");
		} else {
			MV1(w, "setIdentifier:", id, nil);
		}
		v = host_view_in(self, NULL, w);
		if (v)
			MV(v, "stop");
		MV(w, "close");
	}
}

static double
host_slot_reveal_fallback(const struct mak4_space_target *t)
{
	return (t && t->fullscreen) ? 0.0 : 1.0;
}

static double
host_effective_reveal(struct host_state *s, size_t i, BOOL active,
                      int refresh_fs)
{
	struct mak4_space_target target;
	char key[48];
	double v;

	if (!s || i >= s->space_target_count)
		return 0.0;
	target = s->space_targets[i];
	if (mak4_surface_config(s->configuration).location ==
	    MAK4_PANEL_LOCATION_BOTTOM) {
		if (!target.fullscreen)
			return 1.0;
		if (!active || !s->panel_reveals || i >= s->panel_reveal_count)
			return 0.0;
		v = s->panel_reveals[i];
		return isfinite(v) && v > 0.0 ? v : 0.0;
	}
	mak4_space_key(&target, key);
	if (target.fullscreen) {
		if (!active)
			return 0.0;
		v = mak4_space_reveal_default(&s->space_state, key,
		                              target.space, refresh_fs ? 1 : 0,
		                              0.0);
		return isfinite(v) && v > 0.0 ? v : 0.0;
	}
	if (!active)
		return 1.0;
	v = mak4_space_reveal_default(&s->space_state, key, target.space, 0,
	                              1.0);
	return isfinite(v) && v >= 0.0 ? v : 1.0;
}

static BOOL
host_apply_panel_visibility(struct host_state *s, id window,
                            const struct mak4_space_target *target,
                            BOOL on_space, double reveal, BOOL defer_order,
                            id order_in, id order_out)
{
	BOOL want_visible = isfinite(reveal) && reveal > 0.0 &&
	                    (!target || !target->fullscreen || on_space);
	BOOL visible;

	if (!window)
		return NO;
	mak4_panel_bg_set_visible(window, want_visible && on_space);
	visible = mak4_visible(window);
	if (!want_visible) {
		if (s->unoccluded_windows)
			S1(s->unoccluded_windows, "removeObject:", window);
		if (!visible)
			return NO;
		if (defer_order && order_out) {
			mak4_add(order_out, window);
		} else {
			S1(window, "orderOut:", nil);
			mak4_panel_bg_set_visible(window, NO);
		}
		return YES;
	}
	if (visible)
		return NO;
	if (defer_order && order_in) {
		mak4_add(order_in, window);
	} else {
		mak4_panel_material_refresh(MID(window, "contentView"));
		MV(window, "displayIfNeeded");
		MV(CLS("CATransaction"), "flush");
		MV(window, "orderFrontRegardless");
	}
	return YES;
}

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
	id win, screen, link;

	if (!*slot) {
		win = host_current_window(self, NULL);
		screen = win ? MID(win, "screen") : nil;
		if (!screen)
			screen = MC("NSScreen", "mainScreen");
		if (!screen)
			screen = FIRST(mak4_screens());
		if (!screen)
			return;
		link = MSG2(id, screen, "displayLinkWithTarget:selector:", id,
		            self, SEL, sel_registerName(sel));
		mak4_assign(slot, link);
		MV2(*slot, "addToRunLoop:forMode:", id,
		    MC("NSRunLoop", "mainRunLoop"), id, NSRunLoopCommonModes);
	}
	MV1(*slot, "setPaused:", BOOL, NO);
}

static void
host_update_occlusion(id self, id window)
{
	struct host_state *s = host_state(self);
	struct mak4_space_target target;
	unsigned long idx;
	BOOL visible, had;
	unsigned long occ;

	if (!window)
		return;
	target = space_target(window);
	idx = s->windows ? MSG1(unsigned long, s->windows,
	                        "indexOfObjectIdenticalTo:", id, window) :
	                   (unsigned long)LONG_MAX;
	if (target.fullscreen) {
		BOOL on_space =
			mak4_space_current(&target, s->space_topology) != 0;
		double rv = (s->panel_reveals && idx < s->panel_reveal_count) ?
		                    s->panel_reveals[idx] :
		                    0.0;
		BOOL top = mak4_surface_config(s->configuration).location !=
		           MAK4_PANEL_LOCATION_BOTTOM;
		double live = (top && on_space && isfinite(rv) && rv > 0.0) ?
		                      mak4_space_reveal_read(target.space) :
		                      rv;

		if (!on_space || !(isfinite(rv) && rv > 0.0) ||
		    (top && !(isfinite(live) && live > 0.0))) {
			if (s->panel_reveals && idx < s->panel_reveal_count)
				s->panel_reveals[idx] = 0.0;
			host_apply_panel_visibility(s, window, &target,
			                            on_space, 0.0, NO, nil,
			                            nil);
			return;
		}
	}
	occ = MSG(unsigned long, window, "occlusionState");
	visible = mak4_visible(window) && (occ & OCCLUSION_VISIBLE) != 0;
	had = MSG1(BOOL, s->unoccluded_windows, "containsObject:", id, window);
	if (visible == had)
		return;
	if (visible) {
		S1(s->unoccluded_windows, "addObject:", window);
		mak4_panel_bg_set_visible(window, YES);
		mak4_panel_material_refresh(MID(window, "contentView"));
		MV(CLS("CATransaction"), "flush");
	} else {
		MV1(s->unoccluded_windows, "removeObject:", id, window);
		mak4_panel_bg_set_visible(window, NO);
	}
}

static id
host_fade_windows(id self, SEL cmd)
{
	struct host_state *s = host_state(self);
	id res = MC("NSMutableString", "string");
	uint64_t current = 0;
	unsigned long i, n = mak4_count(s->windows);
	id window;
	struct mak4_space_target target;

	(void)cmd;
	for (i = 0; i < n; i++) {
		window = mak4_at(s->windows, i);
		target = space_target(window);
		if (s->space_target_count &&
		    target.display == s->space_targets[0].display &&
		    mak4_space_current(&target, s->space_topology))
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
	struct host_state *s = host_state(self);
	id data;

	(void)cmd;
	if (s->menubar_only || !s->owns_session_endpoint)
		return;
	mak4_fade_sources_set_pending(s->fade_sources, 1);
	data = NSUTF8(host_fade_windows(self, NULL));
	if (data && mak4_fade_channel_publish(MSG(const char *, data, "bytes"),
	                                      MSG(size_t, data, "length")))
		mak4_fade_sources_set_pending(s->fade_sources, 0);
}

static id
host_status(id self, SEL cmd)
{
	struct host_state *s = host_state(self);
	id report = MC("NSMutableString", "string");
	double *poses = host_copy_poses_at(self, CACurrentMediaTime());
	id first_scr = FIRST(mak4_screens());
	CGFloat top = first_scr ?
	                      CGRectGetMaxY(MSG(CGRect, first_scr, "frame")) :
	                      0.0;
	Class rv_cls = mak4_remote_surface_view_class();
	unsigned long i, nwin = mak4_count(s->windows);
	unsigned long nscr = mak4_count(s->screens);

	(void)cmd;
	appendf(report,
	        "PASS: panel host replies; pid=%d space=%llu front=%d "
	        "overview=%d\n",
	        getpid(), (unsigned long long)mak4_native_space(),
	        frontmost_pid(), mak4_overview_active(&s->overview));
	if (!s->menubar_only) {
		id docks = APPS("com.apple.dock");
		id first_dock = FIRST(docks);

		appendf(report,
		        "  nativeDock=%s pid=%d replacement=%s "
		        "appDockMenus=%zu\n",
		        mak4_count(docks) ? "running" : "stopped",
		        first_dock ?
		                MSG(pid_t, first_dock, "processIdentifier") :
		                0,
		        s->dock_ready ? "retired" : "pending",
		        mak4_app_menu_port_count());
	}
	appendf(report, "  animationFrames=%lu animationMaxMs=%.3f\n",
	        s->animation_frames, s->animation_max * 1000.0);
	for (i = 0; i < nwin && i < nscr && i < s->space_target_count; i++) {
		id window = mak4_at(s->windows, i);
		id scr = mak4_at(s->screens, i);
		id dd = MID(scr, "deviceDescription");
		uint32_t display =
			MSG(uint32_t, mak4_get(dd, "NSScreenNumber"),
			    "unsignedIntValue");
		CGRect scr_frame = MSG(CGRect, scr, "frame");
		CGRect win_frame = mak4_frame(window);
		struct mak4_surface surf = mak4_surface_for(
			s->configuration, scr_frame,
			s->space_targets[i].fullscreen,
			(poses && i < s->space_target_count) ? poses[i] : 0.0);
		unsigned long tray_layers = 0, menu_layers = 0;
		unsigned long raster_layers = 0, applet_layers = 0;
		id trays = MC("NSMutableString", "string");
		id comp = host_composition_in(window);
		id subs = comp ? MID(comp, "subviews") : nil;
		unsigned long j, nsub = mak4_count(subs);
		id view;

		appendf(report,
		        "  display=%u space=%llu visible=%d onSpace=%d "
		        "fullscreen=%d wall=%llu frame=%s pose=%g\n"
		        "    panelHeight=%g nativeMenuHeight=%d docked=%d "
		        "dockings=%lu coverageNotices=%lu watchedApps=%zu "
		        "windowSnapshots=%lu\n",
		        display,
		        (unsigned long long)s->space_targets[i].parent,
		        (int)mak4_visible(window),
		        (int)MSG(BOOL, window, "isOnActiveSpace"),
		        s->space_targets[i].fullscreen,
		        (unsigned long long)(s->space_targets[i].fullscreen ?
		                                     s->space_targets[i]
		                                             .space :
		                                     0),
		        mak4_cstr(NSStringFromRect(win_frame)),
		        (poses && i < s->space_target_count) ? poses[i] : -1.0,
		        surf.thickness, mak4_native_menubar_height(display),
		        (int)s->docked, s->dockings, s->coverage_notices,
		        mak4_window_moves_count(s->moves), s->snapshots);
		for (j = 0; j < nsub; j++) {
			id child = mak4_at(subs, j);
			id cid;

			if (!ISCLS(child, rv_cls))
				continue;
			cid = MID(child, "identifier");
			if (PREFIX(cid, "tray/")) {
				CGRect f = view_screen_rect(window, child);
				id ap;

				tray_layers++;
				raster_layers += (MID(child, "pixels") != nil);
				applet_layers +=
					MB(child, "hasAppletLayer") ? 1 : 0;
				appendf(trays, " %s={%g,%g %gx%g}",
				        mak4_cstr(cid), CGRectGetMinX(f),
				        top - CGRectGetMaxY(f),
				        CGRectGetWidth(f), CGRectGetHeight(f));
				if ((ap = MID(child, "applet"))) {
					const char *shown =
						MSG(const char *, child,
						    "appletShown");
					appendf(trays, "=%s",
					        shown ? shown : "");
				}
			} else if (mak4_eqs(cid, "remote-menu")) {
				menu_layers++;
			}
		}
		appendf(report,
		        "    trayLayers=%lu rasterLayers=%lu "
		        "appletLayers=%lu pixelRejects=%lu menuLayers=%lu "
		        "popupEdge=%g%s\n",
		        tray_layers, raster_layers, applet_layers,
		        s->tray_pixel_rejects, menu_layers,
		        top - mak4_panel_popup_edge(window), mak4_cstr(trays));
		view = host_view_in(self, NULL, window);
		if (s->menubar_only) {
			appendf(report,
			        "    menuStart=%g statusWidth=%g "
			        "trayRight=%g\n",
			        view ? MD(view, "menuStart") : 0.0,
			        host_status_total(self),
			        CGRectGetMinX(win_frame) +
			                (view ? MSG(CGFloat, view,
			                            "trayRight") :
			                        0.0));
		} else {
			id ta = view ? MID(view, "taskApplet") : nil;
			id btns = ta ? MID(ta, "taskButtons") : nil;
			unsigned long k, nbtn = mak4_count(btns);
			CGRect tf = view ? MSG(CGRect, view, "tasksFrame") :
			                   CGRectZero;

			appendf(report,
			        "    tasks=%s menuStart=%g statusWidth=%g "
			        "trayRight=%g",
			        mak4_cstr(NSStringFromRect(tf)),
			        view ? MD(view, "menuStart") : 0.0,
			        host_status_total(self),
			        CGRectGetMinX(win_frame) +
			                (view ? MSG(CGFloat, view,
			                            "trayRight") :
			                        0.0));
			for (k = 0; k < nbtn; k++) {
				id btn = mak4_at(btns, k);
				CGRect bf = MSG(CGRect, btn, "frame");
				id irv = MSG1(id, btn, "valueForKey:", id,
				              STR("iconRect"));
				CGRect ir =
					irv ? MSG(CGRect, irv, "rectValue") :
					      CGRectZero;

				appendf(report, " [%s icon=%s]",
				        mak4_cstr(NSStringFromRect(bf)),
				        mak4_cstr(NSStringFromRect(ir)));
			}
			appendf(report, "\n");
		}
	}
	free(poses);
	return report;
}

static id
host_snapshot(id self, SEL cmd, id directory)
{
	struct host_state *s = host_state(self);
	id written = MC("NSMutableString", "string");
	id fm = MID(CLS("NSFileManager"), "defaultManager");
	id empty = MID(CLS("NSDictionary"), "dictionary");
	unsigned long i, n = mak4_count(s->windows);
	char name[64];

	(void)cmd;
	MSG4(BOOL, fm,
	     "createDirectoryAtPath:withIntermediateDirectories:"
	     "attributes:error:",
	     id, directory, BOOL, YES, id, nil, id *, NULL);
	for (i = 0; i < n; i++) {
		id content = MID(mak4_at(s->windows, i), "contentView");
		CGRect bounds = MSG(CGRect, content, "bounds");
		id rep = MSG1(id, content,
		              "bitmapImageRepForCachingDisplayInRect:", CGRect,
		              bounds);
		id path, png;

		if (!rep)
			continue;
		snprintf(name, sizeof(name), "panel-%lu.png", i);
		path = PATHJOIN(directory, STR(name));
		MV2(content, "cacheDisplayInRect:toBitmapImageRep:", CGRect,
		    bounds, id, rep);
		png = MSG2(id, rep, "representationUsingType:properties:",
		           unsigned long, IMG_TYPE_PNG, id, empty);
		if (png && MSG2(BOOL, png, "writeToFile:atomically:", id, path,
		                BOOL, YES))
			appendf(written, "%s %ldx%ld px for %s\n",
			        mak4_cstr(path), MSG(long, rep, "pixelsWide"),
			        MSG(long, rep, "pixelsHigh"),
			        mak4_cstr(NSStringFromSize(bounds.size)));
	}
	return written;
}

static void
host_display_reconfig_cb(CGDirectDisplayID display,
                         CGDisplayChangeSummaryFlags flags, void *ctx)
{
	struct mak4_weak *w = ctx;

	(void)display;
	if (flags & kCGDisplayBeginConfigurationFlag)
		return;
	mak4_weak_retain(w);
	dispatch_async(dispatch_get_main_queue(), ^{
	  host_weak_try_rel(w, "displayReconfig", ^(id owner) {
	    if (host_state(owner)->running)
		    host_schedule_build_windows(owner);
	  });
	});
}

static void
host_build_windows_impl(id self, BOOL active_only, BOOL refresh_topo)
{
	struct host_state *s = host_state(self);
	size_t ntargets = 0, i;
	struct mak4_space_target *targets;
	id previous, expanded, live_spaces, cur_panels, to_close;
	double *poses;
	Class pv_cls = mak4_panel_preview_class();
	struct mak4_weak *weak_host;
	id clock_val;
	BOOL draws_chrome, deferred = NO;
	unsigned long p, nleft;

	if (!s->running)
		return;
	s->move_measure = NO;
	s->last_layouts_valid = NO;
	if (refresh_topo || !s->space_topology)
		mak4_assign(&s->space_topology,
		            mak4_native_managed_displays());
	mak4_space_reveals_reset(&s->space_state);
	if (!(targets = copy_space_targets(s->space_topology, &ntargets,
	                                   active_only, &deferred))) {
		fprintf(stderr, "Panel: native menu-Space topology "
		                "unavailable; awaiting display update\n");
		return;
	}
	if (active_only)
		s->lazy_desktop_pending = deferred;
	else
		s->lazy_desktop_pending = NO;
	clear_floating_display_link(s);
	clear_bottom_reveal_link(s);
	cancel_timer(&s->reveal_settle_source);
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

		MV1(expanded, "addObject:", id, s->space_targets[i].screen);
		mak4_space_key(&s->space_targets[i], key);
		MV1(live_spaces, "addObject:", id, STR(key));
	}
	mak4_space_retain(&s->space_state, &s->docking, (CFSetRef)live_spaces);
	CFRelease(live_spaces);
	mak4_space_seed_fronts(&s->space_state, s->space_topology);
	assign_owned(&s->screens, expanded);

	clock_val = mak4_get(s->configuration, "clock");
	draws_chrome = clock_val ? mak4_flag(clock_val) != 0 : YES;
	weak_host = s->weak_self;
	for (i = 0; i < ntargets; i++) {
		struct mak4_space_target target = s->space_targets[i];
		id existing = nil;
		BOOL reused_fs = NO;
		unsigned long j, nprev = mak4_count(previous);
		struct mak4_surface surface;
		id window, clip, composition, view, body_config;

		for (j = 0; j < nprev; j++) {
			id cand = mak4_at(previous, j);
			struct mak4_space_target bound = space_target(cand);

			if (mak4_space_targets_equal(&bound, 1, &target, 1)) {
				existing = cand;
				break;
			}
		}
		if (!existing && target.fullscreen) {
			for (j = 0; j < nprev; j++) {
				id cand = mak4_at(previous, j);
				struct mak4_space_target bound =
					space_target(cand);

				if (bound.fullscreen &&
				    bound.display == target.display) {
					existing = cand;
					reused_fs = YES;
					break;
				}
			}
			if (!existing && s->fs_pool) {
				id dkey = mak4_integer(target.display);

				existing = DGET(s->fs_pool, dkey);
				if (existing) {
					CFRetain(existing);
					DDEL(s->fs_pool, dkey);
					reused_fs = YES;
				}
			}
		}
		if (existing) {
			if (reused_fs) {
				id fb = host_fallback_in(existing);

				if (s->unoccluded_windows)
					MV1(s->unoccluded_windows,
					    "removeObject:", id, existing);
				if (fb)
					MV(fb, "clear");
			}
			mak4_space_bind(existing, &target);
			mak4_add(s->windows, existing);
			if (reused_fs &&
			    MSG1(unsigned long, previous,
			         "indexOfObjectIdenticalTo:", id,
			         existing) == (unsigned long)LONG_MAX)
				CFRelease(existing);
			else
				MV1(previous, "removeObjectIdenticalTo:", id,
				    existing);
			continue;
		}
		surface =
			mak4_panel_bg_surface(s->configuration, target.screen,
			                      target.fullscreen != 0);
		window = MSG4(id, MID(CLS("NSPanel"), "alloc"),
		              "initWithContentRect:styleMask:backing:defer:",
		              CGRect, surface.window, unsigned long,
		              STYLE_BORDERLESS | STYLE_NONACTIVATING,
		              unsigned long, BACKING_BUFFERED, BOOL, NO);
		{
			static const char *const wbools[] = {
				"setReleasedWhenClosed:",
				"setHidesOnDeactivate:", "setOpaque:",
				"setHasShadow:", "setIgnoresMouseEvents:"
			};
			size_t bi;
			S1(window, "setIdentifier:", STR("mak4.panel"));
			SL(window, "setAnimationBehavior:", 2L);
			for (bi = 0; bi < LEN(wbools); bi++)
				SB(window, wbools[bi], NO);
			SB(window, "setAcceptsMouseMovedEvents:", YES);
			S1(window,
			   "setBackgroundColor:", MC("NSColor", "clearColor"));
			SL(window, "setLevel:", MAK4_PANEL_BG_LEVEL);
		}
		mak4_space_bind(window, &target);
		milestone("panel window bound");

		clip = make_layer_view(
			CGRectMake(0, 0, CGRectGetWidth(surface.window),
			           CGRectGetHeight(surface.window)),
			NULL);
		composition = make_layer_view(
			CGRectMake(0, 0, CGRectGetWidth(surface.frame),
			           surface.thickness),
			"mak4.panel-body");
		S1(clip, "addSubview:", composition);

		view = MSG2(id, MID((id)pv_cls, "alloc"),
		            "initWithRoot:model:", id, s->root, id, s->model);
		milestone("panel preview initialized");
		set_layer_view(view);
		MV1(view, "setDrawsChrome:", BOOL, draws_chrome);
		MV1(view, "setDrawsBackground:", BOOL, NO);
		mak4_setframe(view, mak4_bounds(composition));
		MV1(view, "setAccessibilityLabel:", id, STR("Panel"));
		body_config = MID(s->configuration, "mutableCopy");
		mak4_put(body_config, "floating", mak4_boolean(0));
		MV1(view, "setSurfaceConfiguration:", id, body_config);
		CFRelease(body_config);
		MV1(view, "setTrayChanged:", void (^)(void), ^{
		  id owner = mak4_weak_load(weak_host);

		  if (!owner)
			  return;
		  if (!mak4_panel_motion_active(
			      host_state(owner)->floating_animation,
			      CACurrentMediaTime()))
			  host_schedule_reveal_measure(owner);
		  CFRelease(owner);
		});
		MV1(view, "setAutoresizingMask:", unsigned long,
		    AUTORESIZE_NONE);
		objc_setAssociatedObject(
			window, &fallback_left_key,
			mak4_number(surface.geometry.content.left -
			            surface.geometry.frame.x),
			OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		if (s->fallback_pid > 0) {
			char tkey[48];
			pid_t owner;

			mak4_space_key(&target, tkey);
			owner = mak4_space_owner(&s->space_state, tkey);
			if (owner <= 0)
				owner = mak4_space_front(&s->space_state,
				                         tkey);
			if (owner == s->fallback_pid) {
				id fb = host_ensure_fallback_in(self, window);

				if (fb)
					MV1(fb, "showItems:", id,
					    s->fallback_items ?
					            s->fallback_items :
					            MID(CLS("NSArray"),
					                "array"));
			}
		}
		MV1(composition, "addSubview:", id, view);
		MV1(window, "setContentView:", id, clip);
		MV(view, "start");
		milestone("panel preview started");
		mak4_add(s->windows, window);
		CFRelease(view);
		CFRelease(composition);
		CFRelease(clip);
		CFRelease(window);
	}

	to_close = mak4_arr();
	nleft = mak4_count(previous);
	for (p = 0; p < nleft; p++) {
		id w = mak4_at(previous, p);
		struct mak4_space_target bound = space_target(w);
		id dkey = mak4_integer(bound.display);

		if (bound.fullscreen && s->fs_pool &&
		    !DGET(s->fs_pool, dkey)) {
			id fb = host_fallback_in(w);

			if (s->unoccluded_windows)
				MV1(s->unoccluded_windows, "removeObject:", id,
				    w);
			if (fb)
				MV(fb, "clear");
			S1(w, "orderOut:", nil);
			mak4_panel_bg_set_visible(w, NO);
			DSET(s->fs_pool, dkey, w);
		} else {
			MV1(to_close, "addObject:", id, w);
		}
	}
	host_close_windows(self, to_close, NO);
	CFRelease(previous);

	poses = host_copy_poses_at(self, CACurrentMediaTime());
	if (poses) {
		MV2(s->background, "setPoses:count:", const double *, poses,
		    size_t, ntargets);
		free(poses);
	}
	if (!host_bg_update(s, "background update"))
		return;
	milestone("panel backgrounds updated");
	ensure_panel_reveals(s, ntargets);
	cur_panels = MC("NSMutableIndexSet", "new");
	for (i = 0; i < mak4_count(s->windows) && i < s->space_target_count;
	     i++) {
		BOOL active = mak4_space_current(&s->space_targets[i],
		                                 s->space_topology) != 0;
		double rv;

		if (active)
			MV1(cur_panels, "addIndex:", unsigned long, i);
		rv = host_effective_reveal(s, i, active, 1);
		if (s->panel_reveals)
			s->panel_reveals[i] = rv;
		host_apply_panel_visibility(s, mak4_at(s->windows, i),
		                            &s->space_targets[i], active, rv,
		                            NO, nil, nil);
	}
	assign_owned(&s->current_panels, cur_panels);
	host_publish_fade_windows(self, NULL);
	s->appearance_switch = YES;
	host_schedule_measure(self);
}

FN(static void, host_build_windows, (id self, SEL cmd), (void)cmd;
   host_build_windows_impl(self, NO, YES))
FN(static id, host_current_desktop, (id self),
   struct host_state *s = host_state(self);
   return desktop_key_in(s->space_targets, s->space_target_count,
                         s->space_topology))

static BOOL
host_prefers_floating_applets(id self, id window)
{
	struct host_state *s = host_state(self);
	struct mak4_space_target target = space_target(window);
	char key[48];
	BOOL docked;
	id pcfg;

	mak4_space_key(&target, key);
	docked = target.fullscreen || mak4_docking_saved(&s->docking, key);
	pcfg = mak4_panel_bg_presentation_config(s->configuration,
	                                         target.fullscreen != 0);
	return mak4_surface_config(pcfg).floating && !docked;
}

static void
host_adopt_desktop(id self, SEL cmd, id key)
{
	struct host_state *s = host_state(self);
	const char *ks = mak4_cstr(key);

	(void)cmd;
	if (!ks || !*ks) {
		mak4_docking_adopt(&s->docking, "");
		s->docked = YES;
		mak4_panel_bg_set_docked(YES);
		s->floating_animation =
			(struct mak4_panel_motion){ 0.0, 0.0, 0 };
		mak4_panel_bg_set_floatingness(0.0);
		if (s->floating_display_link)
			SB(s->floating_display_link, "setPaused:", YES);
		return;
	}
	if (!mak4_docking_adopt(&s->docking, ks))
		return;
	s->docked = s->docking.docked != 0;
	mak4_panel_bg_set_docked(s->docked);
	{
		double tgt = (!host_cfg_floating(s) || s->docked) ? 0.0 : 1.0;
		s->floating_animation =
			(struct mak4_panel_motion){ tgt, tgt, 0 };
		mak4_panel_bg_set_floatingness(tgt);
		if (s->floating_display_link)
			SB(s->floating_display_link, "setPaused:", YES);
	}
}

static void
host_apply_docking(id self, BOOL touching)
{
	struct host_state *s = host_state(self);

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
	double travel;

	if (!isfinite(reveal) || reveal < 0.0)
		reveal = 0.0;
	travel = mak4_reveal_travel(reveal, thickness, 0, 0, 0);
	return config.location == MAK4_PANEL_LOCATION_BOTTOM ? -travel :
	                                                       travel;
}

static void
host_update_popup_edge(id self, id window, struct mak4_space_target target,
                       struct mak4_surface surface, double reveal)
{
	struct host_state *s = host_state(self);
	struct mak4_panel_config popup_cfg;
	BOOL floating_applets;
	double shift;
	CGFloat edge;
	id view, ta;

	if (!window || !target.screen)
		return;
	popup_cfg = mak4_surface_config(mak4_panel_bg_presentation_config(
		s->configuration, target.fullscreen != 0));
	floating_applets = host_prefers_floating_applets(self, window);
	shift = (target.fullscreen || reveal < 1.0) ?
	                host_reveal_shift(popup_cfg, surface.thickness,
	                                  reveal) :
	                0.0;
	edge = CGRectGetMaxY(MSG(CGRect, target.screen, "frame")) -
	       mak4_panel_geometry_popup_edge(popup_cfg.location,
	                                      surface.geometry,
	                                      floating_applets) +
	       shift;
	mak4_panel_popup_set(window, edge,
	                     floating_applets ? MAK4_PANEL_LARGE_SPACING : 0);
	view = host_view_in(self, NULL, window);
	ta = view ? MID(view, "taskApplet") : nil;
	if (ta)
		MV1(ta, "setPopupEdge:", CGFloat, edge);
}

static void
host_reposition_remote_tray(id self, id window)
{
	struct host_state *s = host_state(self);
	id view = host_view_in(self, NULL, window);
	id comp = host_composition_in(window);
	Class rv_cls = mak4_remote_surface_view_class();
	double right;
	struct mak4_space_target target;
	id items;
	unsigned long i, n;

	if (!view || !comp || !s->space_target_count)
		return;
	right = MD(view, "trayRight");
	target = space_target(window);
	if (target.display != s->space_targets[0].display)
		return;
	items = host_tray_layout(self);
	n = mak4_count(items);
	for (i = 0; i < n; i++) {
		id item = mak4_at(items, i);
		id key = mak4_get(item, "key");
		id child = key ? child_with_id(comp, key) : nil;
		CGRect f;

		if (!child ||
		    !MSG1(BOOL, child, "isKindOfClass:", id, (id)rv_cls))
			continue;
		f = CGRectMake(right + mak4_double(mak4_get(item, "x")),
		               mak4_double(mak4_get(item, "y")),
		               mak4_double(mak4_get(item, "width")),
		               mak4_double(mak4_get(item, "height")));
		if (!CGRectEqualToRect(MSG(CGRect, child, "frame"), f))
			mak4_setframe(child, f);
	}
}

static void
host_flush_deferred_input_regions(id self)
{
	struct host_state *s = host_state(self);
	unsigned long i, n = mak4_count(s->windows);

	if (!s->input_regions_deferred)
		return;
	s->input_regions_deferred = NO;
	for (i = 0; i < n && i < s->space_target_count; i++) {
		id window = mak4_at(s->windows, i);
		id comp = host_composition_in(window);

		if (comp)
			set_window_input_region(window, mak4_frame(comp));
	}
}

static BOOL
host_layouts_changed(struct host_state *s, unsigned long nwin)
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
		struct panel_layout_snap *sl = &s->last_layouts[i];

		if (!changed && (sl->visible != vis ||
		                 (vis && (!CGRectEqualToRect(sl->frame, f) ||
		                          fabs(sl->popup_edge - pe) > 1e-6))))
			changed = YES;
		*sl = (struct panel_layout_snap){ f, pe, vis };
	}
	s->last_layout_count = nwin;
	s->last_layouts_valid = YES;
	return changed;
}

static void
host_layout_panels_impl(id self, double now, BOOL anim_only)
{
	struct host_state *s = host_state(self);
	double started = now;
	double display_time = 0, content_time = 0, remote_time = 0;
	double *poses = host_copy_poses_at(self, started);
	double current = mak4_panel_bg_floatingness();
	BOOL animating =
		anim_only ||
		mak4_panel_motion_active(s->floating_animation, started) != 0;
	BOOL active_only = !anim_only && s->move_measure;
	id key;
	id order_in = anim_only ? nil : mak4_arr();
	id order_out = anim_only ? nil : mak4_arr();
	id ca = CLS("CATransaction");
	double bg_end, commit_start;
	unsigned long i, nwin = mak4_count(s->windows);
	unsigned long nscr = mak4_count(s->screens);

	if (anim_only && (!poses || !nwin)) {
		free(poses);
		s->source_layouts_deferred = YES;
		return;
	}
	MV(ca, "begin");
	MV1(ca, "setDisableActions:", BOOL, YES);
	key = format_presentation_key(poses, s->space_target_count);
	if (anim_only) {
		if (!MSG2(BOOL, s->background,
		          "updatePoses:count:", const double *, poses, size_t,
		          s->space_target_count)) {
			free(poses);
			MV(ca, "commit");
			host_layout_panels(self, NULL);
			return;
		}
		mak4_assign(&s->presentation_key, key);
	} else if (!s->presentation_key ||
	           !mak4_eq(s->presentation_key, key)) {
		if (!MSG2(BOOL, s->background,
		          "updatePoses:count:", const double *, poses, size_t,
		          s->space_target_count)) {
			MV2(s->background, "setPoses:count:", const double *,
			    poses, size_t, s->space_target_count);
			if (!host_bg_update(s, "layout background update")) {
				free(poses);
				mak4_panel_bg_set_floatingness(current);
				MV(ca, "commit");
				return;
			}
		}
		mak4_assign(&s->presentation_key, key);
	}
	bg_end = CACurrentMediaTime();

	for (i = 0; i < nwin && i < nscr && i < s->space_target_count; i++) {
		id window = mak4_at(s->windows, i);
		struct mak4_space_target target = s->space_targets[i];
		struct mak4_surface surface;
		struct mak4_panel_config popup_cfg;
		double reveal, t0, menu_end = 0, shift;
		CGRect base_frame = CGRectZero, frame, body, cbounds, ff;
		BOOL input_changed = NO, visible, on_space;
		id comp, view, fb, ta;
		char target_key[48];
		pid_t owner;

		if (!target.screen)
			continue;
		if (anim_only && target.fullscreen)
			continue;
		on_space = mak4_space_current(&target, s->space_topology) != 0;
		reveal = i < s->panel_reveal_count ?
		                 s->panel_reveals[i] :
		                 host_slot_reveal_fallback(&target);
		if (target.fullscreen && !on_space) {
			reveal = 0.0;
			if (s->panel_reveals && i < s->panel_reveal_count)
				s->panel_reveals[i] = 0.0;
		}
		if (active_only && !on_space) {
			if (target.fullscreen)
				host_apply_panel_visibility(
					s, window, &target, NO, 0.0, YES,
					order_in, order_out);
			continue;
		}
		mak4_panel_bg_set_floatingness(
			target.fullscreen                    ? 0.0 :
			(poses && i < s->space_target_count) ? poses[i] :
							       current);
		surface = mak4_panel_bg_surface(s->configuration,
		                                mak4_at(s->screens, i),
		                                target.fullscreen != 0);
		if (!anim_only) {
			popup_cfg = mak4_surface_config(
				mak4_panel_bg_presentation_config(
					s->configuration,
					target.fullscreen != 0));
			shift = host_reveal_shift(popup_cfg, surface.thickness,
			                          reveal);
			host_update_popup_edge(self, window, target, surface,
			                       reveal);
			base_frame = MSG1(CGRect, s->background,
			                  "baseFrameAtIndex:", size_t, i);
			frame = base_frame;
			frame.origin.y += shift;
			input_changed =
				!CGRectEqualToRect(mak4_frame(window), frame);
			if (input_changed)
				MV2(window, "setFrame:display:", CGRect, frame,
				    BOOL, NO);
		}
		comp = host_composition_in(window);
		if (!comp) {
			if (!anim_only)
				host_apply_panel_visibility(
					s, window, &target, on_space, reveal,
					YES, order_in, order_out);
			continue;
		}
		t0 = CACurrentMediaTime();
		body = MSG1(CGRect, s->background,
		            "panelFrameAtIndex:", size_t, i);
		if (anim_only && CGRectIsEmpty(body))
			continue;
		if (CGRectIsEmpty(body))
			body = CGRectMake(CGRectGetMinX(surface.frame) -
			                          CGRectGetMinX(base_frame),
			                  CGRectGetMinY(surface.frame) -
			                          CGRectGetMinY(base_frame),
			                  CGRectGetWidth(surface.frame),
			                  surface.thickness);
		if (anim_only) {
			if (!CGRectEqualToRect(mak4_frame(comp), body)) {
				mak4_setframe(comp, body);
				s->input_regions_deferred = YES;
			}
			host_update_popup_edge(self, window, target, surface,
			                       reveal);
		} else {
			if (input_changed ||
			    !CGRectEqualToRect(mak4_frame(comp), body) ||
			    s->input_regions_deferred) {
				if (animating && !input_changed)
					s->input_regions_deferred = YES;
				else
					set_window_input_region(window, body);
			}
			if (!CGRectEqualToRect(mak4_frame(comp), body))
				mak4_setframe(comp, body);
		}

		view = host_view_in(self, NULL, window);
		if (!view) {
			if (!anim_only)
				host_apply_panel_visibility(
					s, window, &target, on_space, reveal,
					YES, order_in, order_out);
			continue;
		}
		cbounds = mak4_bounds(comp);
		if (!CGRectEqualToRect(mak4_frame(view), cbounds))
			mak4_setframe(view, cbounds);
		mak4_space_key(&target, target_key);
		owner = mak4_space_owner(&s->space_state, target_key);
		ta = MID(view, "taskApplet");
		if (ta) {
			MV1(ta, "setActivePID:", id, mak4_integer(owner));
			if (!anim_only)
				MV1(ta, "setPopupEdge:", CGFloat,
				    mak4_panel_popup_edge(window));
			MV1(ta, "setTopEdge:", BOOL,
			    mak4_surface_config(s->configuration).location ==
			            MAK4_PANEL_LOCATION_TOP);
		}
		fb = host_fallback_in(window);
		MV1(view, "setMenuEnd:", CGFloat,
		    mak4_host_menu_end_get(&s->host_state, owner, &menu_end) ?
		            menu_end :
		            (fb ? MSG(CGFloat, fb, "menuEnd") : 0.0));
		MV1(view, "setStatusWidth:", CGFloat,
		    target.display == s->space_targets[0].display ?
		            host_status_total(self) :
		            0.0);
		MV(view, "layoutSubtreeIfNeeded");
		content_time += CACurrentMediaTime() - t0;

		t0 = CACurrentMediaTime();
		if (anim_only)
			host_reposition_remote_tray(self, window);
		else
			host_layout_remote_tray(self, window);
		host_layout_remote_menu(self, window, owner);
		remote_time += CACurrentMediaTime() - t0;

		fb = host_fallback_in(window);
		if (fb) {
			ff = cbounds;
			ff.origin.x = MD(view, "menuStart") -
			              MSG(CGFloat, fb, "contentLeft");
			ff.size.width =
				fmax(0.0, (double)CGRectGetMaxX(cbounds) -
				                  ff.origin.x);
			if (!CGRectEqualToRect(mak4_frame(fb), ff))
				mak4_setframe(fb, ff);
		}
		if (anim_only)
			continue;

		t0 = CACurrentMediaTime();
		visible = mak4_visible(window);
		if ((!animating || !visible) && on_space && isfinite(reveal) &&
		    reveal > 0.0)
			MV(MID(window, "contentView"), "displayIfNeeded");
		display_time += CACurrentMediaTime() - t0;
		host_apply_panel_visibility(s, window, &target, on_space,
		                            reveal, YES, order_in, order_out);
	}
	free(poses);
	mak4_panel_bg_set_floatingness(current);
	commit_start = CACurrentMediaTime();
	MV(ca, "commit");
	if (anim_only) {
		s->source_layouts_deferred = YES;
		return;
	}
	if (mak4_count(order_in)) {
		unsigned long nin = mak4_count(order_in);

		for (i = 0; i < nin; i++)
			mak4_panel_material_refresh(
				MID(mak4_at(order_in, i), "contentView"));
		MV(ca, "flush");
		for (i = 0; i < nin; i++)
			MV(mak4_at(order_in, i), "orderFrontRegardless");
	} else if (!animating) {
		MV(ca, "flush");
	}
	for (i = 0; i < mak4_count(order_out); i++) {
		id w = mak4_at(order_out, i);

		S1(s->unoccluded_windows, "removeObject:", w);
		S1(w, "orderOut:", nil);
		mak4_panel_bg_set_visible(w, NO);
	}
	if (!animating)
		s->input_regions_deferred = NO;
	{
		BOOL changed = host_layouts_changed(s, nwin);

		if (animating && !mak4_count(order_in) &&
		    !mak4_count(order_out))
			s->source_layouts_deferred = YES;
		else if (!active_only || changed ||
		         s->source_layouts_deferred || mak4_count(order_in) ||
		         mak4_count(order_out))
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
	struct host_state *s = host_state(self);
	double started, previous, next, elapsed;
	BOOL active;

	if (!s->running || mak4_overview_active(&s->overview))
		return;
	started = CACurrentMediaTime();
	previous = mak4_panel_bg_floatingness();
	next = mak4_panel_motion_value(s->floating_animation, started);
	active = mak4_panel_motion_active(s->floating_animation, started) != 0;

	mak4_panel_bg_set_floatingness(next);
	if (fabs(next - previous) > 1e-6 ||
	    (!active && s->input_regions_deferred)) {
		if (active)
			host_layout_panels_impl(self, started, YES);
		else
			host_layout_panels(self, NULL);
		s->animation_frames++;
		elapsed = CACurrentMediaTime() - started;
		if (elapsed > s->animation_max)
			s->animation_max = elapsed;
	}
	host_schedule_floating_frame(self);
}

static id
host_windows_for_space(id self, uint64_t space)
{
	struct host_state *s = host_state(self);
	id key, list;
	CFArrayRef arr;

	if (s->coverage)
		return s->coverage;
	if (!space)
		return nil;
	if (!s->space_coverage)
		assign_owned(&s->space_coverage,
		             MC("NSMutableDictionary", "new"));
	key = mak4_u64(space);
	list = DGET(s->space_coverage, key);
	if (!list && (arr = mak4_space_coverage_windows(space))) {
		list = MID((id)arr, "autorelease");
		DSET(s->space_coverage, key, list);
	}
	return list;
}

static BOOL
host_covers_touching(id self, id list, CGRect region, uint64_t space,
                     uint32_t **touching, size_t *count, size_t *cap)
{
	struct host_state *s = host_state(self);
	struct host_state *elig_guard __attribute__((cleanup(host_elig_end))) =
		NULL;
	double reference = mak4_coverage_primary_height();
	BOOL covered = NO;
	unsigned long i, n = mak4_count(list);

	if (!s->elig_active) {
		host_elig_reset(s, YES);
		elig_guard = s;
	}
	for (i = 0; i < n; i++) {
		id info = mak4_at(list, i);
		id owner_pid = mak4_get_key(info, kCGWindowOwnerPID);
		id window;
		BOOL here;

		if (!mak4_window_covers((CFDictionaryRef)info, region,
		                        reference))
			continue;
		if (owner_pid &&
		    !host_coverage_eligible(
			    s, (pid_t)MSG(int, owner_pid, "intValue")))
			continue;
		window = mak4_get_key(info, kCGWindowNumber);
		here = !space;
		if (!here) {
			id spaces = DGET(s->coverage_spaces, window);
			unsigned long j, ns;

			if (!spaces) {
				CFArrayRef ws = mak4_window_spaces(MSG(
					uint32_t, window, "unsignedIntValue"));
				if (!ws)
					continue;
				spaces = MID((id)ws, "autorelease");
				DSET(s->coverage_spaces, window, spaces);
			}
			ns = mak4_count(spaces);
			for (j = 0; j < ns; j++) {
				if (MSG(unsigned long long, mak4_at(spaces, j),
				        "unsignedLongLongValue") == space) {
					here = YES;
					break;
				}
			}
		}
		if (!here)
			continue;
		covered = YES;
		if (!touching)
			return YES;
		if (*count >= *cap) {
			size_t next = *cap ? *cap * 2 : 16;
			uint32_t *grown =
				realloc(*touching, next * sizeof(**touching));
			if (!grown)
				continue;
			*touching = grown;
			*cap = next;
		}
		(*touching)[(*count)++] =
			MSG(uint32_t, window, "unsignedIntValue");
	}
	return covered;
}

static void
host_measure(id self, SEL cmd)
{
	struct host_state *s = host_state(self);
	struct host_state *elig_guard __attribute__((cleanup(host_elig_end))) =
		NULL;
	size_t nwanted = 0, i;
	struct mak4_space_target *wanted;
	BOOL coverage_ran, apply_appearance, animate_appearance;
	pid_t front, finder;
	id current;

	(void)cmd;
	mak4_update_begin(&s->updates, MAK4_UPDATE_MEASURE, 0);
	if (!s->running || mak4_overview_active(&s->overview))
		return;
	if (!s->elig_active) {
		host_elig_reset(s, YES);
		elig_guard = s;
	}
	host_sync_moves(self, s);
	wanted = copy_space_targets(s->space_topology, &nwanted, NO, NULL);
	if (nwanted &&
	    !space_targets_match_frames(wanted, nwanted, s->space_targets,
	                                s->space_target_count))
		host_build_windows_impl(self, NO, YES);
	free(wanted);
	host_adopt_desktop(self, NULL, host_current_desktop(self));
	coverage_ran = mak4_update_coverage(&s->updates) != 0;
	apply_appearance = coverage_ran || s->appearance_switch;
	animate_appearance = !s->appearance_switch;
	if (coverage_ran) {
		s->snapshots++;
		assign_owned(&s->coverage_spaces,
		             MC("NSMutableDictionary", "new"));
		assign_owned(&s->space_coverage,
		             MC("NSMutableDictionary", "new"));
		host_update_touching(self, NULL, s->coverage);
	}
	mak4_panel_bg_set_floatingness(mak4_panel_motion_value(
		s->floating_animation, CACurrentMediaTime()));
	host_schedule_floating_frame(self);
	front = frontmost_pid();
	if (front > 0 && mak4_host_menu_end_has(&s->host_state, front) &&
	    !DGET(s->menu_surfaces, mak4_integer(front)))
		DISTPOST(STR("org.mak4.panel.menu-request"), nil);
	host_update_fallback(self,
	                     host_has_menu_surfaces(s, front) ? 0 : front);

	if (mak4_surface_config(s->configuration).location ==
	    MAK4_PANEL_LOCATION_BOTTOM) {
		if (s->bottom_reveal_link)
			SB(s->bottom_reveal_link, "setPaused:", YES);
		s->bottom_reveal_motion =
			(struct mak4_panel_motion){ 0.0, 0.0, 0.0 };
	}
	ensure_panel_reveals(s, s->space_target_count);
	current = MC("NSMutableIndexSet", "new");
	finder = host_finder_pid(s);
	for (i = 0; i < s->space_target_count; i++) {
		BOOL active = mak4_space_current(&s->space_targets[i],
		                                 s->space_topology) != 0;
		char key[48];
		double reveal;

		if (active)
			MV1(current, "addIndex:", unsigned long, i);
		mak4_space_key(&s->space_targets[i], key);
		reveal = host_effective_reveal(s, i, active, 1);
		if (s->panel_reveals)
			s->panel_reveals[i] = reveal;
		mak4_space_select_owner(&s->space_state, key,
		                        active ? front : finder);
	}
	assign_owned(&s->current_panels, current);
	sync_bottom_reveal_timer(self);
	if (apply_appearance) {
		struct ns_range range = { 0, mak4_count(s->windows) };
		id inactive = MSG1(
			id, CLS("NSMutableIndexSet"),
			"indexSetWithIndexesInRange:", struct ns_range, range);
		id owner_ref = self;
		BOOL (^covered_block)(CGRect, uint64_t) = ^BOOL(
			CGRect region, uint64_t space) {
		  struct host_state *os = host_state(owner_ref);

		  if (!mak4_coverage_needed(
			      (CFDictionaryRef)os->configuration))
			  return NO;
		  return os->coverage ?
			         host_covers_touching(owner_ref, os->coverage,
			                              region, space, NULL,
			                              NULL, NULL) :
			         host_covers_touching(
					 owner_ref,
					 host_windows_for_space(owner_ref,
					                        space),
					 region, 0, NULL, NULL, NULL);
		};

		MV1(inactive, "removeIndexes:", id, current);
		MSG5(void, s->background,
		     "applyAppearance:coverage:indices:covered:animate:", id,
		     s->configuration, id, nil, id, current,
		     BOOL (^)(CGRect, uint64_t), covered_block, BOOL,
		     animate_appearance);
		if (!s->move_measure && mak4_count(inactive))
			MSG5(void, s->background,
			     "applyAppearance:coverage:indices:covered:"
			     "animate:",
			     id, s->configuration, id, nil, id, inactive,
			     BOOL (^)(CGRect, uint64_t), covered_block, BOOL,
			     NO);
	}
	s->appearance_switch = NO;
	if (elig_guard) {
		elig_guard = NULL;
		host_elig_reset(s, NO);
	}
	host_layout_panels(self, NULL);
	s->move_measure = NO;
	host_post_status_layout(self);
	host_schedule_floating_frame(self);
}

static void
host_update_touching(id self, SEL cmd, id coverage)
{
	struct host_state *s = host_state(self);
	struct host_state *elig_guard __attribute__((cleanup(host_elig_end))) =
		NULL;
	BOOL need_docking =
		mak4_flag(mak4_get(s->configuration, "integrated")) &&
		host_cfg_floating(s);
	BOOL need_opacity =
		mak4_coverage_needed((CFDictionaryRef)s->configuration) != 0;
	uint32_t *windows = NULL;
	size_t count = 0, cap = 0, i;

	(void)cmd;
	host_sync_moves(self, s);
	if (!need_docking && !need_opacity) {
		mak4_window_events_watch(s->window_events, NULL, 0);
		return;
	}
	if (!s->elig_active) {
		host_elig_reset(s, YES);
		elig_guard = s;
	}
	for (i = 0; i < s->space_target_count; i++) {
		struct mak4_space_target target = s->space_targets[i];
		id list;
		unsigned long j, nl;
		CGRect region;
		BOOL space_touching;
		char key[48];

		if (target.fullscreen || !target.screen)
			continue;
		if (s->move_measure && !coverage &&
		    !mak4_space_current(&target, s->space_topology))
			continue;
		list = coverage ? coverage :
		                  host_windows_for_space(self, target.space);
		nl = mak4_count(list);
		for (j = 0; j < nl && s->moves; j++) {
			id win = mak4_at(list, j);
			id layer = mak4_get_key(win, kCGWindowLayer);

			if (layer && MSG(int, layer, "intValue") == 0) {
				id opid = mak4_get_key(win, kCGWindowOwnerPID);
				pid_t pid =
					opid ? MSG(int, opid, "intValue") : 0;

				if (host_coverage_eligible(s, pid))
					mak4_window_moves_watch(s->moves, pid);
			}
		}
		region = mak4_panel_bg_coverage_region(s->configuration,
		                                       target.screen, NO);
		space_touching = host_covers_touching(
			self, list, region, coverage ? target.space : 0,
			&windows, &count, &cap);
		if (!need_docking)
			continue;
		mak4_space_key(&target, key);
		if (mak4_docking_set(&s->docking, key, space_touching) &&
		    mak4_docking_current(&s->docking, key))
			host_apply_docking(self, space_touching);
	}
	if (elig_guard) {
		elig_guard = NULL;
		host_elig_reset(s, NO);
	}
	mak4_window_events_watch(s->window_events, windows, count);
	free(windows);
}

static void
host_set_touching(id self, SEL cmd, BOOL touching)
{
	struct host_state *s = host_state(self);

	(void)cmd;
	if (!host_cfg_floating(s))
		return;
	if (mak4_docking_touch(&s->docking, touching))
		host_apply_docking(self, touching);
}

static void
host_schedule_floating_frame(id self)
{
	struct host_state *s = host_state(self);

	if (!mak4_panel_motion_active(s->floating_animation,
	                              CACurrentMediaTime())) {
		if (s->floating_display_link)
			SB(s->floating_display_link, "setPaused:", YES);
		if (s->running && !mak4_overview_active(&s->overview)) {
			if (s->input_regions_deferred)
				host_flush_deferred_input_regions(self);
			if (s->source_layouts_deferred)
				host_post_source_layouts(self);
		}
		return;
	}
	ensure_display_link(self, &s->floating_display_link, "floatingFrame:");
}

static void
host_floating_frame(id self, SEL cmd, id link)
{
	struct host_state *s = host_state(self);

	(void)cmd;
	if (!s->running || mak4_overview_active(&s->overview)) {
		SB(link, "setPaused:", YES);
		return;
	}
	if (mak4_try_log("floatingFrame", ^{
	      host_animate_panel(self);
	    }))
		SB(link, "setPaused:", YES);
}

static void
host_record_front(id self)
{
	struct host_state *s = host_state(self);
	pid_t pid = frontmost_pid(), finder;
	size_t ntargets = 0, i;
	struct mak4_space_target *targets;

	if (pid <= 0)
		return;
	finder = host_finder_pid(s);
	if (s->moves && host_coverage_eligible(s, pid))
		mak4_window_moves_watch(s->moves, pid);
	targets = copy_space_targets(s->space_topology, &ntargets, NO, NULL);
	for (i = 0; i < ntargets; i++) {
		if (mak4_space_current(&targets[i], s->space_topology)) {
			char key[48];
			int on_space = 0;
			pid_t owner, prev;

			mak4_space_key(&targets[i], key);
			owner = mak4_space_window_owner(s->space_topology,
			                                &targets[i], pid,
			                                &on_space);
			prev = mak4_space_front(&s->space_state, key);
			if (on_space)
				mak4_space_set_front(&s->space_state, key,
				                     pid);
			else if (owner > 0)
				mak4_space_set_front(&s->space_state, key,
				                     owner);
			else if (prev <= 0 || pid == finder)
				mak4_space_set_front(&s->space_state, key,
				                     pid);
		}
	}
	free(targets);
}

static void
host_seed_fronts(id self)
{
	struct host_state *s = host_state(self);
	id topo = s->space_topology ? (id)CFRetain(s->space_topology) : nil;
	struct mak4_weak *w = mak4_weak_retain(s->weak_self);

	host_record_front(self);
	dispatch_async(
		dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		  void *pool = objc_autoreleasePoolPush();
		  __block struct mak4_space_state seeded = { 0 };
		  struct mak4_space_entry *entries;

		  mak4_try_log("seedFronts", ^{
		    mak4_space_seed_fronts(&seeded, topo);
		  });
		  if (topo)
			  CFRelease(topo);
		  entries = seeded.entries;
		  objc_autoreleasePoolPop(pool);
		  dispatch_async(dispatch_get_main_queue(), ^{
		    __block struct mak4_space_state incoming = { entries };

		    host_weak_try_rel(w, "seedFronts main", ^(id owner) {
		      struct host_state *os = host_state(owner);

		      if (os->running &&
			  mak4_space_merge_fronts(&os->space_state, &incoming))
			      host_schedule_measure(owner);
		    });
		    mak4_space_clear(&incoming);
		  });
		});
}

static int
host_tray_thickness(id self)
{
	struct host_state *s = host_state(self);
	struct mak4_space_target target = { 0 };

	if (host_current_window(self, &target))
		return (int)lround(
			mak4_panel_bg_surface(s->configuration, target.screen,
			                      target.fullscreen != 0)
				.thickness);
	return mak4_surface_config(s->configuration).thickness;
}

static id
host_tray_layout(id self)
{
	struct host_state *s = host_state(self);
	int thickness = host_tray_thickness(self);
	id groups, empty, g, surf;
	size_t i;

	if (thickness != s->tray_thickness) {
		s->tray_thickness = thickness;
		mak4_assign(&s->tray_layout, nil);
	}
	if (!s->tray_layout) {
		groups = mak4_arr();
		empty = MC("NSArray", "array");
		for (i = 0; i < s->host_state.status_count; i++) {
			pid_t pid = s->host_state.statuses[i].pid;
			id key = mak4_integer(pid);

			g = mak4_dict();
			mak4_put(g, "pid", key);
			surf = DGET(s->tray_surfaces, key);
			mak4_put(g, "surfaces", surf ? surf : empty);
			MV1(groups, "addObject:", id, g);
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
	struct host_state *s = host_state(self);
	int direct = mak4_length(port) ?
	                     mak4_status_host_command(s->tray_transport,
	                                              mak4_cstr(port), verb,
	                                              mak4_cstr(argument)) :
	                     -1;

	return direct >= 0 ? direct != 0 :
	                     mak4_remote_command(port, verb, argument) != 0;
}

static BOOL
host_apply_menu_end(id self, double end, pid_t pid, id surfaces,
                    BOOL update_menus)
{
	struct host_state *s = host_state(self);
	id key = mak4_integer(pid);

	if (end < 0) {
		BOOL changed =
			mak4_host_menu_end_has(&s->host_state, pid) != 0;

		DDEL(s->menu_surfaces, key);
		mak4_host_menu_end_erase(&s->host_state, pid);
		host_release_idle_owner(self, pid);
		return changed;
	}
	if (update_menus)
		DSET(s->menu_surfaces, key, surfaces);
	host_watch_owner(self, pid);
	return mak4_host_menu_end_set(&s->host_state, pid, end) != 0;
}

static void
host_remote_changed(id self, SEL cmd, id message, id kind)
{
	struct host_state *s = host_state(self);
	id data = mak4_remote_decode(message);
	id pid_obj, surfaces, end_obj;
	pid_t pid;

	(void)cmd;
	if (!mak4_kind(data, "NSDictionary"))
		return;
	pid_obj = mak4_get(data, "pid");
	surfaces = mak4_get(data, "surfaces");
	if (!mak4_kind(pid_obj, "NSNumber") || !mak4_kind(surfaces, "NSArray"))
		return;
	pid = MSG(int, pid_obj, "intValue");
	if (pid <= 0)
		return;
	if (mak4_eqs(kind, "tray")) {
		if (!s->receiving_status_capability &&
		    mak4_status_host_has_pid(s->tray_transport, pid))
			return;
		if (s->coordinates_status) {
			id wanted = MC("NSMutableSet", "set");
			id pkey = mak4_integer(pid);
			id pixels;
			CFArrayRef retired;
			unsigned long i, n = mak4_count(surfaces);
			BOOL hosted_tray =
				DGET(s->tray_surfaces, pkey) != nil ||
				mak4_status_host_has_pid(s->tray_transport,
				                         pid);

			DSET(s->tray_surfaces, pkey, surfaces);
			host_watch_owner(self, pid);
			if (mak4_fade_sources_update(s->fade_sources,
			                             s->tray_surfaces))
				host_publish_fade_windows(self, NULL);
			mak4_assign(&s->tray_layout, nil);
			for (i = 0; i < n; i++) {
				id item = mak4_at(surfaces, i);
				id port, win;

				if (!mak4_kind(item, "NSDictionary"))
					continue;
				port = mak4_get(item, "port");
				if (mak4_kind(port, "NSString"))
					MV1(s->source_layouts,
					    "forgetPort:", id, port);
				win = mak4_get(item, "window");
				if (mak4_flag(mak4_get(item, "raster")) && win)
					MV1(wanted, "addObject:", id, win);
			}
			pixels = DGET(s->tray_pixels, pkey);
			retired = mak4_retired_set_keys(
				(CFDictionaryRef)pixels, (CFSetRef)wanted);
			if (retired) {
				if (CFArrayGetCount(retired) && pixels)
					MV1(pixels,
					    "removeObjectsForKeys:", id,
					    (id)retired);
				CFRelease(retired);
			}
			if (!hosted_tray && s->owns_session_endpoint) {
				id owners = MSG1(id, CLS("NSSet"),
				                 "setWithObject:", id, pkey);
				host_attach_status_owners(self, owners);
			}
		}
	} else if (mak4_eqs(kind, "menu") &&
	           mak4_kind((end_obj = mak4_get(data, "end")), "NSNumber")) {
		host_apply_menu_end(self, mak4_double(end_obj), pid, surfaces,
		                    YES);
	} else {
		return;
	}
	s->last_layouts_valid = NO;
	host_schedule_reveal_measure(self);
}

static void
host_layout_remote_menu(id self, id window, pid_t pid)
{
	struct host_state *s = host_state(self);
	struct mak4_space_target target = space_target(window);
	char target_key[48];
	id list = DGET(s->menu_surfaces, mak4_integer(pid));
	id selected = nil, comp, remote, titles, view, port, titles_arr;
	Class rv_cls = mak4_remote_surface_view_class();
	unsigned long i, n = mak4_count(list);

	mak4_space_key(&target, target_key);
	for (i = 0; i < n; i++) {
		id item = mak4_at(list, i);

		if (mak4_eqs(mak4_get(item, "target"), target_key)) {
			selected = item;
			break;
		}
	}
	if (!selected)
		selected = FIRST(list);

	comp = host_composition_in(window);
	remote = child_with_id(comp, STR("remote-menu"));
	titles = host_fallback_in(window);
	view = host_view_in(self, NULL, window);
	if (!view || !MSG(BOOL, view, "contentFits")) {
		if (remote)
			MV(remote, "removeFromSuperview");
		if (titles)
			MV(titles, "removeFromSuperview");
		return;
	}
	if (titles && !MID(titles, "superview"))
		MV1(comp, "addSubview:", id, titles);
	if (!selected) {
		if (remote)
			MV(remote, "removeFromSuperview");
		if (titles && MSG(BOOL, titles, "showsOwner"))
			MV(titles, "clear");
		return;
	}
	if (!titles)
		titles = host_ensure_fallback_in(self, window);
	else if (!MID(titles, "superview"))
		MV1(comp, "addSubview:", id, titles);
	if (!remote) {
		remote = MID(MID((id)rv_cls, "alloc"), "init");
		MV1(remote, "setIdentifier:", id, STR("remote-menu"));
		MV1(comp, "addSubview:", id, remote);
		CFRelease(remote);
	}
	MV1(remote, "setOwner:", pid_t, pid);
	port = mak4_get(selected, "port");
	MV1(remote, "setPort:", id, mak4_kind(port, "NSString") ? port : nil);
	MV1(remote, "setSourceWindow:", long,
	    MSG(long, mak4_get(selected, "window"), "integerValue"));
	MV1(remote, "setFrame:", CGRect,
	    CGRectMake(MD(view, "menuStart") -
	                       mak4_double(mak4_get(selected, "inset")),
	               0, mak4_double(mak4_get(selected, "width")),
	               mak4_double(mak4_get(selected, "height"))));
	titles_arr = mak4_get(selected, "titles");
	if (titles)
		MSG5(void, titles,
		     "showOwnerTitles:port:window:open:offset:", id,
		     mak4_kind(titles_arr, "NSArray") ? titles_arr :
		                                        MC("NSArray", "array"),
		     id, MID(remote, "port"), long,
		     MSG(long, remote, "sourceWindow"), long,
		     MSG(long, mak4_get(selected, "open"), "integerValue"),
		     CGFloat,
		     MSG(CGFloat, titles, "contentLeft") -
		             mak4_double(mak4_get(selected, "inset")));
}

static void
host_layout_remote_tray(id self, id window)
{
	struct host_state *s = host_state(self);
	id view = host_view_in(self, NULL, window);
	id comp = host_composition_in(window);
	double right = view ? MD(view, "trayRight") : 0.0;
	struct mak4_space_target target = space_target(window);
	id items = (s->space_target_count &&
	            target.display == s->space_targets[0].display) ?
	                   host_tray_layout(self) :
	                   MC("NSArray", "array");
	id color = mak4_surface_color(mak4_get(s->configuration, "text"),
	                              MC("NSColor", "whiteColor"));
	CGRect vbounds = view ? MSG(CGRect, view, "bounds") : CGRectZero;
	id wanted;
	struct mak4_weak *w;
	Class rv_cls = mak4_remote_surface_view_class();
	unsigned long i, n;

	if (!view || !comp)
		return;
	if (!mak4_panel_tray_changed(comp, items,
	                             CGRectMake(right, 0,
	                                        CGRectGetWidth(vbounds),
	                                        CGRectGetHeight(vbounds)),
	                             color))
		return;
	wanted = MC("NSMutableSet", "set");
	w = s->weak_self;
	n = mak4_count(items);
	for (i = 0; i < n; i++) {
		id item = mak4_at(items, i);
		pid_t pid = MSG(int, mak4_get(item, "pid"), "intValue");
		id key = mak4_get(item, "key");
		id win_key = mak4_get(item, "window");
		id pdict = DGET(s->tray_pixels, mak4_integer(pid));
		id pix = DGET(pdict, win_key);
		id remote = mak4_panel_child(comp, key, ^id {
		  return MID(MID(MID((id)rv_cls, "alloc"), "init"),
			     "autorelease");
		});
		id ap;

		MV1(wanted, "addObject:", id, key);
		MV2(remote, "configureTrayItem:pixels:", id, item, id, pix);
		if (!MID(remote, "statusCommand")) {
			id raw_remote = remote;

			MV1(remote,
			    "setStatusCommand:", BOOL(^)(const char *, id),
			    ^BOOL(const char *verb, id argument) {
			      id owner = mak4_weak_load(w);
			      BOOL ok;

			      if (!owner)
				      return NO;
			      ok = host_send_status_command(
				      owner, MID(raw_remote, "port"), verb,
				      argument);
			      CFRelease(owner);
			      return ok;
			    });
		}
		ap = MID(remote, "applet");
		if (ap && !mak4_length(MID(remote, "port")) &&
		    !MID(remote, "popupEdge")) {
			id raw_remote = remote;

			MV1(remote, "setPopupEdge:", CGFloat(^)(void),
			    ^CGFloat {
			      return mak4_panel_popup_edge(
				      MID(raw_remote, "window"));
			    });
		}
		if (ap && pix)
			DDEL(pdict, win_key);
		MV1(remote, "setFrame:", CGRect,
		    CGRectMake(right + mak4_double(mak4_get(item, "x")),
		               mak4_double(mak4_get(item, "y")),
		               mak4_double(mak4_get(item, "width")),
		               mak4_double(mak4_get(item, "height"))));
		if (ap) {
			MV1(remote, "setTopEdge:", BOOL,
			    mak4_surface_config(s->configuration).location ==
			            MAK4_PANEL_LOCATION_TOP);
			MV1(remote, "setAppletColor:", id, color);
			MV(remote, "drawApplet");
		}
	}
	mak4_panel_remove_children(comp, wanted);
}

static void
host_post_source_layouts(id self)
{
	struct host_state *s = host_state(self);
	id layouts = mak4_dict();
	id tray_ports = MC("NSMutableSet", "set");
	id hidden_scale = nil;
	id groups[2] = { s->tray_surfaces, s->menu_surfaces };
	Class rv_cls = mak4_remote_surface_view_class();
	size_t gi;
	unsigned long wi, nwin;

	s->source_layouts_deferred = NO;
	for (gi = 0; gi < 2; gi++) {
		id surfaces = groups[gi];
		id keys = surfaces ? MID(surfaces, "allKeys") : nil;
		unsigned long ki, nk = mak4_count(keys);

		for (ki = 0; ki < nk; ki++) {
			id list = DGET(surfaces, mak4_at(keys, ki));
			unsigned long ii, ni = mak4_count(list);

			for (ii = 0; ii < ni; ii++) {
				id port = mak4_get(mak4_at(list, ii), "port");

				if (mak4_kind(port, "NSString") &&
				    mak4_length(port)) {
					if (!DGET(layouts, port))
						DSET(layouts, port,
						     MID(CLS("NSMutableArray"),
						         "array"));
					if (gi == 0)
						MV1(tray_ports,
						    "addObject:", id, port);
				}
			}
		}
	}
	if (s->running && !mak4_overview_active(&s->overview)) {
		nwin = mak4_count(s->windows);
		for (wi = 0; wi < nwin; wi++) {
			id window = mak4_at(s->windows, wi);
			struct mak4_space_target target;
			BOOL current;
			id scale = nil, spacing = nil, popup = nil;
			id comp, subs;
			unsigned long ci, nc;

			if (!mak4_visible(window))
				continue;
			target = space_target(window);
			current =
				!target.space ||
				(s->current_panels ?
				         MSG1(BOOL, s->current_panels,
				              "containsIndex:", unsigned long,
				              wi) :
				         mak4_space_current(
						 &target, s->space_topology) !=
				                 0);
			if (!current)
				continue;
			comp = host_composition_in(window);
			subs = comp ? MID(comp, "subviews") : nil;
			nc = mak4_count(subs);
			for (ci = 0; ci < nc; ci++) {
				id child = mak4_at(subs, ci);
				id cid, rport, plist, cell;
				BOOL is_tray;
				CGRect frame;

				if (!ISCLS(child, rv_cls))
					continue;
				cid = MID(child, "identifier");
				is_tray = PREFIX(cid, "tray/");
				rport = MID(child, "port");
				plist = DGET(layouts, rport);
				if (!(is_tray ||
				      mak4_eqs(cid, "remote-menu")) ||
				    !mak4_length(rport) || !plist ||
				    MB(child, "isHidden"))
					continue;
				if (!scale) {
					CGFloat edge =
						mak4_panel_popup_edge(window);

					scale = mak4_number(MD(
						window, "backingScaleFactor"));
					spacing = mak4_number(
						mak4_panel_popup_spacing(
							window));
					popup = isfinite(edge) ?
					                mak4_number(edge) :
					                nil;
				}
				frame = view_screen_rect(window, child);
				cell = (MB(child, "raster") ||
				        MB(child, "interactive")) &&
				                       is_tray ?
				               MSG1(id, CLS("NSValue"),
				                    "valueWithSize:", CGSize,
				                    mak4_bounds(child).size) :
				               nil;
				if (!append_placement(
					    plist,
					    mak4_integer(MSG(long, child,
					                     "sourceWindow")),
					    frame, scale, spacing, popup, cell,
					    1, MID(child, "applet") != nil))
					return;
			}
		}
	}
	if (s->running) {
		id tlayout = s->tray_layout ? s->tray_layout :
		                              host_tray_layout(self);
		unsigned long ti, nt = mak4_count(tlayout);

		for (ti = 0; ti < nt; ti++) {
			id item = mak4_at(tlayout, ti);
			id port = mak4_get(item, "port");
			id plist = DGET(layouts, port);
			id win = mak4_get(item, "window");
			id cell;

			if (!mak4_flag(mak4_get(item, "raster")) ||
			    !mak4_kind(port, "NSString") || !plist ||
			    mak4_layout_has_window((CFArrayRef)plist,
			                           (CFTypeRef)win))
				continue;
			if (!hidden_scale) {
				id src_obj = mak4_count(s->windows) ?
				                     FIRST(s->windows) :
				                     MID(CLS("NSScreen"),
				                         "mainScreen");
				hidden_scale = mak4_number(
					src_obj ? MSG(CGFloat, src_obj,
					              "backingScaleFactor") :
						  1.0);
			}
			cell = MSG1(
				id, CLS("NSValue"), "valueWithSize:", CGSize,
				CGSizeMake(
					mak4_double(mak4_get(item, "width")),
					mak4_double(
						mak4_get(item, "height"))));
			if (!append_placement(plist, win, CGRectZero,
			                      hidden_scale, nil, nil, cell, 0,
			                      mak4_panel_tray_applet(item) !=
			                              nil))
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
		  !MSG1(BOOL, tray_ports, "containsObject:", id, port))
		      return NO;
	      payload = mak4_dict();
	      mak4_put(payload, "port", port);
	      mak4_put(payload, "frames", frames);
	      DISTPOST(mak4_remote_channel("org.mak4.panel.source-layout"),
		       mak4_remote_encode(payload));
	      return YES;
	    });
}

static void
host_post_status_layout(id self)
{
	struct host_state *s = host_state(self);
	struct mak4_space_target target = { 0 };
	id window;
	int thickness;
	BOOL visible;
	size_t i;

	if (!s->coordinates_status ||
	    !(window = host_current_window(self, &target)))
		return;
	thickness = host_tray_thickness(self);
	visible = mak4_visible(window);
	for (i = 0; i < s->host_state.status_count; i++) {
		pid_t pid = s->host_state.statuses[i].pid;
		char message[160];
		int direct;

		snprintf(message, sizeof(message),
		         "%d %.2f %.2f %.2f %d %llu %d", pid, 0.0, 0.0,
		         (double)thickness, visible ? 1 : 0,
		         (unsigned long long)target.parent,
		         mak4_overview_active(&s->overview) ? 1 : 0);
		if (!strcmp(mak4_host_status_sent(&s->host_state, pid),
		            message))
			continue;
		direct = mak4_status_host_command_pid(s->tray_transport, pid,
		                                      "remote-status-layout",
		                                      message);
		if (direct == 1 ||
		    (direct < 0 &&
		     host_send_status_command(
			     self, host_tray_port_for_pid(self, pid),
			     "remote-status-layout", STR(message)))) {
			mak4_host_status_mark_sent(&s->host_state, pid,
			                           message);
		} else if (direct < 0) {
			DISTPOST(STR("org.mak4.panel.status-layout"),
			         STR(message));
			mak4_host_status_mark_sent(&s->host_state, pid,
			                           message);
		}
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
host_status_owner_exited(id self, pid_t pid)
{
	struct host_state *s = host_state(self);
	char path[PATH_MAX], msg[32];

	DDEL(s->status_rebinds, mak4_integer(pid));
	mak4_status_host_forget(s->tray_transport, pid);
	snprintf(path, sizeof(path), "%s/status.pids",
	         FSREP(host_status_state(self)));
	mak4_status_record_forget(path, pid);
	snprintf(msg, sizeof(msg), "%d -1", pid);
	host_status_changed(self, STR(msg));
}

static void
host_owner_exited(id self, pid_t pid)
{
	struct host_state *s = host_state(self);
	id key = mak4_integer(pid);
	id watch_val = DGET(s->owner_exits, key);
	char msg[32];

	if (pid == s->finder_pid)
		s->finder_pid_valid = NO;
	if (watch_val)
		mak4_owner_watch_stop(MSG(void *, watch_val, "pointerValue"));
	DDEL(s->owner_exits, key);
	mak4_window_moves_forget(s->moves, pid);
	mak4_space_forget_pid(&s->space_state, pid);
	snprintf(msg, sizeof(msg), "%d -1", pid);
	host_menu_changed(self, STR(msg));
	host_status_owner_exited(self, pid);
	host_schedule_frame_refresh(self);
}

static void
host_watch_owner(id self, pid_t pid)
{
	struct host_state *s = host_state(self);
	id key = mak4_integer(pid);
	id prev_val = DGET(s->owner_exits, key);
	struct mak4_owner_watch *previous =
		prev_val ? MSG(void *, prev_val, "pointerValue") : NULL;
	struct mak4_weak *w = s->weak_self;
	struct mak4_owner_watch *watch;

	watch = mak4_owner_watch_update(
		previous, pid, ^(const struct mak4_owner_watch *token) {
		  id owner = mak4_weak_load(w);
		  id cur;

		  if (!owner)
			  return;
		  cur = DGET(host_state(owner)->owner_exits,
		             mak4_integer(pid));
		  if (cur && MSG(void *, cur, "pointerValue") == token)
			  host_owner_exited(owner, pid);
		  CFRelease(owner);
		});
	if (!watch)
		DDEL(s->owner_exits, key);
	else if (watch != previous)
		DSET(s->owner_exits, key,
		     MSG1(id, CLS("NSValue"),
		          "valueWithPointer:", const void *, watch));
}

static void
host_release_idle_owner(id self, pid_t pid)
{
	struct host_state *s = host_state(self);
	id key = mak4_integer(pid);
	id watch_val;

	if (mak4_host_menu_end_has(&s->host_state, pid) ||
	    DGET(s->menu_surfaces, key) || DGET(s->tray_surfaces, key) ||
	    DGET(s->tray_pixels, key) ||
	    mak4_host_status_has(&s->host_state, pid))
		return;
	watch_val = DGET(s->owner_exits, key);
	if (watch_val)
		mak4_owner_watch_stop(MSG(void *, watch_val, "pointerValue"));
	DDEL(s->owner_exits, key);
}

static void
host_status_changed(id self, id object)
{
	struct host_state *s = host_state(self);
	id parts = object ?
	                   MSG1(id, object, "componentsSeparatedByString:", id,
	                        STR(" ")) :
	                   nil;
	pid_t pid;
	double width;

	if (mak4_count(parts) != 2)
		return;
	pid = (pid_t)MSG(int, mak4_at(parts, 0), "intValue");
	width = mak4_double(mak4_at(parts, 1));
	if (pid <= 0 || !isfinite(width) ||
	    (!s->receiving_status_capability &&
	     mak4_status_host_has_pid(s->tray_transport, pid)))
		return;
	mak4_assign(&s->tray_layout, nil);
	if (width < 0) {
		id key = mak4_integer(pid);

		DDEL(s->status_rebinds, key);
		mak4_host_status_remove(&s->host_state, pid);
		DDEL(s->tray_surfaces, key);
		DDEL(s->tray_pixels, key);
		if (mak4_fade_sources_update(s->fade_sources,
		                             s->tray_surfaces))
			host_publish_fade_windows(self, NULL);
		host_release_idle_owner(self, pid);
	} else {
		mak4_host_status_add(&s->host_state, pid);
		mak4_host_status_invalidate(&s->host_state, pid);
		host_watch_owner(self, pid);
	}
	s->last_layouts_valid = NO;
	host_schedule_reveal_measure(self);
}

static void
host_update_fallback(id self, pid_t pid)
{
	struct host_state *s = host_state(self);
	unsigned long token, i, n;
	struct mak4_weak *w;

	if (pid == s->fallback_pid)
		return;
	mak4_menu_query_stop(s->fallback_query);
	s->fallback_query = NULL;
	mak4_assign(&s->fallback_items, nil);
	s->fallback_pid = pid;
	token = ++s->fallback_token;
	n = mak4_count(s->windows);
	for (i = 0; i < n; i++) {
		id fb = host_fallback_in(mak4_at(s->windows, i));

		if (fb && !MSG(BOOL, fb, "showsOwner"))
			MV(fb, "clear");
	}
	if (!pid || pid == getpid())
		return;
	w = mak4_weak_retain(s->weak_self);
	dispatch_async(dispatch_get_main_queue(), ^{
	  host_weak_try_rel(w, "updateFallback", ^(id owner) {
	    struct host_state *os = host_state(owner);
	    struct mak4_weak *w2 = os->weak_self;

	    if (os->fallback_token != token || host_has_menu_surfaces(os, pid))
		    return;
	    os->fallback_query = mak4_menu_query_start(
		    pid, mak4_panel_host_ax_copy, ^(CFArrayRef items) {
		      host_weak_try(w2, "fallback query", ^(id host) {
			struct host_state *hs = host_state(host);
			unsigned long j, nw;

			if (hs->fallback_token != token ||
			    host_has_menu_surfaces(hs, pid))
				return;
			mak4_assign(&hs->fallback_items, (id)items);
			nw = mak4_count(hs->windows);
			for (j = 0; j < nw; j++) {
				id win = mak4_at(hs->windows, j);
				id fb = host_fallback_in(win);
				struct mak4_space_target target =
					space_target(win);
				char tkey[48];

				mak4_space_key(&target, tkey);
				if (mak4_space_owner(&hs->space_state, tkey) ==
				    pid) {
					if (!fb)
						fb = host_ensure_fallback_in(
							host, win);
					if (fb && !MSG(BOOL, fb, "showsOwner"))
						MV1(fb, "showItems:", id,
						    hs->fallback_items);
				}
			}
			host_schedule_measure(host);
		      });
		    });
	  });
	});
}

static void
host_schedule_update(id self, int kind, BOOL changed, void (^block)(id))
{
	struct host_state *s = host_state(self);
	uint64_t ticket = mak4_update_request(&s->updates, kind, changed);
	struct mak4_weak *w;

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
   host_schedule_update(self, MAK4_UPDATE_MEASURE, NO, ^(id o) {
     host_measure(o, NULL);
   }))
FN(static void, host_schedule_measure, (id self),
   mak4_update_invalidate(&host_state(self)->updates);
   host_schedule_reveal_measure(self))
FN(static void, host_schedule_frame_refresh_cov, (id self, BOOL changed),
   host_schedule_update(self, MAK4_UPDATE_FRAMES, changed, ^(id owner) {
     struct host_state *os = host_state(owner);

     if (!os->running)
	     return;
     if (os->windows_dirty) {
	     os->windows_dirty = NO;
	     host_build_windows_impl(owner, NO, YES);
     } else {
	     mak4_assign(&os->space_topology, mak4_native_managed_displays());
     }
     if (os->front_dirty) {
	     os->front_dirty = NO;
	     mak4_space_reveals_invalidate(&os->space_state);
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

	if (!mak4_menu_notice(mak4_cstr(object), &notice))
		return;
	if (host_apply_menu_end(self, notice.end, notice.pid, nil, NO) &&
	    notice.pid == frontmost_pid()) {
		host_state(self)->last_layouts_valid = NO;
		host_schedule_reveal_measure(self);
	}
}

static BOOL
host_position_reveal_window(id self, size_t i, id win,
                            struct mak4_space_target target, double amount)
{
	struct host_state *s = host_state(self);
	struct mak4_surface surface = mak4_panel_bg_surface(
		s->configuration, target.screen, target.fullscreen != 0);
	struct mak4_panel_config popup_cfg =
		mak4_surface_config(mak4_panel_bg_presentation_config(
			s->configuration, target.fullscreen != 0));
	double shift;
	CGRect frame;

	host_update_popup_edge(self, win, target, surface, amount);
	shift = host_reveal_shift(popup_cfg, surface.thickness, amount);
	frame = MSG1(CGRect, s->background, "baseFrameAtIndex:", size_t, i);
	frame.origin.y += shift;
	if (!CGRectEqualToRect(mak4_frame(win), frame)) {
		MV2(win, "setFrame:display:", CGRect, frame, BOOL, NO);
		return YES;
	}
	return NO;
}

static void
schedule_reveal_settle(id self)
{
	struct host_state *s = host_state(self);

	if (!s->running)
		return;
	arm_timer(&s->reveal_settle_source, s->weak_self, "revealSettle",
	          (int64_t)(120 * NSEC_PER_MSEC), 20 * NSEC_PER_MSEC, ^(id o) {
		    struct host_state *hs = host_state(o);

		    cancel_timer(&hs->reveal_settle_source);
		    if (hs->running)
			    host_reveal_space(o, NULL, 0);
		  });
}

static void
host_reveal_space(id self, SEL cmd, uint64_t space)
{
	struct host_state *s = host_state(self);
	BOOL changed = NO, vis_changed = NO, partial_fs = NO;
	BOOL any_fs_matched = NO;
	int bot = mak4_surface_config(s->configuration).location ==
	          MAK4_PANEL_LOCATION_BOTTOM;
	size_t i, matched = 0;
	unsigned long nwin = mak4_count(s->windows);

	(void)cmd;
	if (!s->running)
		return;
	if (s->panel_reveal_count != s->space_target_count) {
		mak4_space_reveals_invalidate(&s->space_state);
		host_schedule_reveal_measure(self);
		return;
	}
	for (i = 0; i < s->space_target_count && i < nwin; i++) {
		struct mak4_space_target target = s->space_targets[i];
		double amount;
		id win = mak4_at(s->windows, i);
		BOOL is_cur =
			s->current_panels && IDXHAS(s->current_panels, i);
		BOOL on_space, vc;

		if (target.fullscreen && !is_cur) {
			s->panel_reveals[i] = 0.0;
			vc = host_apply_panel_visibility(s, win, &target, NO,
			                                 0.0, NO, nil, nil);
			vis_changed |= vc;
			changed |= vc;
			continue;
		}
		if (!target.screen ||
		    (space && target.space != space &&
		     target.parent != space) ||
		    !is_cur)
			continue;
		matched++;
		if (target.fullscreen)
			any_fs_matched = YES;
		amount = host_effective_reveal(s, i, YES, 1);
		if (mak4_overview_active(&s->overview))
			continue;
		s->panel_reveals[i] = amount;
		if (!bot && target.fullscreen && amount > 0.0 && amount < 1.0)
			partial_fs = YES;
		if (host_position_reveal_window(self, i, win, target, amount))
			changed = YES;
		on_space = mak4_space_current(&target, s->space_topology) != 0;
		vc = host_apply_panel_visibility(s, win, &target, on_space,
		                                 amount, NO, nil, nil);
		vis_changed |= vc;
		changed |= vc;
	}
	if (partial_fs && !mak4_overview_active(&s->overview))
		schedule_reveal_settle(self);
	else
		cancel_timer(&s->reveal_settle_source);
	if (!mak4_overview_active(&s->overview) &&
	    ((space && !matched) ||
	     (!space && (!changed || !any_fs_matched)))) {
		id topo = mak4_native_managed_displays();
		size_t nt = 0, j;
		struct mak4_space_target *tg =
			copy_space_targets(topo, &nt, NO, NULL);
		BOOL found_in_topo = NO, targets_same = NO, current_same = NO;

		if (topo && tg) {
			for (j = 0; space && j < nt; j++) {
				if (tg[j].space == space ||
				    tg[j].parent == space) {
					found_in_topo = YES;
					break;
				}
			}
			targets_same = nt == s->space_target_count &&
			               mak4_space_targets_equal(
					       tg, nt, s->space_targets,
					       s->space_target_count);
			current_same = targets_same;
			for (j = 0; !space && current_same && j < nt; j++) {
				BOOL was_cur =
					s->current_panels &&
					MSG1(BOOL, s->current_panels,
					     "containsIndex:", unsigned long,
					     j);
				BOOL is_cur =
					mak4_space_current(&tg[j], topo) != 0;
				if (was_cur != is_cur)
					current_same = NO;
			}
		}
		free(tg);
		if (topo && (space ? found_in_topo :
		                     (!targets_same || !current_same))) {
			mak4_assign(&s->space_topology, topo);
			mak4_space_reveals_invalidate(&s->space_state);
			if (!targets_same)
				host_schedule_build_windows(self);
			else
				host_schedule_reveal_measure(self);
		}
		if (vis_changed)
			host_post_source_layouts(self);
		return;
	}
	if (vis_changed || (changed && !partial_fs))
		host_post_source_layouts(self);
}

static void
host_step_bottom_reveal(id self, double now)
{
	struct host_state *s = host_state(self);
	double amount, show_reveal;
	size_t i;
	unsigned long nwin;
	BOOL vis_changed = NO, settled;

	if (!s->running || mak4_overview_active(&s->overview) ||
	    !s->panel_reveals ||
	    s->panel_reveal_count != s->space_target_count) {
		if (s->bottom_reveal_link)
			SB(s->bottom_reveal_link, "setPaused:", YES);
		return;
	}
	amount = mak4_panel_motion_value(s->bottom_reveal_motion, now);
	if (amount < 0.0)
		amount = 0.0;
	else if (amount > 1.0)
		amount = 1.0;
	show_reveal = s->bottom_reveal_motion.target > 0.0 ?
	                      fmax(amount, 1e-6) :
	                      amount;
	nwin = mak4_count(s->windows);
	for (i = 0; i < s->space_target_count && i < nwin; i++) {
		struct mak4_space_target target = s->space_targets[i];
		id win;
		BOOL on_space;

		if (!target.screen || !target.fullscreen ||
		    !IDXHAS(s->current_panels, i))
			continue;
		s->panel_reveals[i] = amount;
		win = mak4_at(s->windows, i);
		if (host_position_reveal_window(self, i, win, target, amount))
			s->input_regions_deferred = YES;
		on_space = mak4_space_current(&target, s->space_topology) != 0;
		if (host_apply_panel_visibility(s, win, &target, on_space,
		                                show_reveal, NO, nil, nil))
			vis_changed = YES;
	}
	settled = !mak4_panel_motion_active(s->bottom_reveal_motion, now);
	if (settled) {
		if (s->bottom_reveal_link)
			SB(s->bottom_reveal_link, "setPaused:", YES);
		if (s->input_regions_deferred)
			host_flush_deferred_input_regions(self);
	}
	if (vis_changed || settled)
		host_post_source_layouts(self);
}

static void
host_bottom_reveal_frame(id self, SEL cmd, id link)
{
	struct host_state *s = host_state(self);

	(void)cmd;
	if (!s->running || mak4_overview_active(&s->overview)) {
		SB(link, "setPaused:", YES);
		return;
	}
	if (mak4_try_log("bottomRevealFrame", ^{
	      host_step_bottom_reveal(self, CACurrentMediaTime());
	    }))
		SB(link, "setPaused:", YES);
}

static void
host_tick_bottom_reveal(id self)
{
	struct host_state *s = host_state(self);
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
		struct mak4_space_target target = s->space_targets[i];
		struct mak4_surface surface;
		CGRect sf;
		BOOL in_x;

		if (!target.screen || !target.fullscreen ||
		    !IDXHAS(s->current_panels, i))
			continue;
		found = YES;
		sf = MSG(CGRect, target.screen, "frame");
		surface = mak4_panel_bg_surface(s->configuration,
		                                target.screen, YES);
		in_x = pt.x >= CGRectGetMinX(sf) && pt.x <= CGRectGetMaxX(sf);
		if (in_x && pt.y <= CGRectGetMinY(sf) + 2.0)
			want = 1;
		else if (!buttons &&
		         (!in_x ||
		          pt.y > CGRectGetMinY(sf) + surface.thickness + 16.0))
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
	struct host_state *s = host_state(self);
	struct mak4_weak *w = s->weak_self;
	unsigned long mask = (1UL << 5) | (1UL << 2) | (1UL << 4) |
	                     (1UL << 6) | (1UL << 7) | (1UL << 26) |
	                     (1UL << 27);
	id frv, mon;
	size_t i;
	int need = 0;

	if (s->running &&
	    mak4_surface_config(s->configuration).location ==
	            MAK4_PANEL_LOCATION_BOTTOM &&
	    (!(frv = mak4_get(s->configuration, "fullscreenReveal")) ||
	     mak4_flag(frv)) &&
	    s->current_panels) {
		for (i = 0; i < s->space_target_count; i++) {
			if (s->space_targets[i].screen &&
			    s->space_targets[i].fullscreen &&
			    IDXHAS(s->current_panels, i)) {
				need = 1;
				break;
			}
		}
	}
	if (!need) {
		clear_bottom_reveal_timer(s);
		return;
	}
	if (!s->bottom_global_monitor) {
		mon = MSG2(id, CLS("NSEvent"),
		           "addGlobalMonitorForEventsMatchingMask:handler:",
		           unsigned long, mask, void (^)(id), ^(id ev) {
			     (void)ev;
			     host_weak_try(w, "bottomRevealGlobal", ^(id o) {
			       host_tick_bottom_reveal(o);
			     });
			   });
		if (mon)
			assign_owned(&s->bottom_global_monitor,
			             (id)CFRetain(mon));
	}
	if (!s->bottom_local_monitor) {
		mon = MSG2(id, CLS("NSEvent"),
		           "addLocalMonitorForEventsMatchingMask:handler:",
		           unsigned long, mask, id (^)(id), ^id(id ev) {
			     host_weak_try(w, "bottomRevealLocal", ^(id o) {
			       host_tick_bottom_reveal(o);
			     });
			     return ev;
			   });
		if (mon)
			assign_owned(&s->bottom_local_monitor,
			             (id)CFRetain(mon));
	}
	host_tick_bottom_reveal(self);
}

static id
host_hosted_status_owners(id self)
{
	id record = PATHJOIN(host_status_state(self), STR("status.pids"));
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
		int v = MSG(int, mak4_at(lines, i), "intValue");

		if (v > 0)
			MV1(hosted, "addObject:", id, mak4_integer(v));
	}
	return hosted;
}

static void
host_attach_status_owners(id self, id discovered)
{
	struct host_state *s = host_state(self);
	id state = host_status_state(self);
	id hosted = host_hosted_status_owners(self);
	id owners = discovered ? MID(discovered, "mutableCopy") :
	                         MC("NSMutableSet", "new");
	id list;
	unsigned long i, n;
	struct mak4_weak *w = s->weak_self;

	MV1(owners, "addObjectsFromArray:", id,
	    MID(s->tray_surfaces, "allKeys"));
	if (!s->status_pending)
		assign_owned(&s->status_pending, MC("NSMutableSet", "new"));
	list = MID(owners, "allObjects");
	n = mak4_count(list);
	for (i = 0; i < n; i++) {
		id pid_obj = mak4_at(list, i);
		pid_t pid = MSG(int, pid_obj, "intValue");
		id port = host_tray_port_for_pid(self, pid);
		char path[PROC_PIDPATHINFO_MAXSIZE] = { 0 };
		uint64_t birth;
		id rebind;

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
		rebind = DGET(s->status_rebinds, pid_obj);
		if (!birth || (mak4_length(port) && rebind &&
		               MSG(unsigned long long, rebind,
		                   "unsignedLongLongValue") == birth))
			continue;
		if (mak4_length(port))
			DSET(s->status_rebinds, pid_obj, mak4_u64(birth));
		MV1(s->status_pending, "addObject:", id, pid_obj);
		host_watch_owner(self, pid);
		if (!mak4_status_launch(
			    s->status_launches, s->root, state, pid,
			    ^(int success) {
			      id owner = mak4_weak_load(w);
			      id key;

			      if (!owner)
				      return;
			      key = mak4_integer(pid);
			      MV1(host_state(owner)->status_pending,
			          "removeObject:", id, key);
			      if (!success)
				      DDEL(host_state(owner)->status_rebinds,
				           key);
			      CFRelease(owner);
			    })) {
			MV1(s->status_pending, "removeObject:", id, pid_obj);
			DDEL(s->status_rebinds, pid_obj);
		}
	}
	CFRelease(owners);
}

static void
host_status_items_changed(id self)
{
	struct host_state *s = host_state(self);
	unsigned long gen;
	id hosted;
	CFSetRef hosted_ref;
	struct mak4_weak *w;

	if (!s->running || !s->owns_session_endpoint ||
	    !s->coordinates_status ||
	    mak4_status_startup_pending(&s->status_startup))
		return;
	if (s->status_scan_pending) {
		s->status_scan_queued = YES;
		return;
	}
	s->status_scan_pending = YES;
	s->status_scan_queued = NO;
	gen = s->generation;
	hosted = host_hosted_status_owners(self);
	MV1(hosted, "addObjectsFromArray:", id,
	    MID(s->tray_surfaces, "allKeys"));
	hosted_ref = (CFSetRef)CFRetain(hosted);
	w = mak4_weak_retain(s->weak_self);
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
	  void *pool = objc_autoreleasePoolPush();
	  __block CFSetRef owners = NULL;

	  mak4_try_log("statusItemsChanged", ^{
	    owners = mak4_status_discover(hosted_ref);
	  });
	  CFRelease(hosted_ref);
	  objc_autoreleasePoolPop(pool);
	  dispatch_async(dispatch_get_main_queue(), ^{
	    host_weak_try_rel(w, "statusItemsChanged main", ^(id host) {
	      struct host_state *hs = host_state(host);

	      if (!hs->running || hs->generation != gen)
		      return;
	      hs->status_scan_pending = NO;
	      if (owners)
		      host_attach_status_owners(host, (id)owners);
	      if (hs->status_scan_queued) {
		      hs->status_scan_queued = NO;
		      host_status_items_changed(host);
	      }
	    });
	    if (owners)
		    CFRelease(owners);
	  });
	});
}

static void
notify_released_frames(id host, CFDataRef batch)
{
	struct host_state *hs = host_state(host);
	const struct released_frame *items =
		(const struct released_frame *)CFDataGetBytePtr(batch);
	size_t n = (size_t)CFDataGetLength(batch) / sizeof(*items);
	size_t j;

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
	  struct host_state *s = host_state(self);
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
		  tlist = DGET(s->tray_surfaces, pkey);
		  nt = mak4_count(tlist);
		  for (ti = 0; ti < nt; ti++) {
			  id item = mak4_at(tlist, ti);

			  if (mak4_flag(mak4_get(item, "raster")) &&
			      MSG(unsigned long long, mak4_get(item, "window"),
				  "unsignedLongLongValue") == identity) {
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
			  if (MACH_PORT_VALID(control))
				  mach_port_deallocate(mach_task_self(),
					               control);
			  CFRelease(surface);
			  continue;
		  }
		  if (MACH_PORT_VALID(control))
			  mach_port_deallocate(mach_task_self(), control);
		  if (!drawn) {
			  id pdict = DGET(s->tray_pixels, pkey);
			  id id_key = mak4_u64(identity);
			  IOSurfaceRef old;

			  if (!pdict) {
				  pdict = MC("NSMutableDictionary", "new");
				  DSET(s->tray_pixels, pkey, pdict);
				  CFRelease(pdict);
			  }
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
		  struct mak4_weak *w = mak4_weak_retain(s->weak_self);
		  CFDataRef batch = CFDataCreate(
			  NULL, (const UInt8 *)released,
			  (CFIndex)(nreleased * sizeof(*released)));

		  MV1(CLS("CATransaction"),
		      "setCompletionBlock:", void (^)(void), ^{
			id host = mak4_weak_load(w);

			mak4_weak_release(w);
			if (host && batch)
				notify_released_frames(host, batch);
			if (host)
				CFRelease(host);
			if (batch)
				CFRelease(batch);
		      });
	  }
	});
	MV(CLS("CATransaction"), "commit");
}

static void
host_start_tray_pixels(id self)
{
	struct host_state *s = host_state(self);
	id name = mak4_remote_channel("org.mak4.panel.status-pixels");
	struct mak4_weak *w = s->weak_self;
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
		    struct host_state *hs = host_state(host);

		    mak4_host_status_invalidate(&hs->host_state, pid);
		    MV1(hs->source_layouts, "forgetPort:", id, STR(port_name));
		    host_watch_owner(host, pid);
		    host_schedule_reveal_measure(host);
		  });
		},
		^(pid_t pid, const char *verb, const char *argument) {
		  host_weak_try(w, "status control", ^(id host) {
		    struct host_state *hs = host_state(host);
		    id arg_str = STR(argument);

		    hs->receiving_status_capability = YES;
		    if (!strcmp(verb, "retry")) {
			    mak4_host_status_invalidate(&hs->host_state, pid);
			    MV1(hs->source_layouts, "forgetPort:", id,
				arg_str);
			    host_schedule_reveal_measure(host);
		    }
		    if (!strcmp(verb, "status") &&
			MSG(int, arg_str, "intValue") == pid)
			    host_status_changed(host, arg_str);
		    if (!strcmp(verb, "tray")) {
			    id data = mak4_remote_decode(arg_str);

			    if (mak4_kind(data, "NSDictionary") &&
				MSG(int, mak4_get(data, "pid"), "intValue") ==
				        pid)
				    host_remote_changed(host, NULL, arg_str,
					                STR("tray"));
		    }
		    hs->receiving_status_capability = NO;
		  });
		});
	host_need(s->tray_transport != NULL,
	          "Cannot register status-control receiver");
	dispatch_source_set_event_handler(s->tray_pixel_source, ^{
	  id host = mak4_weak_load(w);

	  if (!host)
		  return;
	  host_read_tray_pixels(host);
	  CFRelease(host);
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
	struct host_state *s = host_state(self);

	if (!s->awaiting_dock)
		return;
	s->awaiting_dock = NO;
	MV2(mak4_ws(), "removeObserver:forKeyPath:", id, self, id,
	    STR("runningApplications"));
}

static void
host_observe_kvo(id self, SEL cmd, id key, id object, id change, void *context)
{
	struct objc_super super = { self, objc_getClass("NSObject") };

	if (object == mak4_ws() && mak4_eqs(key, "runningApplications")) {
		mak4_try_log("KVO runningApplications", ^{
		  host_repair_dock(self, NULL, nil);
		});
		return;
	}
	((void (*)(struct objc_super *, SEL, id, id, id,
	           void *))objc_msgSendSuper)(&super, cmd, key, object, change,
	                                      context);
}

static void
host_repair_dock(id self, SEL cmd, id app)
{
	struct host_state *s = host_state(self);

	(void)cmd;
	if (s->menubar_only || !s->owns_session_endpoint || !s->running)
		return;
	mak4_try_log("repairDock", ^{
	  id target_app = app ? app : FIRST(APPS("com.apple.dock"));
	  pid_t pid;
	  struct mak4_weak *w;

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
	  if (!mak4_eqs(MID(target_app, "bundleIdentifier"),
		        "com.apple.dock") ||
	      MSG(BOOL, target_app, "isTerminated") ||
	      MSG(pid_t, target_app, "processIdentifier") == s->dock_pid)
		  return;
	  host_stop_awaiting_dock(self);
	  mak4_panel_ready_dock(1);
	  pid = MSG(pid_t, target_app, "processIdentifier");
	  mak4_dock_session_stop(s->dock_session);
	  s->dock_session = NULL;
	  s->dock_ready = NO;
	  s->dock_pid = pid;
	  w = s->weak_self;
	  s->dock_watch = mak4_owner_watch_update(
		  s->dock_watch, pid, ^(const struct mak4_owner_watch *watch) {
		    host_weak_try(w, "dock exit", ^(id owner) {
		      struct host_state *os = host_state(owner);

		      if (os->dock_watch != watch)
			      return;
		      mak4_owner_watch_stop(os->dock_watch);
		      os->dock_watch = NULL;
		      mak4_dock_session_stop(os->dock_session);
		      os->dock_session = NULL;
		      if (os->badges) {
			      mak4_dock_badges_stop(os->badges);
			      os->badge_restarts = 0;
		      }
		      os->dock_pid = 0;
		      os->dock_ready = NO;
		      mak4_overview_refresh(&os->overview, 0);
		      host_repair_dock(owner, NULL, nil);
		    });
		  });
	  s->dock_session = mak4_dock_session_start(
		  FSREP(s->root),
		  FSREP(PATHJOIN(NSTemporaryDirectory(), STR("mak4"))), pid,
		  ^(int success) {
		    host_weak_try(w, "dock session", ^(id owner) {
		      struct host_state *os = host_state(owner);

		      if (!os->running || os->dock_pid != pid)
			      return;
		      os->dock_ready = success != 0;
		      mak4_overview_refresh(&os->overview, 0);
		      if (success) {
			      host_publish_fade_windows(owner, NULL);
			      milestone("ready");
			      mak4_panel_ready_dock(0);
			      host_watch_applets(owner);
			      host_serve_dock(owner);
		      } else {
			      fprintf(stderr,
				      "Panel: Dock %d retirement and fade "
				      "setup failed\n",
				      pid);
			      mak4_panel_ready_dock(0);
		      }
		    });
		  });
	});
}

static void
applets_changed(void *context)
{
	id host = context;

	mak4_try_log("appletsChanged", ^{
	  struct host_state *s = host_state(host);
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
	id owner = mak4_weak_load(ctx);

	if (!owner)
		return;
	if (host_state(owner)->model)
		MV1(host_state(owner)->model, "setBadges:", id, badges);
	CFRelease(owner);
}

static void
badges_died_cb(int served, void *ctx)
{
	id owner = mak4_weak_load(ctx);
	struct host_state *os;
	id failure = nil;

	if (!owner)
		return;
	os = host_state(owner);
	if (!os->running) {
		CFRelease(owner);
		return;
	}
	if (served && os->dock_pid > 0) {
		fprintf(stderr,
		        "Panel: mak4-dockd died holding the Dock server; "
		        "restarting Dock %d\n",
		        os->dock_pid);
		kill(os->dock_pid, SIGTERM);
	}
	if (os->badge_restarts < 3) {
		os->badge_restarts++;
		if (!mak4_dock_badges_start(os->badges, &failure))
			fprintf(stderr,
			        "Panel: cannot restart mak4-dockd: %s\n",
			        mak4_cstr(
					MID(failure, "localizedDescription")));
	}
	CFRelease(owner);
}

static void
host_serve_dock(id self)
{
	struct host_state *s = host_state(self);
	id err = nil;

	if (!s->running)
		return;
	if (!s->badges) {
		char svc[64];
		id daemon = PATHJOIN(s->root, STR("build/mak4-dockd"));
		id b;

		snprintf(svc, sizeof(svc), "org.mak4.dockd.%u", getuid());
		b = mak4_dock_badges_create(mak4_cstr(daemon), svc);
		mak4_assign(&s->badges, b);
		mak4_dock_badges_set_changed(s->badges, badges_changed_cb,
		                             s->weak_self);
		mak4_dock_badges_set_died(s->badges, badges_died_cb,
		                          s->weak_self);
	}
	if (!mak4_dock_badges_running(s->badges) &&
	    !mak4_dock_badges_start(s->badges, &err))
		fprintf(stderr, "Panel: cannot start mak4-dockd: %s\n",
		        mak4_cstr(MID(err, "localizedDescription")));
}

static void
host_watch_applets(id self)
{
	struct host_state *s = host_state(self);
	char tray_dir[PATH_MAX];
	const char *root_fs = FSREP(s->root);

	if (s->watching_applets || !s->running)
		return;
	s->watching_applets = YES;
	if (!mak4_asset_dir(root_fs, "tray", tray_dir, sizeof(tray_dir)))
		snprintf(tray_dir, sizeof(tray_dir), "%s/assets/tray",
		         root_fs);
	tray_applets_watch(tray_dir, applets_changed, self);
}

static void
host_cancel_status_startup_watch(id self)
{
	struct host_state *s = host_state(self);

	mak4_owner_watch_stop(s->status_startup_watch);
	s->status_startup_watch = NULL;
	if (s->status_startup_watched) {
		notify_cancel(s->status_startup_token);
		s->status_startup_watched = NO;
	}
}

static void
host_finish_status_startup(id self)
{
	struct host_state *s = host_state(self);
	struct mak4_weak *w;

	if (!mak4_status_startup_finish(&s->status_startup))
		return;
	host_cancel_status_startup_watch(self);
	mak4_panel_ready_release();
	w = mak4_weak_retain(s->weak_self);
	dispatch_async(dispatch_get_main_queue(), ^{
	  host_weak_try_rel(w, "finishStatusStartup", ^(id owner) {
	    host_status_items_changed(owner);
	    malloc_zone_pressure_relief(NULL, 0);
	  });
	});
}

static void
host_begin_status_startup(id self)
{
	struct host_state *s = host_state(self);
	struct mak4_weak *w = s->weak_self;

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
			  id owner = mak4_weak_load(w);

			  (void)token;
			  if (!owner)
				  return;
			  host_finish_status_startup(owner);
			  CFRelease(owner);
			}) == NOTIFY_STATUS_OK;
	host_need(s->status_startup_watched,
	          "Cannot watch initial status setup");
	s->status_startup_watch = mak4_owner_watch_update(
		NULL, s->status_startup.controller,
		^(const struct mak4_owner_watch *watch) {
		  id owner = mak4_weak_load(w);

		  if (!owner)
			  return;
		  if (host_state(owner)->status_startup_watch == watch)
			  host_finish_status_startup(owner);
		  CFRelease(owner);
		});
	host_need(s->status_startup_watch != NULL,
	          "Cannot watch status-startup controller");
}

static void
host_cancel_menus(struct host_state *s)
{
	unsigned long i, n = mak4_count(s->windows);

	for (i = 0; i < n; i++) {
		id fb = host_fallback_in(mak4_at(s->windows, i));
		if (fb)
			MV(fb, "cancelMenu");
	}
}

static void
host_handle_active_space_changed(id self)
{
	struct host_state *s = host_state(self);
	BOOL refreshed = NO;
	int bot = mak4_surface_config(s->configuration).location ==
	          MAK4_PANEL_LOCATION_BOTTOM;
	struct mak4_space_target *wanted;
	size_t nwanted = 0;
	unsigned long i, n;

	if (!s->running)
		return;
	s->move_measure = NO;
	s->last_layouts_valid = NO;
	cancel_timer(&s->reveal_settle_source);
	mak4_assign(&s->space_topology, mak4_native_managed_displays());
	mak4_space_reveals_reset(&s->space_state);
	wanted = copy_space_targets(s->space_topology, &nwanted, NO, NULL);
	if (wanted &&
	    !space_targets_match_frames(wanted, nwanted, s->space_targets,
	                                s->space_target_count)) {
		host_adopt_desktop(
			self, NULL,
			desktop_key_in(wanted, nwanted, s->space_topology));
		free(wanted);
		host_build_windows_impl(self, NO, NO);
		host_cancel_menus(s);
		s->front_dirty = YES;
		host_schedule_frame_refresh_cov(self, NO);
		return;
	}
	free(wanted);
	host_adopt_desktop(self, NULL, host_current_desktop(self));
	host_publish_fade_windows(self, NULL);
	n = mak4_count(s->windows);
	for (i = 0; i < n; i++) {
		id w = mak4_at(s->windows, i);
		struct mak4_space_target t = space_target(w);
		id fb;
		BOOL active = mak4_space_current(&t, s->space_topology) != 0;

		if (t.fullscreen) {
			char key[48];
			double rv = 0.0;

			if (active && !bot) {
				mak4_space_key(&t, key);
				rv = mak4_space_reveal_default(
					&s->space_state, key, t.space, 1, 0.0);
				if (!isfinite(rv) || rv < 0.0)
					rv = 0.0;
			}
			if (s->panel_reveals && i < s->panel_reveal_count)
				s->panel_reveals[i] = rv;
			host_apply_panel_visibility(s, w, &t, active, rv, NO,
			                            nil, nil);
			if (active && rv > 0.0 && mak4_visible(w)) {
				mak4_panel_material_refresh(
					MID(w, "contentView"));
				refreshed = YES;
			}
		} else {
			BOOL want = mak4_visible(w) && active;

			mak4_panel_bg_set_visible(w, want);
			if (want) {
				mak4_panel_material_refresh(
					MID(w, "contentView"));
				refreshed = YES;
			}
		}
		fb = host_fallback_in(w);
		if (fb)
			MV(fb, "cancelMenu");
	}
	if (refreshed)
		MV(CLS("CATransaction"), "flush");
	s->front_dirty = YES;
	host_schedule_frame_refresh_cov(self, NO);
}

static void
host_handle_app_launched(id self, id app)
{
	struct host_state *s = host_state(self);
	pid_t pid = app ? MSG(pid_t, app, "processIdentifier") : 0;

	s->finder_pid_valid = NO;
	mak4_overview_refresh(&s->overview, 0);
	if (!s->menubar_only)
		host_repair_dock(self, NULL, app);
	if (pid > 0 && s->running && s->owns_session_endpoint &&
	    s->coordinates_status &&
	    !mak4_status_startup_pending(&s->status_startup)) {
		id pkey = mak4_integer(pid);
		id hosted = host_hosted_status_owners(self);

		if (!DGET(s->tray_surfaces, pkey) &&
		    !MSG1(BOOL, hosted, "containsObject:", id, pkey)) {
			unsigned long gen = s->generation;
			struct mak4_weak *w = mak4_weak_retain(s->weak_self);

			dispatch_async(
				dispatch_get_global_queue(QOS_CLASS_UTILITY,
				                          0),
				^{
				  void *pool = objc_autoreleasePoolPush();
				  __block int found = 0;

				  mak4_try_log("appLaunched probe", ^{
				    found = mak4_status_probe_pid(pid);
				  });
				  objc_autoreleasePoolPop(pool);
				  dispatch_async(dispatch_get_main_queue(), ^{
				    host_weak_try_rel(
					    w, "appLaunched probe main",
					    ^(id host) {
					      struct host_state *hs =
						      host_state(host);

					      if (!found || !hs->running ||
						  hs->generation != gen ||
						  !hs->owns_session_endpoint ||
						  !hs->coordinates_status ||
						  mak4_status_startup_pending(
							  &hs->status_startup))
						      return;
					      host_attach_status_owners(
						      host,
						      MSG1(id, CLS("NSSet"),
						           "setWithObject:",
						           id,
						           mak4_integer(pid)));
					    });
				  });
				});
		}
	}
	host_schedule_frame_refresh(self);
}

static void
host_observe(id self, id center, id name, void (^block)(id, id))
{
	struct host_state *s = host_state(self);
	struct mak4_weak *w = s->weak_self;
	id tag_str = STR(mak4_cstr(name) ? mak4_cstr(name) : "unknown");
	id tok, pair_objs[2];

	tok = mak4_addobs(center, name, nil,
	                  MC("NSOperationQueue", "mainQueue"), ^(id n) {
			    char label[128];

			    snprintf(label, sizeof(label), "observer %s",
			             mak4_utf8(tag_str));
			    host_weak_try(w, label, ^(id owner) {
			      block(owner, n);
			    });
			  });
	if (tok) {
		if (!s->observers)
			assign_owned(&s->observers,
			             MC("NSMutableArray", "new"));
		pair_objs[0] = center;
		pair_objs[1] = tok;
		MV1(s->observers, "addObject:", id,
		    MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *,
		         pair_objs, unsigned long, 2));
	}
}

static void
host_watch_running_apps(struct host_state *s)
{
	id apps;
	unsigned long i, n;

	if (!s->moves)
		return;
	apps = MID(mak4_ws(), "runningApplications");
	n = mak4_count(apps);
	for (i = 0; i < n; i++) {
		id app = mak4_at(apps, i);
		pid_t pid = app ? MSG(pid_t, app, "processIdentifier") : 0;

		if (mak4_coverage_owner_eligible(pid))
			mak4_window_moves_watch(s->moves, pid);
	}
}

static void
host_handle_wake(id self)
{
	struct host_state *s = host_state(self);

	if (!s->running)
		return;
	clear_floating_display_link(s);
	clear_bottom_reveal_link(s);
	mak4_overview_refresh(&s->overview, 0);
	host_sync_moves(self, s);
	host_watch_running_apps(s);
	s->front_dirty = YES;
	host_schedule_frame_refresh(self);
}

static void
host_on_note(id o, int kind, id n)
{
	struct host_state *os = host_state(o);
	id obj, app;

	switch (kind) {
	case 0:
		obj = MID(n, "object");
		if (os->running && mak4_kind(obj, "NSPanel") &&
		    MSG1(unsigned long, os->windows,
		         "indexOfObjectIdenticalTo:", id,
		         obj) != (unsigned long)LONG_MAX)
			host_update_occlusion(o, obj);
		break;
	case 1:
		obj = MID(n, "object");
		if (mak4_kind(obj, "NSString"))
			host_status_changed(o, obj);
		break;
	case 2:
		host_remote_changed(o, NULL, MID(n, "object"), STR("tray"));
		break;
	case 3:
		host_remote_changed(o, NULL, MID(n, "object"), STR("menu"));
		break;
	case 4:
		obj = MID(n, "object");
		if (mak4_kind(obj, "NSString"))
			host_menu_changed(o, obj);
		break;
	case 5:
		os->front_dirty = YES;
		host_schedule_frame_refresh_cov(o, NO);
		break;
	case 6:
		os->front_dirty = YES;
		host_schedule_frame_refresh(o);
		break;
	case 7:
		host_handle_active_space_changed(o);
		break;
	case 8:
		host_handle_app_launched(o, DGET(MID(n, "userInfo"),
		                                 NSWorkspaceApplicationKey));
		break;
	case 9:
		app = DGET(MID(n, "userInfo"), NSWorkspaceApplicationKey);
		os->finder_pid_valid = NO;
		host_owner_exited(
			o, app ? MSG(pid_t, app, "processIdentifier") : 0);
		break;
	case 10:
		host_handle_wake(o);
		break;
	case 11:
		host_schedule_build_windows(o);
		break;
	}
}

static void
host_start(id self, SEL cmd)
{
	struct host_state *s = host_state(self);
	struct mak4_weak *w = s->weak_self;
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
	}
	milestone("start");
	if (s->owns_session_endpoint)
		host_start_tray_pixels(self);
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
	if (s->owns_session_endpoint && s->coordinates_status &&
	    !mak4_status_startup_pending(&s->status_startup)) {
		struct mak4_weak *w2 = mak4_weak_retain(w);

		dispatch_async(dispatch_get_main_queue(), ^{
		  host_weak_try_rel(w2, "statusStartup", ^(id owner) {
		    host_status_items_changed(owner);
		  });
		});
	}
	milestone("visibility");
	mak4_overview_start(&s->overview, 0, ^(int active) {
	  host_weak_try(w, "overview", ^(id owner) {
	    struct host_state *os = host_state(owner);
	    unsigned long i, n = mak4_count(os->windows);

	    for (i = 0; i < n; i++) {
		    id win = mak4_at(os->windows, i);

		    if (active) {
			    id fb = host_fallback_in(win);

			    if (fb)
				    MV(fb, "cancelMenu");
		    } else {
			    mak4_panel_material_refresh(
				    MID(win, "contentView"));
		    }
	    }
	    DISTPOST(STR("org.mak4.panel.overview"), STR(active ? "1" : "0"));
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
	for (oi = 0; oi < LEN(obs); oi++) {
		int k = obs[oi].kind;

		if (obs[oi].status_only && !s->coordinates_status)
			continue;
		host_observe(self, centers[obs[oi].ctr], obs[oi].name,
		             ^(id o, id n) {
			       host_on_note(o, k, n);
			     });
	}
	s->reveal_events = mak4_reveal_events_start("org.mak4.panel.reveal", ^{
	  host_weak_try(w, "revealEvents", ^(id o) {
	    if (host_state(o)->running)
		    host_reveal_space(o, NULL, 0);
	  });
	});
	sync_bottom_reveal_timer(self);
	milestone("observers");
	mak4_window_moves_destroy(s->moves);
	s->moves = NULL;
	host_sync_moves(self, s);
	milestone("moves");
	host_seed_fronts(self);
	milestone("fronts");
	clear_display_reconfig(s);
	s->display_reconfig_ctx = mak4_weak_retain(s->weak_self);
	if (s->display_reconfig_ctx &&
	    CGDisplayRegisterReconfigurationCallback(
		    host_display_reconfig_cb, s->display_reconfig_ctx) ==
	            kCGErrorSuccess) {
		s->display_reconfig_registered = YES;
	} else {
		mak4_weak_release(s->display_reconfig_ctx);
		s->display_reconfig_ctx = NULL;
	}
	mak4_window_events_stop(s->window_events);
	s->window_events =
		mak4_window_events_start(^(uint32_t type, uint32_t win) {
		  (void)win;
		  host_weak_try(w, "windowEvents", ^(id owner) {
		    struct host_state *os = host_state(owner);

		    if (!os->running)
			    return;
		    if (type == 0x32b) {
			    host_schedule_frame_refresh_cov(owner, NO);
		    } else if (type == 0x324 || type == 0x326) {
			    os->coverage_notices++;
			    host_window_moves(owner);
		    }
		  });
		});
	milestone("before windows");
	host_build_windows_impl(self, YES, YES);
	milestone("windows built");
	mak4_panel_ready();
	if (s->lazy_desktop_pending) {
		struct mak4_weak *w2 = mak4_weak_retain(w);

		s->lazy_desktop_pending = NO;
		dispatch_async(dispatch_get_main_queue(), ^{
		  host_weak_try_rel(w2, "lazyDesktopPanels", ^(id owner) {
		    if (host_state(owner)->running)
			    host_build_windows_impl(owner, NO, YES);
		    malloc_zone_pressure_relief(NULL, 0);
		  });
		});
	} else {
		malloc_zone_pressure_relief(NULL, 0);
	}
	if (s->coordinates_status)
		DISTPOST(STR("org.mak4.panel.status-request"), nil);
	DISTPOST(STR("org.mak4.panel.menu-request"), nil);
}

static void
host_stop(id self, SEL cmd)
{
	struct host_state *s = host_state(self);
	id colls[] = { s->status_pending,     s->status_rebinds,
	               s->tray_pixels,        s->tray_surfaces,
	               s->menu_surfaces,      s->windows,
	               s->unoccluded_windows, s->fs_pool };
	size_t i;

	(void)cmd;
	clear_floating_display_link(s);
	clear_bottom_reveal_link(s);
	if (s->owns_session_endpoint && !s->menubar_only &&
	    !s->watching_applets)
		fprintf(stderr, "Panel: stopped before Dock readiness; "
		                "applets were not started\n");
	s->running = NO;
	s->windows_dirty = NO;
	s->front_dirty = NO;
	s->status_scan_pending = NO;
	s->status_scan_queued = NO;
	s->source_layouts_deferred = NO;
	s->input_regions_deferred = NO;
	s->move_measure = NO;
	s->finder_pid_valid = NO;
	s->last_layouts_valid = NO;
	s->lazy_desktop_pending = NO;
	mak4_status_startup_finish(&s->status_startup);
	host_cancel_status_startup_watch(self);
	mak4_assign(&s->fallback_items, nil);
	if (!s->menubar_only && s->badges) {
		mak4_dock_badges_stop(s->badges);
		mak4_assign(&s->badges, nil);
	}
	s->keyboard_active = NO;
	s->tray_pixel_port = MACH_PORT_NULL;
	host_stop_owned_handles(self);
	host_post_source_layouts(self);
	host_stop_event_handles(self);
	s->docked = NO;
	mak4_panel_bg_set_docked(NO);
	reset_floating_motion(s);
	mak4_update_cancel(&s->updates);
	s->generation++;
	DISTPOST(STR("org.mak4.panel.overview"), STR("0"));
	clear_observers(s);
	if (s->source_layouts)
		MV(s->source_layouts, "clear");
	mak4_assign(&s->tray_layout, nil);
	host_close_windows(self, s->windows, YES);
	if (s->fs_pool)
		host_close_windows(self, MID(s->fs_pool, "allValues"), YES);
	for (i = 0; i < LEN(colls); i++)
		if (colls[i])
			MV(colls[i], "removeAllObjects");
	if (s->fade_sources)
		mak4_fade_sources_update(s->fade_sources, s->tray_surfaces);
	mak4_assign(&s->coverage_spaces, nil);
	mak4_assign(&s->space_coverage, nil);
	host_publish_fade_windows(self, NULL);
	if (s->background)
		MV(s->background, "clear");
}

static void
register_panel_host_methods(void)
{
	static const struct {
		const char *name;
		IMP imp;
		const char *enc;
	} methods[] = {
		{ "dealloc", (IMP)host_dealloc, "v@:" },
		{ "initWithRoot:configuration:", (IMP)host_init_root_cfg,
		  "@@:@@" },
		{ "initWithRoot:configuration:menubarOnly:",
		  (IMP)host_init_root_cfg_menubar, "@@:@@B" },
		{ "overviewActive", (IMP)host_overview_active, "B@:" },
		{ "menubarOnly", (IMP)host_menubar_only, "B@:" },
		{ "coordinatesStatus", (IMP)host_coordinates_status, "B@:" },
		{ "setCoordinatesStatus:", (IMP)host_set_coordinates_status,
		  "v@:B" },
		{ "ownsSessionEndpoint", (IMP)host_owns_session_endpoint,
		  "B@:" },
		{ "setOwnsSessionEndpoint:",
		  (IMP)host_set_owns_session_endpoint, "v@:B" },
		{ "viewIn:", (IMP)host_view_in, "@@:@" },
		{ "fadeWindows", (IMP)host_fade_windows, "@@:" },
		{ "publishFadeWindows", (IMP)host_publish_fade_windows,
		  "v@:" },
		{ "status", (IMP)host_status, "@@:" },
		{ "snapshot:", (IMP)host_snapshot, "@@:@" },
		{ "buildWindows", (IMP)host_build_windows, "v@:" },
		{ "adoptDesktop:", (IMP)host_adopt_desktop, "v@:@" },
		{ "layoutPanels", (IMP)host_layout_panels, "v@:" },
		{ "measure", (IMP)host_measure, "v@:" },
		{ "updateTouching:", (IMP)host_update_touching, "v@:@" },
		{ "setTouching:", (IMP)host_set_touching, "v@:B" },
		{ "floatingFrame:", (IMP)host_floating_frame, "v@:@" },
		{ "bottomRevealFrame:", (IMP)host_bottom_reveal_frame,
		  "v@:@" },
		{ "remoteChanged:kind:", (IMP)host_remote_changed, "v@:@@" },
		{ "revealSpace:", (IMP)host_reveal_space, "v@:Q" },
		{ "observeValueForKeyPath:ofObject:change:context:",
		  (IMP)host_observe_kvo, "v@:@@@^v" },
		{ "repairDock:", (IMP)host_repair_dock, "v@:@" },
		{ "start", (IMP)host_start, "v@:" },
		{ "stop", (IMP)host_stop, "v@:" },
	};
	static int registered;
	Class cls = (Class)&panel_host_class;
	size_t i;

	if (registered)
		return;
	registered = 1;
	((id (*)(id, SEL))objc_msgSend)((id)cls, sel_registerName("self"));
	for (i = 0; i < LEN(methods); i++)
		mak4_class_method(cls, methods[i].name, methods[i].imp,
		                  methods[i].enc);
}

__attribute__((constructor)) static void
panel_host_ctor(void)
{
	register_panel_host_methods();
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
	const char *env = getenv("MAK4_MENU_CONFIG");
	id parsed = (menubar_only && (!env || !*env)) ?
	                    mak4_surface_read(
				    PATHJOIN(root, STR("config/menubar.json")),
				    0) :
	                    mak4_surface_configuration(root, 0);
	const char *err;

	host_need(mak4_kind(parsed, "NSDictionary"),
	          menubar_only ? "config/menubar.json is missing or invalid" :
	                         "config/panel.json is missing or invalid");
	err = mak4_surface_validate(parsed);
	host_need(!err, err);
	return parsed;
}

static CFDataRef
host_status_reply(CFMessagePortRef local, SInt32 message, CFDataRef request,
                  void *context)
{
	id host = (id)context;
	id arg = request && message != 8 ?
	                 MSG2(id, MID(CLS("NSString"), "alloc"),
	                      "initWithData:encoding:", id, (id)request,
	                      unsigned long, UTF8_ENCODING) :
	                 nil;
	__block id text = nil;
	__block CFDataRef raw = NULL;
	char label[48];
	id data;
	CFDataRef out = NULL;

	(void)local;
	snprintf(label, sizeof(label), "hostStatusReply %d", (int)message);
	if (mak4_try_log(label, ^{
	      if (message == 1) {
		      text = host_status(host, NULL);
	      } else if (message == 8) {
		      raw = host_state(host)->menubar_only ?
			            NULL :
			            mak4_minimize_targets_query(host, request);
	      } else if (message == 6 && arg) {
		      host_menu_changed(host, arg);
	      } else if (message == 4 && arg) {
		      id decoded = mak4_remote_decode(arg);

		      if (mak4_kind(decoded, "NSDictionary"))
			      host_remote_changed(host, NULL,
				                  mak4_get(decoded, "message"),
				                  mak4_get(decoded, "kind"));
	      } else if (message == 2 && arg) {
		      text = host_snapshot(host, NULL, arg);
	      }
	    })) {
		if (arg)
			CFRelease(arg);
		return NULL;
	}
	if (raw) {
		if (arg)
			CFRelease(arg);
		return raw;
	}
	if (text && (data = NSUTF8(text)))
		out = CFDataCreate(
			NULL, MSG(const UInt8 *, data, "bytes"),
			(CFIndex)MSG(unsigned long, data, "length"));
	if (arg)
		CFRelease(arg);
	return out;
}

int
panelHostStatus(int message, id argument)
{
	CFMessagePortRef remote =
		CFMessagePortCreateRemote(NULL, host_port_name);
	id payload;
	CFDataRef reply = NULL;
	SInt32 result;

	if (!remote) {
		fputs("ERROR: panel host endpoint unavailable; restart with "
		      "mak4 panel on.\n",
		      stderr);
		return 1;
	}
	payload = NSUTF8(argument);
	result = CFMessagePortSendRequest(remote, message, (CFDataRef)payload,
	                                  1, 5, kCFRunLoopDefaultMode, &reply);
	CFRelease(remote);
	if (result != kCFMessagePortSuccess || !reply) {
		if (reply)
			CFRelease(reply);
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
	app = MID(CLS("NSApplication"), "sharedApplication");
	MSG1(BOOL, app, "setActivationPolicy:", long, POLICY_PROHIBITED);
	configuration = panel_configuration(root, menubar_only);
	if (thickness) {
		id ov = MID(configuration, "mutableCopy");

		mak4_put(ov, "thickness", mak4_integer(thickness));
		configuration = MID(ov, "autorelease");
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

FN(int, runIntegratedPanel, (id root, double duration, int thickness),
   return run_host(root, duration, thickness, NO))
FN(int, runMenuBarPanel, (id root, double duration, int thickness),
   return run_host(root, duration, thickness, YES))
