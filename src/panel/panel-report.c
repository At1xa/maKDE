/* Diagnostics, status reporting, and test-field inspection for panel host. */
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

extern id NSStringFromRect(CGRect rect);

void __attribute__((format(printf, 2, 3)))
appendf(id mstr, const char *fmt, ...)
{
	char buf[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	MV1(mstr, "appendString:", id, STR(buf));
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
id
host_status(id self)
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
		        "popupEdge=%g",
		        tray_l, raster_l, applet_l, s->tray_pixel_rejects,
		        menu_l, top - mkd_panel_popup_edge(window));
		MV1(report, "appendString:", id, trays);
		MV1(report, "appendString:", id, STR("\n    "));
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

static pid_t check_ws_pid, check_ag_pid;
void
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
CFDataRef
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
