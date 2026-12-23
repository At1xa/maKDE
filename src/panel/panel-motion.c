/* Floating motion, display links, fullscreen/bottom reveal and wake. */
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

extern double CACurrentMediaTime(void);
extern id NSRunLoopCommonModes;
static void host_watch_running_apps(HS *s);

void
set_reveal(HS *s, size_t i, double v)
{
	if (s->panel_reveals && i < s->panel_reveal_count)
		s->panel_reveals[i] = v;
}

void
clear_link(id *slot)
{
	if (*slot) {
		MV(*slot, "invalidate");
		mkd_assign(slot, nil);
	}
}

void
pause_link(id link)
{
	if (link)
		MV1(link, "setPaused:", BOOL, YES);
}

void
host_clear_links(HS *s)
{
	clear_link(&s->floating_display_link);
	clear_link(&s->bottom_reveal_link);
	mkd_cancel_source(&s->floating_settle_source);
	s->floating_link_ticked = NO;
	s->bottom_reveal_motion = (PM){ 0, 0, 0 };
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

double
host_now(void)
{
	double (*fn)(void) = __atomic_load_n(&host_clock_fn, __ATOMIC_ACQUIRE);

	return fn ? fn() : CACurrentMediaTime();
}

BOOL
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
void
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

/* Poses match to the micro-unit, and agree on which panels are raised. */
BOOL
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

void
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

void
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
	s->floating_settle_armed = NO;
}

BOOL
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
	if (!s->running || s->sleep_mask)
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
void
host_sync_moves(HS *s, BOOL refresh)
{
	MW *w = s->weak_self;
	if (!s->running || s->sleep_mask || !host_needs_moves(s)) {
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

void
reset_floating_motion(HS *s)
{
	double base = host_cfg_floating(s) ? 1.0 : 0.0;
	s->floating_animation = (PM){ base, base, 0 },
	mkd_panel_bg_set_floatingness(base);
}

double *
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
BOOL
host_poses_current(id self, double now)
{
	HS *s = host_state(self);
	double *poses =
		host_poses_into(self, now, &s->anim_poses, &s->anim_poses_cap);
	return host_poses_presented(s, poses, s->space_target_count);
}
double *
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

double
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

void
host_apply_window_reveal(id self, size_t idx, id win, SPT t,
                         const struct mkd_space_active *act, BOOL active,
                         double rv, double pos_rv, BOOL check_vis_change,
                         BOOL *pos_changed, BOOL *promoted, BOOL *vis_changed)
{
	HS *s = host_state(self);
	BOOL want = isfinite(rv) && rv > 0.0 && active;

	set_reveal(s, idx, rv);
	if (host_position_reveal_window(self, idx, win, t, pos_rv) &&
	    pos_changed)
		*pos_changed = YES;
	if (want && host_needs_primary_promotion(self, act)) {
		host_promote_primary_views(self, act);
		if (promoted)
			*promoted = YES;
	}
	if ((!check_vis_change || want != (mkd_visible(win) != 0)) &&
	    host_set_vis(self, win, &t, active, rv) && vis_changed)
		*vis_changed = YES;
}

void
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
void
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
void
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
void
host_update_popup_edge(id self, id window, SPT target,
                       struct mkd_surface surface, double reveal)
{
	host_update_popup_edge_rect(self, window, target, surface.frame,
	                            surface.thickness, reveal);
}
BOOL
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

static void
host_animate_panel(id self)
{
	HS *s = host_state(self);
	double started, prev, next, el, *poses;
	BOOL active;
	if (!s->running || mkd_overview_active(&s->overview))
		return;
	started = host_now();
	prev = mkd_panel_bg_floatingness();
	next = mkd_panel_motion_value(s->floating_animation, started);
	active = mkd_panel_motion_active(s->floating_animation, started) != 0;
	mkd_panel_bg_set_floatingness(next);
	poses = host_poses_into(self, started, &s->anim_poses,
	                        &s->anim_poses_cap);
	if (fabs(next - prev) > 1e-6 ||
	    (!active && s->input_regions_deferred) ||
	    !host_poses_presented(s, poses, s->space_target_count)) {
		host_layout_panels_impl(self, started, active, poses);
		s->animation_frames++;
		if ((el = host_now() - started) > s->animation_max)
			s->animation_max = el;
	}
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

void
host_schedule_floating_frame(id self)
{
	HS *s = host_state(self);
	double now = host_now();
	BOOL active = mkd_panel_motion_active(s->floating_animation, now) != 0;
	BOOL stale = !active && s->poses_presented && s->space_target_count &&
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
		if (active && s->floating_display_link &&
		    s->floating_settle_source && s->floating_settle_armed &&
		    s->floating_settle_ticked == s->floating_link_ticked &&
		    s->floating_settle_started ==
		            s->floating_animation.started)
			return;
		if (!s->floating_display_link)
			ns = 16 * NSEC_PER_MSEC;
		if (arm_timer(&s->floating_settle_source, s->weak_self,
		              "floatingSettle", ns, 8 * NSEC_PER_MSEC,
		              ^(id o) {
				mkd_panel_host_fire_floating_watchdog(o);
			      })) {
			s->floating_settle_armed = YES;
			s->floating_settle_ticked = s->floating_link_ticked;
			s->floating_settle_started =
				s->floating_animation.started;
		}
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
void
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
void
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
void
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
		BOOL on_space, pos_ch = NO, prom = NO, vis_ch = NO;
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
		if (!bot && amount > 0.0 && amount < 1.0)
			partial_fs = YES;
		host_apply_window_reveal(self, i, win, target, &act, on_space,
		                         amount, amount, YES, &pos_ch, &prom,
		                         &vis_ch);
		if (pos_ch) {
			changed = YES;
			s->input_regions_deferred = YES;
		}
		if (prom)
			changed = YES;
		if (vis_ch)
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
			struct mkd_space_active tact;
			for (j = 0; space && !found && j < nt; j++)
				found = tg[j].space == space ||
				        tg[j].parent == space;
			same_c = same_t = nt == s->space_target_count &&
			                  mkd_space_targets_equal(
						  tg, nt, s->space_targets,
						  s->space_target_count);
			if (!space && same_c)
				mkd_space_active_init(&tact, topo, tg, nt);
			for (j = 0; !space && same_c && j < nt; j++)
				if ((s->current_panels &&
				     MSG1(BOOL, s->current_panels,
				          "containsIndex:", unsigned long,
				          j)) !=
				    (mkd_space_target_active(&tg[j], &tact) !=
				     0))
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
		BOOL on_space, pos_ch = NO;
		if (!target.screen || !target.fullscreen ||
		    !MSG1(BOOL, s->current_panels,
		          "containsIndex:", unsigned long, i))
			continue;
		win = mkd_at(s->windows, i);
		on_space = mkd_space_target_active(&target, &act);
		host_apply_window_reveal(self, i, win, target, &act, on_space,
		                         show_reveal, amount, NO, &pos_ch,
		                         &vis_changed, &vis_changed);
		if (pos_ch)
			s->input_regions_deferred = YES;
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
	BOOL found = NO, any_hit = NO, any_keep = NO;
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
		double min_y;
		if (!target.screen || !target.fullscreen ||
		    !MSG1(BOOL, s->current_panels,
		          "containsIndex:", unsigned long, i))
			continue;
		found = YES;
		sf = mkd_frame(target.screen);
		min_y = CGRectGetMinY(sf);
		in_x = pt.x >= CGRectGetMinX(sf) && pt.x <= CGRectGetMaxX(sf);
		if (in_x && pt.y >= min_y - 2.0) {
			if (pt.y <= min_y + 2.0)
				any_hit = YES;
			if (pt.y <= min_y +
			                    fmin(s->config.panel.thickness,
			                         sf.size.height) +
			                    16.0)
				any_keep = YES;
		}
	}
	if (any_hit)
		want = 1;
	else if (want && !buttons && !any_keep)
		want = 0;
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
void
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
static BOOL
all_displays_asleep(void)
{
	CGDirectDisplayID ids[16];
	uint32_t i, n = 0;

	if (CGGetOnlineDisplayList(16, ids, &n) != kCGErrorSuccess || !n)
		return NO;
	for (i = 0; i < n; i++)
		if (!CGDisplayIsAsleep(ids[i]))
			return NO;
	return YES;
}

static void
host_reset_transient(HS *s)
{
	mkd_panel_popup_dismiss(&s->popup);
	host_clear_links(s);
	disarm_measure_throttle(s);
	mkd_cancel_source(&s->reveal_settle_source);
	mkd_cancel_source(&s->compact_source);
	mkd_cancel_source(&s->wake_resync_source);
	mkd_cancel_source(&s->wake_coalesce_source);
	mkd_update_cancel(&s->updates);
	s->measure_last_time = 0.0;
	if (mkd_panel_motion_active(s->floating_animation, host_now())) {
		mkd_panel_motion_settle(&s->floating_animation, s->docked);
		mkd_panel_bg_set_floatingness(s->floating_animation.target);
		s->poses_presented = NO;
	}
}

void
host_handle_sleep(id self)
{
	HS *s = host_state(self);
	if (!s->running)
		return;
	host_reset_transient(s);
	host_stop_watching_apps(self);
	mkd_status_probe_cancel_all();
	STOP_PTR(mkd_status_notice_stop, s->status_registrations);
	mkd_overview_pause(&s->overview);
	mkd_dock_items_set_paused(s->model, 1);
	STOP_PTR(mkd_window_events_stop, s->window_events);
	STOP_PTR(mkd_window_moves_destroy, s->moves);
	if (s->watching_applets && !s->applets_paused) {
		tray_applets_pause();
		s->applets_paused = YES;
	}
}

void
host_sleep_change(id self, unsigned bit, BOOL asleep)
{
	HS *s = host_state(self);
	unsigned prev;
	if (!s->running)
		return;
	prev = s->sleep_mask;
	if (asleep) {
		s->sleep_mask |= bit;
		host_handle_sleep(self);
		if (!prev)
			host_compact_memory_now();
		return;
	}
	s->sleep_mask &= ~bit;
	if (bit == HOST_SLEEP_SYSTEM && (prev & HOST_SLEEP_SYSTEM) &&
	    (s->sleep_mask & HOST_SLEEP_SCREEN) && !all_displays_asleep())
		s->sleep_mask &= ~HOST_SLEEP_SCREEN;
	if (!s->sleep_mask) {
		host_clear_elig(s);
		host_schedule_wake(self);
	}
}

static void
host_handle_wake(id self)
{
	HS *s = host_state(self);
	if (!s->running || s->sleep_mask)
		return;
	host_reset_transient(s);
	s->poses_presented = NO;
	s->bg_ready = NO;
	s->cov_mask_valid = NO;
	s->last_layouts_valid = NO;
	s->appearance_switch = YES;
	mkd_assign(&s->last_fade_data, nil);
	mkd_space_clear_display_cache();
	host_start_watching_apps(self);
	if (s->owns_session_endpoint && !s->status_registrations)
		host_bootstrap_adopt_notice(self);
	mkd_overview_reattach(&s->overview, 0);
	mkd_dock_items_set_paused(s->model, 0);
	host_restart_window_events(self);
	STOP_PTR(mkd_window_moves_destroy, s->moves);
	host_sync_moves(s, YES);
	if (s->applets_paused) {
		s->applets_paused = NO;
		if (s->watching_applets)
			tray_applets_resume();
	} else if (s->post_ready_done && s->dock_ready &&
	           !s->watching_applets) {
		host_watch_applets(self);
	}
	if (!s->dock_pid)
		host_repair_dock(self, nil);
	if (host_can_attach_status(s))
		host_status_items_changed(self);
	s->front_dirty = YES;
	host_schedule_build_windows(self);
	arm_timer(&s->wake_resync_source, s->weak_self, "wakeResync",
	          (int64_t)(1500 * NSEC_PER_MSEC), 100 * NSEC_PER_MSEC,
	          ^(id o) {
		    HS *hs = host_state(o);
		    mkd_cancel_source(&hs->wake_resync_source);
		    if (!hs->running || hs->sleep_mask)
			    return;
		    host_clear_elig(hs);
		    host_sync_moves(hs, YES);
		    host_schedule_measure(o);
		  });
}

void
host_schedule_wake(id self)
{
	HS *s = host_state(self);
	if (!s->running || s->sleep_mask)
		return;
	arm_timer(&s->wake_coalesce_source, s->weak_self, "wakeCoalesce",
	          (int64_t)(50 * NSEC_PER_MSEC), 10 * NSEC_PER_MSEC, ^(id o) {
		    HS *hs = host_state(o);
		    mkd_cancel_source(&hs->wake_coalesce_source);
		    if (!hs->running || hs->sleep_mask)
			    return;
		    host_handle_wake(o);
		    if (hs->post_ready_done)
			    host_compact_memory(o, 5000);
		  });
}

void
host_clear_elig(HS *s)
{
	if (s->elig_cache)
		MV(s->elig_cache, "removeAllObjects");
}

void
host_handle_window_event(MW *w, uint32_t type)
{
	if (!w)
		return;
	host_weak_try(w, "windowEvents", ^(id owner) {
	  HS *os = host_state(owner);
	  if (!os->running || os->sleep_mask)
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
void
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
