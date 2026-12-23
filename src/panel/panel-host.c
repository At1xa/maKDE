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
#include "server-settings.h"
#include "dock-items.h"
#include "dock-recent.h"
#include "dock-session.h"
#include "fade-sources.h"
#include "global-menu-widget.h"
#include "space-state.h"
#include "host-state.h"
#include "icon-highlight.h"
#include "icon-task-manager.h"
#include "minimize-targets.h"
#include "panel-host.h"
#include "panel-popup.h"
#include "preview.h"
#include "ready.h"
#include "source-layout.h"
#include "status-discovery.h"
#include "status-launch.h"
#include "view-util.h"
#include "tray-applets.h"
#include "tray-grid.h"
#include "tray-highlight.h"
#include "tray-item-view.h"
#include "tray-layout.h"
#include "window-events.h"
#include "window-query.h"
#include "panel-host-internal.h"

struct _malloc_zone_t;
extern size_t malloc_zone_pressure_relief(struct _malloc_zone_t *, size_t);

extern id objc_storeWeak(id *location, id val);
extern double CACurrentMediaTime(void);
extern id NSStringFromRect(CGRect rect);
extern id NSApp, NSGenericException, NSRunLoopCommonModes,
	NSKeyValueChangeNewKey, NSKeyValueChangeOldKey,
	NSWindowDidChangeOcclusionStateNotification,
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

ptrdiff_t mkd_panel_host_offset;
static char global_menu_key;
static const struct mkd_panel_popup_ops host_popup_ops;
static void host_on_note(id, int, id);
static void host_display_reconfig_cb(CGDirectDisplayID,
                                     CGDisplayChangeSummaryFlags, void *);

static const uint16_t host_slot_offs[] = {
	offsetof(HS, root),           offsetof(HS, configuration),
	offsetof(HS, model),          offsetof(HS, windows),
	offsetof(HS, screens),        offsetof(HS, space_topology),
	offsetof(HS, tray_layout),    offsetof(HS, current_panels),
	offsetof(HS, status_pending), offsetof(HS, observers),
	offsetof(HS, space_coverage), offsetof(HS, tray_surfaces),
	offsetof(HS, menu_surfaces),  offsetof(HS, banner_slots),
	offsetof(HS, tray_pixels),    offsetof(HS, owner_exits),
	offsetof(HS, status_rebinds), offsetof(HS, unoccluded_windows),
	offsetof(HS, fade_sources),   offsetof(HS, source_layouts),
	offsetof(HS, elig_cache),     offsetof(HS, last_fade_data)
};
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

static void
host_parse_config(HS *s)
{
	id cfg = s->configuration, dtp, st, gm, tm, v;
	struct host_config *c = &s->config;

	c->panel = mkd_surface_config(cfg);
	c->bottom = c->panel.location == MKD_PANEL_LOCATION_BOTTOM;
	c->integrated = mkd_flag(mkd_get(cfg, "integrated")) != 0;
	c->has_floatingness = mkd_get(cfg, "floatingness") != nil;
	c->coverage_needed = mkd_coverage_needed((CFDictionaryRef)cfg) != 0;
	dtp = mkd_get(cfg, "dockTilePlugins");
	mkd_dock_plugins_set_enabled(!dtp || mkd_flag(dtp));
	st = mkd_get(cfg, "systemTray");
	if (!mkd_kind(st, "NSDictionary"))
		st = nil;
	v = st ? mkd_get(st, "enabled") : nil;
	c->tray_enabled = !v || mkd_flag(v) != 0;
	v = st ? mkd_get(st, "iconSpacing") : nil;
	c->tray_spacing =
		mkd_kind(v, "NSNumber") ? mkd_int(v) : TRAY_ICON_SPACING;
	c->tray_scale = st && mkd_flag(mkd_get(st, "scaleIconsToFit")) != 0;
	c->tray_reverse = st && mkd_flag(mkd_get(st, "reverseIconOrder")) != 0;
	c->tray_show_all = st && mkd_flag(mkd_get(st, "showAllItems")) != 0;
	gm = mkd_get(cfg, "globalMenu");
	if (!mkd_kind(gm, "NSDictionary"))
		gm = nil;
	v = gm ? mkd_get(gm, "enabled") : nil;
	c->menu_enabled = !v || mkd_flag(v) != 0;
	c->menu_compact = gm && mkd_flag(mkd_get(gm, "compactView")) != 0;
	tm = mkd_get(cfg, "taskManager");
	if (!mkd_kind(tm, "NSDictionary"))
		tm = nil;
	c->tasks_only_desktop =
		tm && mkd_flag(mkd_get(tm, "showOnlyCurrentDesktop")) != 0;
	c->tasks_only_minimized =
		tm && mkd_flag(mkd_get(tm, "showOnlyMinimized")) != 0;
}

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

pid_t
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

void
host_weak_run(MW *w, void (^fn)(id owner))
{
	id owner = mkd_weak_load(w);
	if (!owner)
		return;
	fn(owner);
	CFRelease(owner);
}

void
host_weak_try(MW *w, const char *tag, void (^fn)(id owner))
{
	host_weak_run(w, ^(id owner) {
	  mkd_try_log(tag, ^{
	    fn(owner);
	  });
	});
}

void
host_weak_try_rel(MW *w, const char *tag, void (^fn)(id owner))
{
	host_weak_try(w, tag, fn);
	mkd_weak_release(w);
}
void
host_main_async(MW *weak_ref, const char *tag, void (^fn)(id owner))
{
	MW *w = mkd_weak_retain(weak_ref);
	dispatch_async(dispatch_get_main_queue(), ^{
	  host_weak_try_rel(w, tag, fn);
	});
}
void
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
int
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
void
host_compact_memory_now(void)
{
	int st = 0;

	mkd_dock_items_trim_caches();
	mkd_icon_task_manager_trim_caches();
	mkd_panel_preview_trim_caches();
	mkd_tray_applets_trim_caches();
	mkd_tray_item_view_trim_caches();
	mkd_global_menu_widget_trim_caches();
	mkd_panel_cache_clear();
	vm_purgable_control(mach_task_self(), 0, VM_PURGABLE_PURGE_ALL, &st);
	malloc_zone_pressure_relief(NULL, 0);
}
void
host_compact_memory(id self, int64_t delay_ms)
{
	HS *s = host_state(self);
	arm_timer(&s->compact_source, s->weak_self, "compactMemory",
	          delay_ms * NSEC_PER_MSEC, 50 * NSEC_PER_MSEC, ^(id o) {
		    mkd_cancel_source(&host_state(o)->compact_source);
		    host_compact_memory_now();
		  });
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
void
host_start_watching_apps(id self)
{
	HS *s = host_state(self);

	if (!s->owns_session_endpoint || s->watching_apps)
		return;
	MSG4(void, mkd_ws(), "addObserver:forKeyPath:options:context:", id,
	     self, id, STR("runningApplications"), unsigned long,
	     KVO_NEW | KVO_OLD, void *, NULL);
	s->watching_apps = YES;
}
void
host_stop_watching_apps(id self)
{
	HS *s = host_state(self);

	if (!s->watching_apps)
		return;
	MV2(mkd_ws(), "removeObserver:forKeyPath:", id, self, id,
	    STR("runningApplications"));
	s->watching_apps = NO;
}
static void
host_stop_handles(id self, BOOL post_layouts)
{
	HS *s = host_state(self);
	id vals = s->owner_exits ? MID(s->owner_exits, "allValues") : nil;
	unsigned long i, n = mkd_count(vals);
	host_stop_dock_session(s);
	host_stop_watching_apps(self);
	mkd_status_probe_cancel_all();
	if (s->watching_applets) {
		tray_applets_unwatch();
		s->watching_applets = NO;
	}
	s->applets_paused = NO;
	s->sleep_mask = 0;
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
	mkd_cancel_source(&s->wake_coalesce_source);
	mkd_cancel_source(&s->post_ready_source);
	s->measure_throttle_pending = NO;
	s->floating_link_ticked = NO;
	s->floating_settle_armed = NO;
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
host_dealloc(id self, SEL cmd)
{
	HS *s = host_state(self);
	size_t i;
	mkd_panel_popup_teardown(&host_state(self)->popup);
	if (s->weak_self) {
		host_bootstrap_dealloc_weak(s->weak_self);
		objc_storeWeak(&s->weak_self->target, nil);
		dispatch_async_f(dispatch_get_main_queue(), s->weak_self,
		                 weak_release_async);
		s->weak_self = NULL;
	}
	clear_link(&s->floating_display_link);
	host_cancel_status_startup_watch(self);
	clear_observers(s);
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
		offsetof(HS, menu_surfaces),  offsetof(HS, banner_slots),
		offsetof(HS, elig_cache)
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
	MV1(s->model, "setShowOnlyCurrentDesktop:", BOOL,
	    s->config.tasks_only_desktop);
	MV1(s->model, "setShowOnlyMinimized:", BOOL,
	    s->config.tasks_only_minimized);
	assign_owned(&s->windows, MC("NSMutableArray", "new"));
	s->background = mkd_panel_bg_new();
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
	tray_highlight_key;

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
		if (!mkd_define_runtime_class(
			    &tray_highlight_box_type, "NSObject",
			    "MKDTrayHighlightBox_",
			    sizeof(struct tray_highlight_box), methods, 1) ||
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

id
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

id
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
void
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

void
host_foreach_rv(HS *s, void (^fn)(id v))
{
	unsigned long i, n = mkd_count(s->windows);
	for (i = 0; i < n; i++)
		host_foreach_win_rv(mkd_at(s->windows, i), fn);
}

id
host_ensure_global_menu_in(id self, id window)
{
	HS *s = host_state(self);
	MW *w = s->weak_self;
	id fb = host_global_menu_in(window), comp, fg, ln;
	if (fb || !window || !(comp = host_composition_in(window)))
		return fb;
	fb = MSG1(id, MID((id)mkd_global_menu_widget_class(), "alloc"),
	          "initWithFrame:", CGRect, mkd_bounds(comp));
	mkd_view_enable_layer(fb);
	mkd_setassoc(window, &global_menu_key, fb);
	MV1(fb, "setFont:", id, mkd_surface_font(s->configuration));
	MV1(fb, "setCompactView:", BOOL, s->config.menu_compact);
	fg = host_text_color(s);
	MV1(fb, "setForeground:", id, fg);
	MV1(fb, "setHighlightedText:", id, mkd_applet_hover_foreground(fg));
	ln = mkd_assoc(window, &global_menu_left_key);
	MV1(fb, "setContentLeft:", CGFloat, (ln ? mkd_double(ln) : 0.0));
	host_bind_popup_prepare(fb, w, MKD_PS_MENU);
	MV1(fb, "setStatusCommand:", BOOL(^)(id, const char *, id),
	    ^BOOL(id port, const char *verb, id argument) {
	      __block BOOL ok = NO;
	      host_weak_run(w, ^(id owner) {
		ok = host_send_status_command(owner, port, verb, argument);
	      });
	      return ok;
	    });
	MV1(comp, "addSubview:", id, fb);
	CFRelease(fb);
	return fb;
}
id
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
void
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
id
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

static void
host_refresh_mat(id w)
{
	mkd_panel_material_refresh(MID(w, "contentView"));
}
BOOL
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
void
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

void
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

void
host_layout_primary_content(id self, id window, id view, CGRect cbounds,
                            uint32_t display, uint32_t d0, pid_t owner,
                            double *content_time, double *remote_time)
{
	HS *s = host_state(self);
	id ta, fb;
	double t0 = content_time ? host_now() : 0.0, menu_end = 0.0,
	       tray_w = 0.0, budget = HUGE_VAL;

	if ((ta = MID(view, "iconTaskManager"))) {
		MV1(ta, "setActivePID:", id, mkd_integer(owner));
		MV1(ta, "setTopEdge:", BOOL, (!s->config.bottom));
	}
	fb = host_global_menu_in(window);
	if (!s->config.menu_enabled) {
		menu_end = 0.0;
	} else if (s->config.menu_compact) {
		menu_end = fb ? MD(fb, "menuEnd") : 0.0;
	} else if (!mkd_host_menu_end_get(&s->host_state, owner, &menu_end) ||
	           menu_end <= 0.0) {
		menu_end = fb ? MD(fb, "menuEnd") : 0.0;
	}
	MV1(view, "setMenuEnd:", CGFloat, menu_end);
	if (display == d0) {
		budget = MD(view, "trayBudget");
		host_tray_layout_for(self, budget);
		tray_w = s->tray_width;
	} else {
		tray_w = 0.0;
	}
	MV1(view, "setStatusWidth:", CGFloat, tray_w);
	MV(view, "layoutSubtreeIfNeeded");
	if (content_time)
		*content_time += host_now() - t0;
	if (remote_time)
		t0 = host_now();
	host_layout_remote_menu(self, window, owner);
	if (display == d0) {
		double budget2 = MD(view, "trayBudget");

		if (fabs(budget2 - budget) >= 0.5) {
			host_tray_layout_for(self, budget2);
			MV1(view, "setStatusWidth:", CGFloat, s->tray_width);
			MV(view, "layoutSubtreeIfNeeded");
		}
	}
	host_layout_remote_tray(self, window);
	if (remote_time)
		*remote_time += host_now() - t0;
	host_frame_global_menu(s, window, view, cbounds, display, d0);
}

static void
host_display_reconfig_cb(CGDirectDisplayID display,
                         CGDisplayChangeSummaryFlags flags, void *ctx)
{
	if ((void)display, !(flags & kCGDisplayBeginConfigurationFlag))
		host_main_async(ctx, "displayReconfig", ^(id owner) {
		  HS *os = host_state(owner);
		  if (os->running && !os->sleep_mask) {
			  mkd_panel_popup_dismiss(&os->popup);
			  host_schedule_build_windows(owner);
		  }
		});
}
static void
host_sync_current_panels(id self, pid_t front, pid_t finder)
{
	HS *s = host_state(self);
	struct mkd_space_active act;
	id cur = MC("NSMutableIndexSet", "new");
	size_t i;
	ensure_panel_reveals(s, s->space_target_count);
	mkd_space_active_init(&act, s->space_topology, s->space_targets,
	                      s->space_target_count);
	for (i = 0; i < s->space_target_count; i++) {
		BOOL active =
			mkd_space_target_active(&s->space_targets[i], &act);
		double rv = host_effective_reveal(s, i, active, 1);
		char key[48];
		if (active)
			MV1(cur, "addIndex:", unsigned long, i);
		set_reveal(s, i, rv);
		mkd_space_key(&s->space_targets[i], key);
		mkd_space_select_owner(&s->space_state, key,
		                       active ? front : finder);
	}
	assign_owned(&s->current_panels, cur);
}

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
	host_bootstrap_send_transport();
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
			host_apply_window_reveal(self, i, w, t, &act, active,
			                         rv, rv, NO, NULL, NULL, NULL);
			want_mat = active && rv > 0.0 && mkd_visible(w);
		} else if (refresh_non_fs && active) {
			BOOL was_vis = mkd_visible(w);
			host_apply_window_reveal(self, i, w, t, &act, YES, 1.0,
			                         1.0, NO, NULL, NULL, NULL);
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
host_build_windows_with(id self, BOOL active_only, BOOL refresh_topo,
                        SPT *pre_targets, size_t pre_ntargets,
                        BOOL sched_measure)
{
	HS *s = host_state(self);
	size_t ntargets = 0, i;
	SPT *targets;
	id previous, expanded, live_spaces;
	double *poses;
	BOOL deferred = NO, any_new = NO;
	if (!s->running) {
		free(pre_targets);
		return;
	}
	s->move_measure = s->last_layouts_valid = s->cov_mask_valid = NO;
	mkd_assign(&s->tray_layout, nil);
	if (refresh_topo || !s->space_topology)
		mkd_assign(&s->space_topology, mkd_native_managed_displays());
	mkd_space_reveals_reset(&s->space_state);
	if (pre_targets) {
		targets = pre_targets;
		ntargets = pre_ntargets;
	} else if (!(targets = mkd_space_copy_targets(s->space_topology,
	                                              &ntargets, active_only,
	                                              &deferred))) {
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
	host_bootstrap_wait_pa();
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
	host_publish_fade_windows(self);
	s->appearance_switch = YES;
	if (sched_measure && (!s->owns_session_endpoint || !active_only))
		host_schedule_measure(self);
}

void
host_build_windows_impl(id self, BOOL active_only, BOOL refresh_topo)
{
	host_build_windows_with(self, active_only, refresh_topo, NULL, 0, YES);
}

static id
host_current_desktop(id self)
{
	HS *s = host_state(self);
	return desktop_key_in(s->space_targets, s->space_target_count,
	                      s->space_topology);
}

BOOL
host_prefers_floating_applets(id self, id window)
{
	HS *s = host_state(self);
	SPT t = space_target(window);
	char key[48];
	mkd_space_key(&t, key);
	return !t.fullscreen && !mkd_docking_saved(&s->docking, key) &&
	       host_popup_cfg(s, &t).floating;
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
void
host_layout_panels_impl(id self, double now, BOOL anim_only,
                        const double *pre_poses)
{
	static int profile_panel = -1;
	HS *s = host_state(self);
	struct mkd_space_active act;
	double started = now, display_time = 0, content_time = 0,
	       remote_time = 0;
	const double *poses =
		pre_poses ? pre_poses :
			    host_poses_into(self, started, &s->anim_poses,
			                    &s->anim_poses_cap);
	double current = mkd_panel_bg_floatingness(), bg_end, commit_start;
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
				host_layout_panels_impl(self, host_now(), NO,
				                        NULL);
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
			id window = mkd_at(s->windows, i), comp, view;
			SPT target = s->space_targets[i];
			double reveal, t0;
			CGRect body, cbounds;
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
			if (anim_only && !comp_changed)
				continue;
			if (anim_only) {
				CGRect bf = mkd_panel_bg_base_frame(
					s->background, i);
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
					target.display, d0, owner,
					&content_time, &remote_time);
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
			    (!anim_only || comp_changed))
				host_frame_global_menu(s, window, view,
				                       cbounds, target.display,
				                       d0);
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
	if (!animating && !active_only)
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
	host_layout_panels_impl(self, host_now(), NO, NULL);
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

void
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
		host_build_windows_with(self, NO, YES, NULL, 0, NO);
		mkd_update_invalidate(&s->updates);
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
		host_sync_current_panels(self, front, host_finder_pid(s));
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

void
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
			host_send_status_command(self, tp, "remote-close",
			                         STR(""));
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

void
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

void
host_schedule_reveal_measure(id self)
{
	host_state(self)->move_measure = NO;
	host_schedule_update(self, MKD_UPDATE_MEASURE, NO, ^(id o) {
	  host_measure(o, NULL);
	});
}

void
host_schedule_measure(id self)
{
	mkd_update_invalidate(&host_state(self)->updates);
	host_schedule_reveal_measure(self);
}

void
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

void
host_schedule_frame_refresh(id self)
{
	host_schedule_frame_refresh_cov(self, YES);
}

void
host_schedule_build_windows(id self)
{
	host_state(self)->windows_dirty = YES;
	host_schedule_frame_refresh(self);
}

static void
host_observe_kvo(id self, SEL cmd, id key, id object, id change, void *context)
{
	struct objc_super super = { self, (Class)CLS("NSObject") };
	if (object == mkd_ws() && mkd_eqs(key, "runningApplications"))
		return (void)mkd_try_log("KVO runningApplications", ^{
		  id added = dget(change, NSKeyValueChangeNewKey);
		  id removed = dget(change, NSKeyValueChangeOldKey);
		  unsigned long i, n;

		  if (mkd_kind(removed, "NSArray")) {
			  for (i = 0, n = mkd_count(removed); i < n; i++) {
				  pid_t pid = apppid(mkd_at(removed, i));
				  if (pid > 0)
					  mkd_status_probe_cancel(pid);
			  }
		  }
		  if (!mkd_kind(added, "NSArray") ||
		      host_state(self)->sleep_mask)
			  return;
		  for (i = 0, n = mkd_count(added); i < n; i++) {
			  id app = mkd_at(added, i);

			  if (!host_state(self)->dock_pid)
				  host_repair_dock(self, app);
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
		if (s->lazy_desktop_pending) {
			free(wanted);
			host_build_windows_impl(self, YES, NO);
		} else {
			host_build_windows_with(self, NO, NO, wanted, nwanted,
			                        YES);
		}
	} else {
		if (bot) {
			pause_link(s->bottom_reveal_link);
			s->bottom_reveal_motion = (PM){ 0, 0, 0 };
		}
		free(wanted);
		host_adopt_desktop(self, NULL, host_current_desktop(self));
		host_publish_fade_windows(self);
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
	id bid = app ? MID(app, "bundleIdentifier") : nil;
	long pol = app ? ML(app, "activationPolicy") : -1;
	if (!s->finder_pid_valid || !s->finder_pid ||
	    (bid && mkd_eqs(bid, "com.apple.finder")))
		s->finder_pid_valid = NO;
	if (!s->dock_pid || !s->overview.observer ||
	    (bid && mkd_eqs(bid, "com.apple.dock"))) {
		mkd_overview_refresh(&s->overview, 0);
		host_repair_dock(self, app);
	}
	if (pol != POLICY_ACCESSORY && pol != POLICY_PROHIBITED)
		host_probe_status(self, app, NO);
	if (pol == 0 || !app)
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

enum host_note_kind {
	HOST_NOTE_OCCLUSION = 0,
	HOST_NOTE_APP_ACTIVATE = 5,
	HOST_NOTE_APP_VISIBILITY = 6,
	HOST_NOTE_ACTIVE_SPACE = 7,
	HOST_NOTE_APP_LAUNCH = 8,
	HOST_NOTE_APP_TERMINATE = 9,
	HOST_NOTE_WAKE_SYS = 10,
	HOST_NOTE_SCREENS = 11,
	HOST_NOTE_SLEEP_SYS = 13,
	HOST_NOTE_SLEEP_SCR = 14,
	HOST_NOTE_SLEEP_SESS = 15,
	HOST_NOTE_SLEEP_LOCK = 16,
	HOST_NOTE_WAKE_SCR = 17,
	HOST_NOTE_WAKE_SESS = 18,
	HOST_NOTE_WAKE_LOCK = 19
};

static void
host_on_note(id o, int kind, id n)
{
	HS *os = host_state(o);
	id obj = MID(n, "object"),
	   app = dget(MID(n, "userInfo"), NSWorkspaceApplicationKey);
	if (kind == HOST_NOTE_APP_ACTIVATE) {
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
		if (os->running && !os->sleep_mask && mkd_kind(obj, "NSPanel") &&
		    IDX_OF(os->windows, obj) != (unsigned long)LONG_MAX)
			host_update_occlusion(o, obj);
		break;
	case HOST_NOTE_APP_ACTIVATE:
	case HOST_NOTE_APP_VISIBILITY:
		if (os->sleep_mask)
			break;
		os->front_dirty = YES;
		host_schedule_frame_refresh_cov(
			o, kind == HOST_NOTE_APP_VISIBILITY);
		break;
	case HOST_NOTE_ACTIVE_SPACE:
		if (os->sleep_mask)
			break;
		host_handle_active_space_changed(o);
		if (os->post_ready_done)
			host_compact_memory(o, 5000);
		break;
	case HOST_NOTE_APP_LAUNCH:
		if (os->sleep_mask)
			break;
		host_handle_app_launched(o, app);
		break;
	case HOST_NOTE_APP_TERMINATE: {
		long pol = app ? ML(app, "activationPolicy") : -1;
		BOOL rel = host_owner_exited(o, apppid(app));
		if (!os->sleep_mask && (rel || pol == 0)) {
			if (!rel)
				host_schedule_frame_refresh(o);
			if (os->post_ready_done)
				host_compact_memory(o, 5000);
		}
		break;
	}
	case HOST_NOTE_SLEEP_SYS:
		host_sleep_change(o, HOST_SLEEP_SYSTEM, YES);
		break;
	case HOST_NOTE_SLEEP_SCR:
		host_sleep_change(o, HOST_SLEEP_SCREEN, YES);
		break;
	case HOST_NOTE_SLEEP_SESS:
		host_sleep_change(o, HOST_SLEEP_SESSION, YES);
		break;
	case HOST_NOTE_SLEEP_LOCK:
		host_sleep_change(o, HOST_SLEEP_LOCK, YES);
		break;
	case HOST_NOTE_WAKE_SYS:
		host_sleep_change(o, HOST_SLEEP_SYSTEM, NO);
		break;
	case HOST_NOTE_WAKE_SCR:
		host_sleep_change(o, HOST_SLEEP_SCREEN, NO);
		break;
	case HOST_NOTE_WAKE_SESS:
		host_sleep_change(o, HOST_SLEEP_SESSION, NO);
		break;
	case HOST_NOTE_WAKE_LOCK:
		host_sleep_change(o, HOST_SLEEP_LOCK, NO);
		break;
	default:
		if (os->sleep_mask)
			break;
		mkd_panel_popup_dismiss(&os->popup);
		host_schedule_build_windows(o);
		if (os->post_ready_done)
			host_compact_memory(o, 5000);
		break;
	}
}
void
host_start(id self)
{
	HS *s = host_state(self);
	MW *w = s->weak_self;
	id centers[3] = { mkd_nc(), mkd_dnc(), mkd_ws_nc() };
	struct {
		int ctr;
		id name;
		int kind;
	} obs[] = {
		{ 0, NSWindowDidChangeOcclusionStateNotification,
		  HOST_NOTE_OCCLUSION },
		{ 2, NSWorkspaceDidActivateApplicationNotification,
		  HOST_NOTE_APP_ACTIVATE },
		{ 2, NSWorkspaceDidHideApplicationNotification,
		  HOST_NOTE_APP_VISIBILITY },
		{ 2, NSWorkspaceDidUnhideApplicationNotification,
		  HOST_NOTE_APP_VISIBILITY },
		{ 2, NSWorkspaceActiveSpaceDidChangeNotification,
		  HOST_NOTE_ACTIVE_SPACE },
		{ 2, NSWorkspaceDidLaunchApplicationNotification,
		  HOST_NOTE_APP_LAUNCH },
		{ 2, NSWorkspaceDidTerminateApplicationNotification,
		  HOST_NOTE_APP_TERMINATE },
		{ 2, NSWorkspaceWillSleepNotification, HOST_NOTE_SLEEP_SYS },
		{ 2, NSWorkspaceScreensDidSleepNotification,
		  HOST_NOTE_SLEEP_SCR },
		{ 2, NSWorkspaceSessionDidResignActiveNotification,
		  HOST_NOTE_SLEEP_SESS },
		{ 1, STR("com.apple.screenIsLocked"), HOST_NOTE_SLEEP_LOCK },
		{ 2, NSWorkspaceDidWakeNotification, HOST_NOTE_WAKE_SYS },
		{ 2, NSWorkspaceScreensDidWakeNotification,
		  HOST_NOTE_WAKE_SCR },
		{ 2, NSWorkspaceSessionDidBecomeActiveNotification,
		  HOST_NOTE_WAKE_SESS },
		{ 1, STR("com.apple.screenIsUnlocked"), HOST_NOTE_WAKE_LOCK },
		{ 0, NSApplicationDidChangeScreenParametersNotification,
		  HOST_NOTE_SCREENS },
	};
	size_t oi;
	host_bootstrap_adopt_start(self);
	milestone("start");
	s->running = YES;
	host_start_watching_apps(self);
	host_repair_dock(self, nil);
	milestone("Dock session");
	host_bootstrap_adopt_notice(self);
	if (host_can_attach_status(s))
		host_main_async(w, "statusStartup", ^(id owner) {
		  host_status_items_changed(owner);
		});
	milestone("visibility");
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
	    if (os->sleep_mask)
		    return;
	    if (active) {
		    mkd_cancel_source(&os->reveal_settle_source);
		    mkd_panel_popup_dismiss(&os->popup);
		    host_cancel_menus(os);
	    } else {
		    unsigned long i, n = mkd_count(os->windows);
		    for (i = 0; i < n; i++)
			    host_refresh_mat(mkd_at(os->windows, i));
	    }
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
	host_bootstrap_adopt_events(self);
	mkd_panel_ready();
	host_schedule_post_ready(self);
}
void
host_stop(id self)
{
	HS *s = host_state(self);
	id colls[] = { s->status_pending, s->status_rebinds,
	               s->tray_pixels,    s->tray_surfaces,
	               s->menu_surfaces,  s->banner_slots,
	               s->windows,        s->unoccluded_windows,
	               s->elig_cache };
	size_t i;
	host_clear_links(s);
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
	s->keyboard_active = NO;
	s->menu_agent_pid = 0;
	s->tray_pixel_port = MACH_PORT_NULL;
	host_stop_handles(self, YES);
	host_bootstrap_stop(self);
	s->docked = NO;
	reset_floating_motion(s);
	mkd_update_cancel(&s->updates);
	s->generation++;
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
	mkd_dock_items_set_paused(s->model, 0);
	mkd_assign(&s->space_coverage, nil);
	mkd_assign(&s->last_fade_data, nil);
	host_publish_fade_windows(self);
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
		                  LEN(methods), &mkd_panel_host_offset);
	});
	return cls;
}
