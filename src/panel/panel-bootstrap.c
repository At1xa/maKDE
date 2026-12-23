/* Early startup, transport bootstrap, Dock session and process entry. */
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

extern id NSApp, NSGenericException, NSRunLoopCommonModes,
	NSApplicationWillUpdateNotification,
	NSApplicationDidUpdateNotification;

static double host_started;
static CFStringRef const host_port_name = CFSTR("org.makde.panel.host");
static dispatch_group_t early_pa_done;
static void early_start_ev(void);
static void host_finish_status_startup(id);

void
milestone(const char *name)
{
	const char *env = getenv("MKD_TIMING");
	if (env && *env)
		fprintf(stderr, "panel host %6.1f ms %s\n",
		        (mkd_uptime() - host_started) * 1000.0, name);
}

void
host_need(int cond, const char *reason)
{
	if (!cond)
		mkd_raise(NSGenericException,
		           reason ? reason : "Panel host error");
}

void
host_stop_dock_session(HS *s)
{
	STOP_PTR(mkd_dock_session_stop, s->dock_session);
	STOP_PTR(mkd_owner_watch_stop, s->dock_watch);
	s->dock_pid = 0;
	s->dock_ready = NO;
}

static id early_host_ref;
static MW *early_host_weak;
static int early_status_hold_rel, early_status_startup_done;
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
	if (early_tx_done) {
		dispatch_group_wait(early_tx_done, DISPATCH_TIME_FOREVER);
		dispatch_release(early_tx_done);
		early_tx_done = NULL;
	}
	if (early_tx.active &&
	    !__atomic_exchange_n(&early_tx.tx_sent, 1, __ATOMIC_ACQ_REL))
		mkd_panel_transport();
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

static void
host_setup_status_startup(struct mkd_status_startup *st, int *token_out,
                          BOOL *watched_out,
                          struct mkd_owner_watch **watch_out)
{
	host_need(mkd_status_startup_begin(st, getenv("MKD_STATUS_SETUP")),
	          "Invalid status-startup token");
	if (!mkd_status_startup_pending(st))
		return;
	__atomic_store_n(&early_status_hold_rel, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&early_status_startup_done, 0, __ATOMIC_RELEASE);
	mkd_panel_ready_hold();
	*watched_out =
		notify_register_dispatch(
			st->notice, token_out,
			dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
			^(int token) {
			  (void)token;
			  __atomic_store_n(&early_status_startup_done, 1,
			                   __ATOMIC_RELEASE);
			  early_release_status_hold();
			  dispatch_async(dispatch_get_main_queue(), ^{
			    MW *hw = early_host_get();
			    if (hw)
				    host_weak_run(hw, ^(id o) {
				      host_finish_status_startup(o);
				    });
			  });
			}) == NOTIFY_STATUS_OK;
	host_need(*watched_out, "Cannot watch initial status setup");
	*watch_out = mkd_owner_watch_update(
		NULL, st->controller, ^(const struct mkd_owner_watch *watch) {
		  MW *hw = early_host_get();
		  __atomic_store_n(&early_status_startup_done, 1,
		                   __ATOMIC_RELEASE);
		  early_release_status_hold();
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
host_start_tray_transport(mach_port_t *port_out, dispatch_source_t *src_out,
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
	if (!*src_out) {
		mkd_status_pixels_close(*port_out);
		*port_out = MACH_PORT_NULL;
		host_need(0, "Cannot create status-pixel event source");
	}
	*tx_out = mkd_status_host_start(
		mkd_cstr(mkd_remote_channel("org.makde.panel.status-control")),
		*port_out,
		^(pid_t pid, const char *port_name) {
		  MW *hw = early_host_get();
		  if (hw)
			  host_weak_try(hw, "status peer", ^(id host) {
			    host_reset_status_port(host, pid, STR(port_name),
				                   YES);
			  });
		},
		^(pid_t pid, const char *verb, const char *argument) {
		  MW *hw = early_host_get();
		  if (hw)
			  host_weak_try(hw, "status control", ^(id host) {
			    host_handle_status_control(host, pid, verb,
				                       argument);
			  });
		});
	if (!*tx_out) {
		dispatch_release(*src_out);
		*src_out = NULL;
		mkd_status_pixels_close(*port_out);
		*port_out = MACH_PORT_NULL;
		host_need(0, "Cannot register status-control receiver");
	}
	dispatch_source_set_event_handler(*src_out, ^{
	  MW *hw = early_host_get();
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
	host_setup_status_startup(&early_tx.status_startup,
	                          &early_tx.status_startup_token,
	                          &early_tx.status_startup_watched,
	                          &early_tx.status_startup_watch);
	host_start_tray_transport(&early_tx.tray_pixel_port,
	                          &early_tx.tray_pixel_source,
	                          &early_tx.tray_transport);
	early_tx.active = 1;
}

static void
host_run_post_ready(id self)
{
	HS *hs = host_state(self);
	if (!hs->running || hs->post_ready_done)
		return;
	hs->post_ready_done = YES;
	mkd_cancel_source(&hs->post_ready_source);
	if (hs->dock_ready)
		host_watch_applets(self);
	if (!hs->fronts_seeded)
		host_record_front(self, YES);
	host_sync_moves(hs, NO);
	host_compact_memory(self, 300);
}
void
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
		  BOOL had_fronts;
		  if (!os->running)
			  return;
		  had_fronts = os->fronts_seeded;
		  os->fronts_seeded = YES;
		  host_build_windows_impl(owner, NO, NO);
		  os->fronts_seeded = had_fronts;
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
		host_publish_fade_windows(owner);
	if (success) {
		milestone("dock ready");
		host_schedule_post_ready(owner);
	} else {
		fprintf(stderr,
		        "Panel: Dock %d retirement and fade setup failed\n",
		        pid);
	}
}
void
host_repair_dock(id self, id app)
{
	HS *s = host_state(self);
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
	  mkd_assign(&s->last_fade_data, nil);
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
		      mkd_overview_refresh(&os->overview, 0);
		      host_repair_dock(owner, nil);
		    });
		  });
	  if (adopt) {
		  s->dock_session = early_dock_session;
		  early_dock_session = NULL;
		  early_dock_pid = 0;
		  STOP_PTR(mkd_weak_release, early_dock_host);
		  if (early_dock_done)
			  host_dock_session_done(self, pid, early_dock_ok);
		  else
			  early_dock_host = mkd_weak_retain(w);
		  return;
	  }
	  {
		  char tb[PATH_MAX], sd[PATH_MAX];
		  snprintf(sd, sizeof(sd), "%s/makde",
			   mkd_tmpdir(tb, sizeof(tb)));
		  s->dock_session = mkd_dock_session_start(
			  mkd_fsrep(s->root), sd, pid, dock_ready_signal,
			  ^(int success) {
			    host_weak_try(w, "dock session", ^(id owner) {
			      host_dock_session_done(owner, pid, success);
			    });
			  });
	  }
	});
}

void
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
host_finish_status_startup(id self)
{
	HS *s = host_state(self);
	if (!mkd_status_startup_finish(&s->status_startup))
		return;
	host_cancel_status_startup_watch(self);
	milestone("status ready");
	early_release_status_hold();
	host_schedule_post_ready(self);
	host_main_async(s->weak_self, "finishStatusStartup", ^(id owner) {
	  host_status_items_changed(owner);
	});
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

static CFDataRef
host_status_reply(CFMessagePortRef local, SInt32 message, CFDataRef request,
                  void *context)
{
	id host = *(id *)context, data;
	__block id text = nil;
	__block CFDataRef raw = NULL;
	char label[48];
	CFDataRef out = NULL;
	(void)local;
	snprintf(label, sizeof(label), "hostStatusReply %d", (int)message);
	if (!mkd_try_log(label, ^{
	      if (message == HOST_MSG_STATUS) {
		      HS *hs = host_state(host);
		      text = host_status(host);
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
	      }
	    })) {
		if (raw)
			return raw;
		if (text && (data = mkd_ns_utf8(text)))
			out = CFDataCreate(
				NULL, MSG(const UInt8 *, data, "bytes"),
				(CFIndex)MSG(unsigned long, data, "length"));
	}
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
write_fast_status_owners(const char *path)
{
	CFMutableSetRef ow = CFSetCreateMutable(0, 0, &kCFTypeSetCallBacks);
	FILE *f;
	int ok = 0;

	if (!ow)
		return;
	mkd_status_image_owners(ow);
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
/* Stops NSApp and posts an event so its run loop notices. */
static void
stop_application(void *context)
{
	SEL sel =
		MKD_SEL("otherEventWithType:location:modifierFlags:timestamp:"
		        "windowNumber:context:subtype:data1:data2:");
	id event = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long,
	                    double, long, id, short, long, long))objc_msgSend)(
		CLS("NSEvent"), sel, 15, CGPointZero, 0, 0, 0, 0, 0, 0, 0);

	(void)context;
	MV1(NSApp, "stop:", id, 0);
	MV2(NSApp, "postEvent:atStart:", id, event, BOOL, NO);
}

static void
panel_app_update_windows(id self, SEL cmd)
{
	id nc = mkd_nc(), ws;
	unsigned long i, n;

	(void)cmd;
	if (nc)
		MSG2(void, nc, "postNotificationName:object:", id,
		     NSApplicationWillUpdateNotification, id, self);
	if (mkd_responds(self, "_updateWindowsUsingCache"))
		MV(self, "_updateWindowsUsingCache");
	else
		for (ws = MID(self, "windows"), i = 0, n = mkd_count(ws);
		     i < n; i++)
			MV(mkd_at(ws, i), "update");
	if (nc)
		MSG2(void, nc, "postNotificationName:object:", id,
		     NSApplicationDidUpdateNotification, id, self);
}

static id
mkd_panel_app_shared(void)
{
	static Class cls;
	static const struct mkd_method_desc methods[] = {
		{ "updateWindows", (IMP)panel_app_update_windows, "v@:" }
	};

	if (!cls)
		cls = mkd_define_class(
			"NSApplication", "MKDPanelApplication", 0, methods,
			sizeof(methods) / sizeof(*methods), NULL);
	return cls ? MID((id)cls, "sharedApplication") :
	             MC("NSApplication", "sharedApplication");
}

static void
runUntilStopped(double dur)
{
	static const int stop_signals[3] = { SIGINT, SIGTERM,
	                                                SIGHUP };
	void (*old[3])(int);
	dispatch_source_t sources[3];
	id expiry = 0;
	int i;

	for (i = 0; i < 3; i++) {
		old[i] = signal(stop_signals[i], SIG_IGN);
		sources[i] =
			dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL,
			                       (uintptr_t)stop_signals[i], 0,
			                       dispatch_get_main_queue());
		dispatch_source_set_event_handler_f(sources[i],
		                                    stop_application);
		dispatch_resume(sources[i]);
	}
	if (dur > 0) {
		expiry = MSG3(id, CLS("NSTimer"),
		              "timerWithTimeInterval:repeats:block:",
		              double, dur, BOOL, NO, void (^)(id),
		              ^(id timer) {
				(void)timer;
				stop_application(0);
			      });
		MV2(MC("NSRunLoop", "mainRunLoop"), "addTimer:forMode:", id,
		    expiry, id, NSRunLoopCommonModes);
	}
	MV(NSApp, "run");
	if (expiry)
		MV(expiry, "invalidate");
	for (i = 0; i < 3; i++) {
		mkd_cancel_source(&sources[i]);
		signal(stop_signals[i], old[i]);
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
		if (so_out && *so_out && early_tx.active) {
			early_owners_sent = 1;
			dispatch_group_async(pre_grp, q, ^{
			  write_fast_status_owners(so_out);
			  mkd_panel_owners();
			  host_prewarm_check_pids();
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
		if (ss_out && *ss_out) {
			id cfg_ref = (id)CFRetain(configuration);
			char *rfs = strdup(mkd_fsrep(root));
			if (rfs) {
				dispatch_group_async(tx_grp, q, ^{
				  (void)mkd_panel_write_server_settings(
					  cfg_ref, rfs, ss_out);
				  free(rfs);
				  CFRelease(cfg_ref);
				});
			} else {
				CFRelease(cfg_ref);
			}
		}
		dispatch_group_enter(early_tx_done);
		dispatch_group_notify(tx_grp, q, ^{
		  if (so_out && *so_out && !early_owners_sent)
			  write_fast_status_owners(so_out);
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
			write_fast_status_owners(so_out);
	}
	snprintf(early_mask_dir, sizeof(early_mask_dir), "%s", adir);
	early_mask_loc = aloc;
	early_mask_cfg = config;
	__atomic_store_n(&early_ev_armed, 1, __ATOMIC_RELEASE);
	milestone("configured");
	source = CFMessagePortCreateRunLoopSource(NULL, port, 0);
	CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
	host_start(host);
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
	host_stop(host);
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


void
host_bootstrap_adopt_start(id self)
{
	HS *s = host_state(self);

	if (s->owns_session_endpoint && early_tx.active && !early_tx.adopted) {
		s->status_launches = early_tx.status_launches;
		s->status_startup = early_tx.status_startup;
		s->status_startup_watch = early_tx.status_startup_watch;
		s->status_startup_token = early_tx.status_startup_token;
		s->status_startup_watched = early_tx.status_startup_watched;
		s->tray_pixel_port = early_tx.tray_pixel_port;
		s->tray_pixel_source = early_tx.tray_pixel_source;
		s->tray_transport = early_tx.tray_transport;
		early_tx.adopted = 1;
		if (__atomic_load_n(&early_status_startup_done,
		                    __ATOMIC_ACQUIRE))
			host_finish_status_startup(self);
	}
}

void
host_bootstrap_adopt_notice(id self)
{
	HS *s = host_state(self);
	MW *w = s->weak_self;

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
}

void
host_bootstrap_wait_pa(void)
{
	if (early_pa_done) {
		dispatch_group_wait(early_pa_done, DISPATCH_TIME_FOREVER);
		dispatch_release(early_pa_done);
		early_pa_done = NULL;
	}
}

void
host_bootstrap_send_transport(void)
{
	early_send_transport();
}

void
host_bootstrap_adopt_events(id self)
{
	HS *s = host_state(self);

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
}

void
host_bootstrap_stop(id self)
{
	HS *s = host_state(self);

	if (s->owns_session_endpoint) {
		early_host_set(NULL);
		STOP_PTR(mkd_weak_release, early_dock_host);
	}
}

void
host_bootstrap_dealloc_weak(MW *w)
{
	if (early_host_get() == w)
		early_host_set(NULL);
}
