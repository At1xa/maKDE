/* Status owners, tray surfaces/pixels, global menu layout and applets. */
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

struct released_frame {
	pid_t owner;
	uint64_t identity;
	uint32_t surface;
};


void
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
void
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

static BOOL
append_placement(id list, id window, CGRect frame, id tray_frame, id scale,
                 id spacing, id popup, id cell, int visible, BOOL applet)
{
	CFDictionaryRef p = mkd_layout_placement(
		(CFTypeRef)window, (CFTypeRef)mkd_rectval(frame),
		(CFTypeRef)tray_frame, (CFTypeRef)scale, (CFTypeRef)spacing,
		(CFTypeRef)popup, (CFTypeRef)cell, visible, applet);
	if (!p)
		return NO;
	mkd_add(list, (id)p);
	CFRelease(p);
	return YES;
}

id
host_surface_port(id map, pid_t pid)
{
	id f = first_obj(dget(map, mkd_integer(pid))),
	   p = f ? mkd_get(f, "port") : nil;
	return mkd_kind(p, "NSString") ? p : nil;
}

void
host_frame_global_menu(HS *s, id window, id view, CGRect cbounds,
                       uint32_t display, uint32_t d0)
{
	id fb = host_global_menu_in(window);
	CGRect ff;
	double limit;

	if (!fb)
		return;
	ff = cbounds;
	limit = CGRectGetMaxX(cbounds);
	if (display == d0 && s->tray_width > 0.0) {
		double left_of_tray =
			MD(view, "trayRight") - s->tray_width - 4.0;
		if (left_of_tray < limit)
			limit = left_of_tray;
	}
	ff.origin.x = MD(view, "menuStart") - MD(fb, "contentLeft");
	ff.size.width = fmax(0.0, limit - ff.origin.x);
	mkd_set_frame_if(fb, ff);
}

void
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
static uint64_t
host_applet_label_sig(void)
{
	static const char *const names[] = { "battery", "keyboard",
	                                     "userswitcher" };
	uint64_t h = UINT64_C(14695981039346656037);
	size_t i;

	for (i = 0; i < LEN(names); i++) {
		const char *ic = NULL, *lb = NULL;
		const unsigned char *p;

		if (tray_applet_state(names[i], &ic, &lb) && lb) {
			for (p = (const unsigned char *)lb; *p; p++)
				h = (h ^ *p) * UINT64_C(1099511628211);
		}
		h = (h ^ 0xffU) * UINT64_C(1099511628211);
	}
	return h;
}

static id
host_sized_surfaces(id surf, int cell_w, int icon_sz)
{
	unsigned long i, n = mkd_count(surf);
	id copy = nil;

	for (i = 0; i < n; i++) {
		id item = mkd_at(surf, i), ap, ic_o, lb_o, mut;
		const char *ap_s, *ic = NULL, *lb = NULL;
		double len, need;

		if (!mkd_kind(item, "NSDictionary"))
			continue;
		ap = mkd_get(item, "applet");
		if (!mkd_kind(ap, "NSString"))
			continue;
		ap_s = mkd_utf8(ap);
		if (tray_applets_monitored(ap_s)) {
			if (!tray_applet_state(ap_s, &ic, &lb))
				continue;
		} else {
			ic_o = mkd_get(item, "icon");
			lb_o = mkd_get(item, "label");
			ic = mkd_kind(ic_o, "NSString") ? mkd_utf8(ic_o) :
			                                  NULL;
			lb = mkd_kind(lb_o, "NSString") ? mkd_utf8(lb_o) :
			                                  NULL;
			if (!ic) {
				const char *slb = NULL;

				tray_applet_state(ap_s, &ic, &slb);
			}
		}
		len = mkd_double(mkd_get(item, "length"));
		if (lb && *lb)
			need = ceil(tray_art_measure_width(ic, lb, cell_w));
		else if (strcmp(ap_s, "controlcenter"))
			need = icon_sz;
		else
			continue;
		if (!isfinite(len) || fabs(need - len) > 0.5) {
			if (!copy) {
				copy = MID(surf, "mutableCopy");
				mkd_ar(copy);
			}
			mut = MID(item, "mutableCopy");
			mkd_put(mut, "length", mkd_number(need));
			MV2(copy,
			    "replaceObjectAtIndex:withObject:", unsigned long,
			    i, id, mut);
			CFRelease(mut);
		}
	}
	return copy ? copy : surf;
}

id
host_tray_layout_for(id self, double max_width)
{
	HS *s = host_state(self);
	SPT target = { 0 };
	struct TrayGridMetrics gm;
	struct MkdTrayLayoutConfig lcfg;
	int thickness;
	id groups, g, surf, fitted, st;
	size_t i;
	unsigned long total_items = 0;

	if (!s->config.tray_enabled) {
		s->tray_width = 0.0;
		s->tray_budget = max_width;
		s->tray_budget_valid = YES;
		s->tray_evicted = NO;
		mkd_assign(&s->tray_layout, MC("NSArray", "array"));
		return s->tray_layout;
	}
	if (s->tray_layout && s->tray_budget_valid) {
		if (!s->tray_evicted &&
		    (!isfinite(max_width) || max_width >= s->tray_width))
			return s->tray_layout;
		if (isfinite(max_width) && isfinite(s->tray_budget) &&
		    fabs(max_width - s->tray_budget) < 0.5)
			return s->tray_layout;
	}
	thickness = host_tray_thickness(
		s, host_current_window(self, &target) ? &target : NULL);
	st = mkd_get(s->configuration, "systemTray");
	if (!mkd_kind(st, "NSDictionary"))
		st = nil;
	lcfg = (struct MkdTrayLayoutConfig){
		.icon_spacing = s->config.tray_spacing,
		.scale_to_fit = s->config.tray_scale != 0,
		.reverse_order = s->config.tray_reverse != 0,
		.show_all = s->config.tray_show_all != 0,
		.hidden_items = st ? mkd_get(st, "hiddenItems") : nil,
		.shown_items = st ? mkd_get(st, "shownItems") : nil
	};
	gm = tray_grid_metrics_cfg(
		thickness, 1,
		(struct TrayGridConfig){ lcfg.icon_spacing,
		                         lcfg.scale_to_fit });
	groups = mkd_arr();
	for (i = 0; i < s->host_state.status_count; i++) {
		id key = mkd_integer(s->host_state.statuses[i].pid);
		surf = dget(s->tray_surfaces, key);
		if (!mkd_count(surf))
			continue;
		g = mkd_dict();
		mkd_put(g, "pid", key);
		mkd_put(g, "surfaces",
		        host_sized_surfaces(surf, gm.cellWidth, gm.iconSize));
		mkd_add(groups, g);
		total_items += mkd_count(surf);
	}
	if (s->running) {
		unsigned long before = mkd_count(groups);
		mkd_tray_add_keyboard(groups, s->keyboard_active);
		if (mkd_count(groups) > before)
			total_items++;
	}
	s->applet_label_sig = host_applet_label_sig();
	fitted = mkd_tray_layout_fit_cfg(groups, thickness, max_width, &lcfg,
	                                 &s->tray_width);
	s->tray_budget = max_width;
	s->tray_budget_valid = YES;
	s->tray_evicted = mkd_count(fitted) < total_items;
	mkd_assign(&s->tray_layout, fitted);
	return s->tray_layout;
}

id
host_tray_layout(id self)
{
	HS *s = host_state(self);

	if (s->tray_layout)
		return s->tray_layout;
	return host_tray_layout_for(
		self, s->tray_budget_valid ? s->tray_budget : HUGE_VAL);
}

double
host_status_total(id self)
{
	host_tray_layout(self);
	return host_state(self)->tray_width;
}

BOOL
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

static void host_attach_status_owners(id, id);
static void host_watch_owner(id, pid_t);
static void host_release_idle_owner(id, pid_t);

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
		host_publish_fade_windows(self);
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
static BOOL
surfaces_topology_changed(id old_s, id new_s)
{
	unsigned long i, n = mkd_count(new_s);

	if (!old_s || mkd_count(old_s) != n)
		return YES;
	for (i = 0; i < n; i++) {
		id a = mkd_at(old_s, i), b = mkd_at(new_s, i);

		if (!mkd_kind(a, "NSDictionary") ||
		    !mkd_kind(b, "NSDictionary") ||
		    !mkd_eq(mkd_get(a, "window"), mkd_get(b, "window")) ||
		    !mkd_eq(mkd_get(a, "port"), mkd_get(b, "port")) ||
		    mkd_flag(mkd_get(a, "raster")) !=
		            mkd_flag(mkd_get(b, "raster")))
			return YES;
	}
	return NO;
}
static unsigned
host_wanted_applets(HS *s)
{
	id vals;
	unsigned long i, n;
	unsigned mask;

	if (!s->config.tray_enabled)
		return 0;
	mask = TRAY_MON_KEYBOARD;
	vals = s->tray_surfaces ? MID(s->tray_surfaces, "allValues") : nil;
	for (i = 0, n = mkd_count(vals); i < n; i++) {
		id surf = mkd_at(vals, i);
		unsigned long j, m = mkd_count(surf);
		for (j = 0; j < m; j++) {
			id item = mkd_at(surf, j), ap;
			if (!mkd_kind(item, "NSDictionary"))
				continue;
			ap = mkd_get(item, "applet");
			if (mkd_kind(ap, "NSString"))
				mask |= tray_applet_mon_bit(mkd_utf8(ap));
		}
	}
	return mask;
}

static void
host_sync_wanted_applets(id self)
{
	HS *s = host_state(self);
	if (s->watching_applets)
		tray_applets_set_wanted(host_wanted_applets(s));
}

static void
host_remote_changed_data(id self, id data, id kind)
{
	HS *s = host_state(self);
	id pid_obj, surfaces, end_obj;
	pid_t pid;
	if (!mkd_kind(data, "NSDictionary"))
		return;
	pid_obj = mkd_get(data, "pid");
	surfaces = mkd_get(data, "surfaces");
	if (!mkd_kind(pid_obj, "NSNumber") || !mkd_kind(surfaces, "NSArray") ||
	    (pid = nsint(pid_obj)) <= 0)
		return;
	if (mkd_eqs(kind, "tray")) {
		id wanted = MC("NSMutableSet", "set"), pkey = mkd_integer(pid),
		   old_surf = dget(s->tray_surfaces, pkey), pixels;
		CFArrayRef retired;
		unsigned long i, n = mkd_count(surfaces);
		BOOL hosted, topo_changed;
		hosted = old_surf != nil ||
		         mkd_status_host_has_pid(s->tray_transport, pid);
		topo_changed = !hosted ||
		               surfaces_topology_changed(old_surf, surfaces);
		dset(s->tray_surfaces, pkey, surfaces);
		host_sync_wanted_applets(self);
		host_watch_owner(self, pid);
		host_refresh_fade(self, s);
		mkd_assign(&s->tray_layout, nil);
		for (i = 0; i < n; i++) {
			id item = mkd_at(surfaces, i), port, win;
			if (!mkd_kind(item, "NSDictionary"))
				continue;
			if (topo_changed &&
			    mkd_kind((port = mkd_get(item, "port")),
			             "NSString"))
				MV1(s->source_layouts, "forgetPort:", id,
				    port);
			if (mkd_flag(mkd_get(item, "raster")) &&
			    (win = mkd_get(item, "window")))
				mkd_add(wanted, win);
		}
		pixels = dget(s->tray_pixels, pkey);
		if ((retired = mkd_retired_set_keys((CFDictionaryRef)pixels,
		                                    (CFSetRef)wanted))) {
			if (CFArrayGetCount(retired) && pixels)
				MV1(pixels, "removeObjectsForKeys:", id,
				    ((id)retired));
			CFRelease(retired);
		}
		if (!hosted && s->owns_session_endpoint)
			host_attach_pid(self, pid);
	} else if (mkd_eqs(kind, "menu") &&
	           mkd_kind((end_obj = mkd_get(data, "end")), "NSNumber"))
		host_apply_menu_end(self, mkd_double(end_obj), pid, surfaces,
		                    YES);
	else
		return;
	host_dirty_measure(self);
}
static void
host_remote_changed(id self, id message, id kind)
{
	host_remote_changed_data(self, mkd_remote_decode(message), kind);
}
void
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
	if (!s->config.menu_enabled)
		selected = nil;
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
				if (MB(titles, "showsOwner")) {
					MV(titles, "clear");
					if (!s->config.menu_enabled ||
					    !mkd_host_menu_end_has(
						    &s->host_state, pid))
						MV1(view,
						    "setMenuEnd:", CGFloat,
						    0.0);
				}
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
		MV1(titles, "setCompactView:", BOOL, s->config.menu_compact);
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

			if (s->config.menu_compact ||
			    !mkd_host_menu_end_get(&s->host_state, pid,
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
void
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
static CGRect
tray_child_sr(id src_win, id child, double dy, int off_bot, CGRect off_scr)
{
	CGRect sr = view_screen_rect(src_win, child);

	sr.origin.y += dy;
	if (off_bot)
		sr.origin.y = off_bot > 0 ?
		                      CGRectGetMinY(off_scr) :
		                      CGRectGetMaxY(off_scr) - sr.size.height;
	return sr;
}
static BOOL
host_append_win_tray_layouts(id window, id src_win, id layouts, BOOL vis,
                             double dy, int off_bot, CGRect off_scr)
{
	struct tray_slot {
		id child;
		CGRect sr;
	} stack_slots[32], *slots = stack_slots;
	size_t nslots = 0, cap_slots = LEN(stack_slots), si;
	Class rv_cls = mkd_tray_item_view_class();
	id scomp = host_composition_in(src_win),
	   ssubs = scomp ? MID(scomp, "subviews") : nil;
	id scale = nil, spacing = nil, popup = nil, tray_val = nil;
	CGRect tray_rect = CGRectNull;
	unsigned long sub_i, sub_n = mkd_count(ssubs);
	BOOL ok = YES;

	for (sub_i = 0; sub_i < sub_n; sub_i++) {
		id child = mkd_at(ssubs, sub_i), cid;
		CGRect sr;

		if (object_getClass(child) != rv_cls)
			continue;
		cid = MID(child, "identifier");
		if (!PREFIX(cid, "tray/") || MB(child, "isHidden"))
			continue;
		sr = tray_child_sr(src_win, child, dy, off_bot, off_scr);
		tray_rect = CGRectIsNull(tray_rect) ?
		                    sr :
		                    CGRectUnion(tray_rect, sr);
		if (nslots == cap_slots) {
			size_t ncap = cap_slots * 2,
			       bytes = ncap * sizeof(*slots);
			struct tray_slot *grown =
				slots == stack_slots ? malloc(bytes) :
						       realloc(slots, bytes);
			if (!grown) {
				ok = NO;
				break;
			}
			if (slots == stack_slots)
				memcpy(grown, stack_slots,
				       nslots * sizeof(*slots));
			slots = grown;
			cap_slots = ncap;
		}
		slots[nslots].child = child;
		slots[nslots++].sr = sr;
	}
	if (ok && !CGRectIsNull(tray_rect) && !CGRectIsEmpty(tray_rect))
		tray_val = mkd_rectval(tray_rect);
	for (si = 0; ok && si < nslots; si++) {
		id child = slots[si].child, rport, plist, cell;

		rport = MID(child, "port");
		plist = dget(layouts, rport);
		if (!mkd_length(rport) || !plist)
			continue;
		if (!scale) {
			CGFloat edge = mkd_panel_popup_edge(window);
			double sp = vis ? mkd_panel_popup_spacing(window) :
			                  MKD_PANEL_LARGE_SPACING;
			if (!isfinite(edge) && off_bot)
				edge = off_bot > 0 ? CGRectGetMinY(off_scr) :
				                     CGRectGetMaxY(off_scr);
			scale = mkd_number(MD(window, "backingScaleFactor"));
			spacing = mkd_number(sp);
			popup = isfinite(edge) ? mkd_number(edge) : nil;
		}
		cell = (MB(child, "raster") || MB(child, "interactive")) ?
		               MSG1(id, CLS("NSValue"),
		                    "valueWithSize:", CGSize,
		                    mkd_bounds(child).size) :
		               nil;
		if (!append_placement(
			    plist, mkd_integer(ML(child, "sourceWindow")),
			    slots[si].sr, tray_val, scale, spacing, popup,
			    cell, vis ? 1 : 0, MID(child, "applet") != nil))
			ok = NO;
	}
	if (slots != stack_slots)
		free(slots);
	return ok;
}
void
host_post_source_layouts(id self)
{
	HS *s = host_state(self);
	struct display_primary prims[16];
	size_t nprims;
	id layouts = mkd_dict(), hidden_scale = nil;
	id groups[2] = { s->tray_surfaces, s->menu_surfaces };
	size_t gi;
	unsigned long wi, nwin;
	BOOL ok = YES;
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
			double dy;
			int off_bot;
			CGRect off_scr;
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
			dy = src_win != window ?
			             mkd_frame(window).origin.y -
			                     mkd_frame(src_win).origin.y :
			             0.0;
			off_bot = 0;
			if (!vis && target.screen) {
				if (host_popup_cfg(s, &target).location ==
				    MKD_PANEL_LOCATION_BOTTOM)
					off_bot = 1;
				else
					off_bot = -1;
			}
			off_scr = off_bot ? mkd_frame(target.screen) :
			                    CGRectZero;
			ok = host_append_win_tray_layouts(window, src_win,
			                                  layouts, vis, dy,
			                                  off_bot, off_scr);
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
				    plist, win, CGRectZero, nil, hidden_scale,
				    nil, nil,
				    MSG1(id, CLS("NSValue"), "valueWithSize:",
				         CGSize, dict_rect(item, 0.0).size),
				    0, mkd_panel_tray_widget(item) != nil))
				return;
		}
	}
	MV2(s->source_layouts, "publish:sender:", id, layouts, BOOL(^)(id, id),
	    ^BOOL(id port, id frames) {
	      return host_send_status_command(self, port, "remote-layout",
	                                      mkd_remote_encode(frames));
	    });
}
void
host_post_status_layout(id self)
{
	HS *s = host_state(self);
	struct mkd_host_state *state = &s->host_state;
	struct mkd_status_layout layout;
	SPT target = { 0 };
	id window;
	size_t i;

	if (!state->status_count ||
	    !(window = host_current_window(self, &target)))
		return;
	layout.parent = target.parent;
	layout.thickness = host_tray_thickness(s, &target);
	layout.visible = !!mkd_visible(window);
	layout.overview = !!mkd_overview_active(&s->overview);
	for (i = 0; i < state->status_count; i++) {
		pid_t pid = state->statuses[i].pid;
		char msg[160];
		int direct, sent;

		if (!mkd_host_status_message(&state->statuses[i], layout, msg,
		                             sizeof(msg)))
			continue;
		direct = mkd_status_host_command_pid(
			s->tray_transport, pid, "remote-status-layout", msg);
		sent = direct > 0;
		if (direct < 0)
			sent = host_send_status_command(
				self, host_surface_port(s->tray_surfaces, pid),
				"remote-status-layout", STR(msg));
		if (sent)
			mkd_host_status_mark_sent(state, i, pid, layout);
	}
}

static void host_status_changed(id self, id object);

static id
host_status_state(id self)
{
	char buf[PATH_MAX];
	(void)self;
	mkd_host_status_state_dir_for("panel", buf, sizeof(buf));
	return STR(buf);
}

static void
host_send_banner_slots(HS *s, pid_t agent_pid, const char *json)
{
	if (agent_pid > 0 && s->tray_transport && json && *json)
		mkd_status_host_command_pid(s->tray_transport, agent_pid,
		                            "remote-banner-slots", json);
}
static void
host_replay_banner_slots(HS *s, pid_t agent_pid)
{
	id vals = s->banner_slots ? MID(s->banner_slots, "allValues") : nil;
	unsigned long i, n = mkd_count(vals);
	for (i = 0; i < n; i++)
		host_send_banner_slots(s, agent_pid,
		                       mkd_utf8(mkd_at(vals, i)));
}
static void
host_stop_owner_watch(HS *s, id key)
{
	id w = dget(s->owner_exits, key);
	if (w)
		mkd_owner_watch_stop(nsptr(w));
	ddel(s->owner_exits, key);
}
BOOL
host_owner_exited(id self, pid_t pid)
{
	HS *s = host_state(self);
	char path[PATH_MAX], msg[32];
	id key = mkd_integer(pid);
	BOOL tracked, relevant = NO;
	if (pid <= 0)
		return NO;
	if (pid == s->finder_pid) {
		s->finder_pid_valid = NO;
		relevant = YES;
	}
	if (pid == s->menu_agent_pid) {
		s->menu_agent_pid = 0;
		relevant = YES;
	}
	if (pid == s->last_front_pid)
		relevant = YES;
	if (dget(s->banner_slots, key) != nil) {
		char clr[64];
		relevant = YES;
		ddel(s->banner_slots, key);
		if (s->menu_agent_pid > 0) {
			snprintf(clr, sizeof(clr), "{\"pid\":%d,\"slots\":[]}",
			         (int)pid);
			host_send_banner_slots(s, s->menu_agent_pid, clr);
		}
	}
	mkd_panel_popup_owner_exited(&s->popup, pid);
	if (mkd_window_moves_forget(s->moves, pid))
		relevant = YES;
	if (mkd_space_forget_pid(&s->space_state, pid))
		relevant = YES;
	if (host_apply_menu_end(self, -1.0, pid, nil, NO)) {
		relevant = YES;
		if (!s->sleep_mask && pid == frontmost_pid())
			host_dirty_measure(self);
	}
	tracked = dget(s->owner_exits, key) != nil ||
	          dget(s->status_rebinds, key) != nil ||
	          dget(s->tray_surfaces, key) != nil ||
	          dget(s->tray_pixels, key) != nil ||
	          mkd_host_status_has(&s->host_state, pid) ||
	          mkd_status_host_has_pid(s->tray_transport, pid) ||
	          (s->status_pending && mkd_has(s->status_pending, key));
	if (tracked) {
		relevant = YES;
		host_stop_owner_watch(s, key);
		ddel(s->status_rebinds, key);
		mkd_status_host_forget(s->tray_transport, pid);
		snprintf(path, sizeof(path), "%s/status.pids",
		         mkd_fsrep(host_status_state(self)));
		mkd_status_record_forget(path, pid);
		snprintf(msg, sizeof(msg), "%d -1", pid);
		host_status_changed(self, STR(msg));
	}
	if (relevant && !s->sleep_mask)
		host_schedule_frame_refresh(self);
	return relevant;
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
	    !dget(s->banner_slots, key) && !dget(s->tray_pixels, key) &&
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
	if (pid <= 0 || !isfinite(width))
		return;
	mkd_assign(&s->tray_layout, nil);
	if (width < 0) {
		id key = mkd_integer(pid);
		ddel(s->status_rebinds, key);
		mkd_host_status_remove(&s->host_state, pid);
		ddel(s->tray_surfaces, key);
		ddel(s->tray_pixels, key);
		host_sync_wanted_applets(self);
		host_refresh_fade(self, s);
		host_release_idle_owner(self, pid);
	} else {
		mkd_host_status_register(&s->host_state, pid);
		host_watch_owner(self, pid);
	}
	host_dirty_measure(self);
}

BOOL
host_can_attach_status(HS *s)
{
	return s->running && s->owns_session_endpoint &&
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
	if (s->tray_transport)
		MV1(owners, "addObjectsFromArray:", id,
		    MID(hosted, "allObjects"));
	if (!s->status_pending)
		assign_owned(&s->status_pending, MC("NSMutableSet", "new"));
	list = MID(owners, "allObjects");
	for (i = 0, n = mkd_count(list); i < n; i++) {
		id pid_obj = mkd_at(list, i);
		pid_t pid = nsint(pid_obj);
		id port = host_surface_port(s->tray_surfaces, pid), rebind;
		char path[PROC_PIDPATHINFO_MAXSIZE] = { 0 };
		uint64_t birth;
		int was_hosted = mkd_length(port) || mkd_has(hosted, pid_obj);
		if ((s->tray_transport &&
		     mkd_status_host_has_pid(s->tray_transport, pid)) ||
		    (mkd_length(port) &&
		     mkd_status_host_has(s->tray_transport,
		                          mkd_cstr(port))) ||
		    (!s->tray_transport && mkd_has(hosted, pid_obj) &&
		     !mkd_length(port)) ||
		    mkd_has(s->status_pending, pid_obj) || pid == getpid() ||
		    proc_pidpath(pid, path, sizeof(path)) <= 0 ||
		    strstr(path, "WindowServer") ||
		    mkd_host_disposable_owner(pid))
			continue;
		birth = mkd_status_owner_birth(pid);
		rebind = dget(s->status_rebinds, pid_obj);
		if (!birth || (was_hosted && rebind &&
		               mkd_u64v(rebind) == birth))
			continue;
		if (was_hosted)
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
void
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

void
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
static int
is_menubar_agent_pid(pid_t pid)
{
	static pid_t cached_pid;
	static uint64_t cached_birth;
	static int cached_ok;
	uint64_t birth;
	char path[PROC_PIDPATHINFO_MAXSIZE];
	const char *base;

	if (pid <= 0)
		return 0;
	birth = mkd_status_owner_birth(pid);
	if (!birth)
		return 0;
	if (pid == cached_pid && birth == cached_birth)
		return cached_ok;
	cached_pid = pid;
	cached_birth = birth;
	cached_ok = proc_pidpath(pid, path, sizeof(path)) > 0 &&
	            (base = strrchr(path, '/')) != NULL &&
	            !strcmp(base + 1, "MenuBarAgent");
	return cached_ok;
}
static void
host_note_menu_agent(HS *hs, pid_t pid)
{
	if (pid > 0 && hs->menu_agent_pid != pid) {
		hs->menu_agent_pid = pid;
		host_replay_banner_slots(hs, pid);
	}
}
void
host_reset_status_port(id host, pid_t pid, id port, BOOL watch)
{
	HS *hs = host_state(host);
	mkd_host_status_invalidate(&hs->host_state, pid);
	MV1(hs->source_layouts, "forgetPort:", id, port);
	if (watch)
		host_watch_owner(host, pid);
	if (is_menubar_agent_pid(pid)) {
		hs->menu_agent_pid = pid;
		host_replay_banner_slots(hs, pid);
	}
	host_schedule_reveal_measure(host);
}

void
host_handle_status_control(id host, pid_t pid, const char *verb,
                           const char *argument)
{
	HS *hs = host_state(host);
	id arg_str = STR(argument);

	if (!strcmp(verb, "retry"))
		host_reset_status_port(host, pid, arg_str, NO);
	else if (!strcmp(verb, "status") && nsint(arg_str) == pid)
		host_status_changed(host, arg_str);
	else if (!strcmp(verb, "tray")) {
		id data = mkd_remote_decode(arg_str);
		if (mkd_kind(data, "NSDictionary") &&
		    nsint(mkd_get(data, "pid")) == pid)
			host_remote_changed_data(host, data, STR("tray"));
	} else if (!strcmp(verb, "banner-slots")) {
		id data = mkd_remote_decode(arg_str), slots, key;
		if (mkd_kind(data, "NSDictionary") &&
		    nsint(mkd_get(data, "pid")) == pid &&
		    mkd_kind((slots = mkd_get(data, "slots")), "NSArray")) {
			key = mkd_integer(pid);
			if (mkd_count(slots) > 0) {
				dset(hs->banner_slots, key, arg_str);
				host_watch_owner(host, pid);
			} else {
				ddel(hs->banner_slots, key);
				host_release_idle_owner(host, pid);
			}
			host_send_banner_slots(hs, hs->menu_agent_pid,
			                       argument);
		}
	} else if (!strcmp(verb, "menu")) {
		if (is_menubar_agent_pid(pid)) {
			host_note_menu_agent(hs, pid);
			host_remote_changed(host, arg_str, STR("menu"));
		}
	} else if (!strcmp(verb, "menu-popup")) {
		if (is_menubar_agent_pid(pid)) {
			host_note_menu_agent(hs, pid);
			mkd_panel_popup_handle_state(&hs->popup, arg_str, -1);
		}
	} else if (!strcmp(verb, "popup"))
		mkd_panel_popup_handle_state(&hs->popup, arg_str, pid);
}

void
host_probe_status(id self, id app, BOOL accessory)
{
	HS *s = host_state(self);
	unsigned long generation = s->generation;
	pid_t pid = apppid(app);
	id key;
	MW *w;

	if (!s->running || s->sleep_mask || !s->owns_session_endpoint ||
	    pid <= 0 || pid == getpid() || pid == s->dock_pid ||
	    MB(app, "isTerminated") || !mkd_status_probe_eligible(pid))
		return;
	key = mkd_integer(pid);
	if ((s->tray_transport &&
	     mkd_status_host_has_pid(s->tray_transport, pid)) ||
	    dget(s->tray_surfaces, key) ||
	    (s->status_pending && mkd_has(s->status_pending, key)))
		return;
	w = mkd_weak_retain(s->weak_self);
	mkd_status_probe_launch(pid, accessory, ^(int found) {
	  if (!found) {
		  mkd_weak_release(w);
		  return;
	  }
	  host_weak_try_rel(w, "appLaunched probe", ^(id host) {
	    HS *hs = host_state(host);
	    if (hs->generation == generation && host_can_attach_status(hs))
		    host_attach_pid(host, pid);
	  });
	});
}

static void
applets_changed(void *context)
{
	id host = context;
	mkd_try_log("appletsChanged", ^{
	  HS *s = host_state(host);
	  BOOL keyboard = tray_applets_active("keyboard") != 0;
	  uint64_t lsig = host_applet_label_sig();
	  __block int redrew = 0;
	  if (keyboard != s->keyboard_active || lsig != s->applet_label_sig) {
		  s->keyboard_active = keyboard;
		  s->applet_label_sig = lsig;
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

void
host_watch_applets(id self)
{
	HS *s = host_state(self);
	char tray_dir[PATH_MAX];
	const char *root_fs = mkd_fsrep(s->root);
	if (s->watching_applets || !s->running || s->sleep_mask)
		return;
	s->watching_applets = YES;
	if (!mkd_asset_dir(root_fs, "tray", tray_dir, sizeof(tray_dir)))
		snprintf(tray_dir, sizeof(tray_dir), "%s/build/assets/tray",
		         root_fs);
	tray_applets_watch_mask(tray_dir, host_wanted_applets(s),
	                        applets_changed, self);
	applets_changed(self);
}
