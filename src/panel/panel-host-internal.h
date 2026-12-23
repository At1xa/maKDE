/* Internal shared state and cross-module helpers for MKDPanelHost.
 * Requires CoreFoundation, CoreGraphics, dispatch, mach, objc/message,
 * objc/runtime, stddef, stdint, sys/types, ../objc.h, ../menubar/spaces.h,
 * ../menubar/native-overview.h, ../menubar/panel-geometry.h,
 * ../menubar/surface.h, space-state.h, host-state.h, panel-popup.h,
 * status-launch.h, window-events.h. */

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
	POLICY_ACCESSORY = 1,
	POLICY_PROHIBITED = 2,
	KVO_NEW = 1,
	KVO_OLD = 2
};

enum host_port_msg {
	HOST_MSG_STATUS = 1,
	HOST_MSG_MINIMIZE_TARGETS = 8
};

enum {
	HOST_SLEEP_SYSTEM = 1U << 0,
	HOST_SLEEP_SCREEN = 1U << 1,
	HOST_SLEEP_SESSION = 1U << 2,
	HOST_SLEEP_LOCK = 1U << 3
};

struct ns_range {
	unsigned long location, length;
};

struct panel_layout_snap {
	CGRect frame;
	double popup_edge, popup_spacing;
	uint8_t visible;
};

struct display_primary {
	uint32_t display;
	id win;
};

/* The parts of the configuration dictionary read on hot paths, parsed once. */
struct host_config {
	struct mkd_panel_config panel;
	BOOL bottom, integrated, has_floatingness, coverage_needed;
	BOOL tray_enabled, tray_scale, tray_reverse, tray_show_all;
	BOOL menu_enabled, menu_compact;
	BOOL tasks_only_desktop, tasks_only_minimized;
	int tray_spacing;
};

struct host_state {
	id root, configuration, model;
	id windows, screens;
	struct mkd_space_target *space_targets;
	size_t space_target_count, panel_reveal_count, panel_reveal_cap;
	struct mkd_panel_bg *background;
	struct mkd_host_state host_state;
	id space_topology, tray_layout, current_panels;
	BOOL owns_session_endpoint, running, windows_dirty, front_dirty,
		appearance_switch, status_scan_pending, status_scan_queued,
		source_layouts_deferred, input_regions_deferred,
		status_startup_watched, docked, dock_ready, watching_applets,
		applets_paused, keyboard_active, watching_apps,
		display_reconfig_registered, move_measure, finder_pid_valid,
		last_layouts_valid, lazy_desktop_pending, post_ready_scheduled,
		post_ready_done;
	unsigned sleep_mask;
	struct mkd_update_schedule updates;
	struct mkd_status_notice *status_registrations;
	dispatch_source_t tray_pixel_source;
	id status_pending;
	struct mkd_status_launches *status_launches;
	struct mkd_status_startup status_startup;
	struct mkd_owner_watch *status_startup_watch, *dock_watch;
	int status_startup_token;
	struct mkd_window_events *window_events;
	id observers;
	struct mkd_window_moves *moves;
	struct mkd_space_state space_state;
	struct mkd_docking docking;
	struct mkd_dock_session *dock_session;
	pid_t dock_pid, finder_pid, last_front_pid, menu_agent_pid;
	struct mkd_panel_motion floating_animation, bottom_reveal_motion;
	id floating_display_link, bottom_reveal_link, bottom_global_monitor,
		bottom_local_monitor;
	double *panel_reveals;
	struct panel_layout_snap *last_layouts;
	size_t last_layout_count, last_layout_cap;
	double animation_max, tray_width, tray_budget;
	BOOL tray_budget_valid, tray_evicted;
	unsigned long animation_frames, snapshots, dockings, coverage_notices,
		tray_pixel_rejects;
	id space_coverage, tray_surfaces, menu_surfaces, banner_slots,
		tray_pixels, owner_exits, status_rebinds, unoccluded_windows;
	struct mkd_reveal_events *reveal_events;
	unsigned long generation, tray_mirror_gen;
	id fade_sources;
	mach_port_t tray_pixel_port;
	struct mkd_status_host *tray_transport;
	id source_layouts;
	struct mkd_overview overview;
	struct mkd_weak *weak_self, *display_reconfig_ctx;
	id elig_cache;
	uint64_t cov_mask, applet_label_sig;
	double measure_last_time;
	dispatch_source_t measure_throttle_source, reveal_settle_source,
		compact_source, floating_settle_source, wake_resync_source,
		wake_coalesce_source, post_ready_source;
	double floating_settle_started;
	BOOL fronts_seeded, cov_mask_valid, measure_throttle_pending,
		floating_link_ticked, floating_settle_armed,
		floating_settle_ticked, bg_ready;
	struct mkd_panel_popup popup;
	struct host_config config;
	/* The poses last given to the background, valid when poses_presented.
	 */
	double *presented_poses, *anim_poses;
	size_t presented_count, presented_cap, anim_poses_cap;
	BOOL poses_presented;
	id last_fade_data;
};

typedef struct host_state HS;
typedef struct mkd_space_target SPT;
typedef struct mkd_panel_motion PM;
typedef struct mkd_weak MW;

extern ptrdiff_t mkd_panel_host_offset;

static inline struct host_state *
host_state(id self)
{
	return mkd_class_data(self, mkd_panel_host_offset);
}

#define PREFIX(s, p) ((s) && CFStringHasPrefix((CFStringRef)(s), CFSTR(p)))
#define IDX_OF(a, o)                                                     \
        ((a) ? MSG1(unsigned long, (a), "indexOfObjectIdenticalTo:", id, \
                    (o)) :                                               \
               (unsigned long)LONG_MAX)
#define STOP_PTR(fn, p)     \
        do {                \
                fn(p);      \
                (p) = NULL; \
        } while (0)
#define HOST_CUR(s, t) (mkd_space_current((t), (s)->space_topology) != 0)
#define host_set_vis(self, w, t, on, rv) \
        host_apply_panel_visibility((self), (w), (t), (on), (rv), NO, nil, nil)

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

static inline id
new_obj(Class cls)
{
	return cls ? MID(MID((id)cls, "alloc"), "init") : nil;
}

static inline void
assign_owned(id *slot, id v)
{
	id old = *slot;
	*slot = v;
	mkd_rel(old);
}

static inline id
host_text_color(HS *s)
{
	return mkd_surface_color(mkd_get(s->configuration, "text"),
	                         MC("NSColor", "whiteColor"));
}

static inline int
host_cfg_floating(HS *s)
{
	return s->config.panel.floating != 0;
}

static inline struct mkd_panel_config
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

static inline CGRect
dict_rect(id item, double dx)
{
	return CGRectMake(dx + mkd_double(mkd_get(item, "x")),
	                  mkd_double(mkd_get(item, "y")),
	                  mkd_double(mkd_get(item, "width")),
	                  mkd_double(mkd_get(item, "height")));
}

static inline SPT
space_target(id window)
{
	SPT t = { 0 };
	mkd_space_binding(window, &t);
	return t;
}

static inline CGRect
view_screen_rect(id win, id v)
{
	CGRect wf = MSG2(CGRect, v, "convertRect:toView:", CGRect,
	                 mkd_bounds(v), id, nil);
	return MSG1(CGRect, win, "convertRectToScreen:", CGRect, wf);
}

/* panel-host.c */
pid_t frontmost_pid(void);
void host_weak_run(MW *w, void (^fn)(id owner));
void host_weak_try(MW *w, const char *tag, void (^fn)(id owner));
void host_weak_try_rel(MW *w, const char *tag, void (^fn)(id owner));
void host_main_async(MW *weak_ref, const char *tag, void (^fn)(id owner));
void host_bg_work(HS *s, long qos, const char *bg_tag, const char *main_tag,
                  void (^bg)(void), void (^on_main)(id owner),
                  void (^cleanup)(void));
int arm_timer(dispatch_source_t *slot, MW *w, const char *tag, int64_t ns,
              uint64_t leeway, void (^fn)(id owner));
void host_compact_memory_now(void);
void host_compact_memory(id self, int64_t delay_ms);
id host_composition_in(id w);
id host_global_menu_in(id w);
id host_ensure_global_menu_in(id self, id window);
void host_foreach_win_rv(id win, void (^fn)(id v));
void host_foreach_rv(HS *s, void (^fn)(id v));
id host_view_in(id self, SEL cmd, id window);
void host_sync_tray_highlight_win(id self, id window, int animate);
id host_current_window(id self, SPT *out);
BOOL host_apply_panel_visibility(id self, id window, const SPT *target,
                                 BOOL on_space, double reveal, BOOL defer,
                                 id order_in, id order_out);
void set_window_input_region(id window, CGRect body);
void host_bind_icon_task_manager(id self, id view);
void host_layout_primary_content(id self, id window, id view, CGRect cbounds,
                                 uint32_t display, uint32_t d0, pid_t owner,
                                 double *content_time, double *remote_time);
BOOL host_prefers_floating_applets(id self, id window);
void host_build_windows_impl(id self, BOOL active_only, BOOL refresh_topo);
void host_layout_panels_impl(id self, double now, BOOL anim_only,
                             const double *pre_poses);
void host_measure(id self, SEL cmd);
void host_record_front(id self, BOOL seed);
void host_schedule_update(id self, int kind, BOOL changed, void (^block)(id));
void host_schedule_reveal_measure(id self);
void host_schedule_measure(id self);
void host_schedule_frame_refresh_cov(id self, BOOL changed);
void host_schedule_frame_refresh(id self);
void host_schedule_build_windows(id self);
void host_start_watching_apps(id self);
void host_stop_watching_apps(id self);
void host_start(id self);
void host_stop(id self);

/* panel-report.c */
void appendf(id mstr, const char *fmt, ...)
	__attribute__((format(printf, 2, 3)));
id host_status(id self);
void host_prewarm_check_pids(void);
CFDataRef host_check_reply(CFMessagePortRef local, SInt32 message,
                           CFDataRef request, void *info);

/* panel-mirrors.c */
void host_publish_fade_windows(id self);
size_t host_collect_primaries(HS *s, struct display_primary *out, size_t cap);
id host_lookup_primary(HS *s, const struct display_primary *prims,
                       size_t nprims, uint32_t display);
id host_tray_mirror_layer(id comp, BOOL create);
void host_sync_tray_mirror(id self, id window, id primary_window,
                           BOOL anim_only);
void host_refresh_tray_mirrors(id self);
void host_ensure_primary_views(id self, const struct mkd_space_active *act,
                               id extra_pool);
BOOL host_needs_primary_promotion(id self, const struct mkd_space_active *act);
void host_promote_primary_views(id self, const struct mkd_space_active *act);

/* panel-motion.c */
void clear_link(id *slot);
void pause_link(id link);
void host_clear_links(HS *s);
double host_now(void);
BOOL host_has_active_float_anim(HS *s);
void ensure_panel_reveals(HS *s, size_t n);
void set_reveal(HS *s, size_t i, double v);
BOOL host_poses_presented(HS *s, const double *poses, size_t count);
void host_remember_poses(HS *s, const double *poses, size_t count);
void clear_bottom_reveal_timer(HS *s);
BOOL host_coverage_eligible(HS *s, pid_t pid);
void host_clear_elig(HS *s);
void host_sync_moves(HS *s, BOOL refresh);
void reset_floating_motion(HS *s);
double *host_poses_into(id self, double now, double **buf, size_t *cap);
BOOL host_poses_current(id self, double now);
double *host_copy_poses_at(id self, double now);
double host_effective_reveal(HS *s, size_t i, BOOL active, int refresh);
void host_apply_window_reveal(id self, size_t idx, id win, SPT t,
                              const struct mkd_space_active *act, BOOL active,
                              double rv, double show_rv, BOOL check_vis_change,
                              BOOL *pos_changed, BOOL *promoted,
                              BOOL *vis_changed);
void host_adopt_desktop(id self, SEL cmd, id key);
void host_apply_docking(id self, BOOL touching);
void host_update_popup_edge_rect(id self, id window, SPT target,
                                 CGRect panel_frame, double thickness,
                                 double reveal);
void host_update_popup_edge(id self, id window, SPT target,
                            struct mkd_surface surface, double reveal);
BOOL host_position_reveal_window(id self, size_t i, id win, SPT target,
                                 double amount);
void host_schedule_floating_frame(id self);
void host_link_cb(id self, SEL cmd, id link);
void host_sync_reveal_settle(id self);
void host_reveal_space(id self, SEL cmd, uint64_t space);
void sync_bottom_reveal_timer(id self);
void host_handle_sleep(id self);
void host_sleep_change(id self, unsigned bit, BOOL asleep);
void host_schedule_wake(id self);
void host_handle_window_event(MW *w, uint32_t type);
void host_restart_window_events(id self);

/* panel-status.c */
id host_surface_port(id map, pid_t pid);
void host_frame_global_menu(HS *s, id window, id view, CGRect cbounds,
                            uint32_t display, uint32_t d0);
void host_reposition_remote_tray(id self, id window);
id host_tray_layout_for(id self, double max_width);
id host_tray_layout(id self);
double host_status_total(id self);
BOOL host_send_status_command(id self, id port, const char *verb, id argument);
void host_layout_remote_menu(id self, id window, pid_t pid);
void host_layout_remote_tray(id self, id window);
void host_post_source_layouts(id self);
void host_post_status_layout(id self);
BOOL host_owner_exited(id self, pid_t pid);
BOOL host_can_attach_status(HS *s);
void host_status_items_changed(id self);
void host_read_tray_pixels(id self);
void host_reset_status_port(id host, pid_t pid, id port, BOOL watch);
void host_handle_status_control(id host, pid_t pid, const char *verb,
                                const char *argument);
void host_probe_status(id self, id app, BOOL accessory);
void host_watch_applets(id self);
void host_bind_popup_prepare(id view, MW *w, enum mkd_popup_surface kind);
void host_bind_popup_open(id view, MW *w, enum mkd_popup_surface kind);

/* panel-bootstrap.c */
void milestone(const char *name);
void host_need(int cond, const char *reason);
void host_stop_dock_session(HS *s);
void host_repair_dock(id self, id app);
void host_cancel_status_startup_watch(id self);
void host_schedule_post_ready(id self);
void host_bootstrap_adopt_start(id self);
void host_bootstrap_adopt_notice(id self);
void host_bootstrap_wait_pa(void);
void host_bootstrap_send_transport(void);
void host_bootstrap_adopt_events(id self);
void host_bootstrap_stop(id self);
void host_bootstrap_dealloc_weak(MW *w);
