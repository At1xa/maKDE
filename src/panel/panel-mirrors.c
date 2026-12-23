/* Primary/mirror view promotion, tray mirrors and fade windows. */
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

static char tray_mirror_key, tray_mirror_snap_key;

static id
host_fade_windows(id self)
{
	HS *s = host_state(self);
	struct mkd_space_active act;
	id res = MC("NSMutableString", "string");
	uint64_t current = 0;
	unsigned long i, n = mkd_count(s->windows);
	mkd_space_active_init(&act, s->space_topology, s->space_targets,
	                      s->space_target_count);
	for (i = 0; i < n; i++) {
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
void
host_publish_fade_windows(id self)
{
	HS *s = host_state(self);
	id data;
	if (!s->owns_session_endpoint)
		return;
	data = mkd_ns_utf8(host_fade_windows(self));
	if (!data)
		return;
	if (s->last_fade_data && mkd_eq(s->last_fade_data, data))
		return;
	mkd_fade_sources_set_pending(s->fade_sources, 1);
	if (mkd_fade_channel_publish(MSG(const char *, data, "bytes"),
	                             MSG(size_t, data, "length"))) {
		mkd_fade_sources_set_pending(s->fade_sources, 0);
		mkd_assign(&s->last_fade_data, data);
	}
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

id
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

size_t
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

id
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

void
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

void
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

void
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

BOOL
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

void
host_promote_primary_views(id self, const struct mkd_space_active *act)
{
	HS *s = host_state(self);
	struct display_primary old_prims[16], new_prims[16];
	size_t nold, nnew, pi;
	unsigned long i, nwin = mkd_count(s->windows);
	uint32_t d0;
	id dp0;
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
					owner, NULL, NULL);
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
