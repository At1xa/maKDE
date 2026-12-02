/* Panel popup session coordinator: tracks active local and remote popups,
 * handles popup-state IPC and click replay across panel views.
 * Requires CoreGraphics/CoreGraphics.h, objc/runtime.h, stdint.h,
 * sys/types.h, and ../menubar/popup-session.h. */

enum mkd_popup_surface {
	MKD_PS_NONE = 0,
	MKD_PS_APP = 1,
	MKD_PS_TRAY_LOCAL = 2,
	MKD_PS_MENU = 3,
	MKD_PS_TRAY = 4
};

struct mkd_active_popup {
	enum mkd_popup_surface kind;
	pid_t pid;
	uint64_t id;
	id port;
	int has_id;
};

struct mkd_panel_popup_target {
	int kind;
	int pad;
	uint64_t id;
	id view;
};

struct mkd_panel_popup_replay {
	int pending, kind;
	id window, target_view;
	CGPoint screen_pt;
	unsigned long btn, mods;
};

struct mkd_panel_popup_ops {
	int (*can_interact)(void *ctx);
	id (*hit_panel)(CGPoint pt, id *win_out, id *comp_out, void *ctx);
	int (*owns_view)(int kind, id view, void *ctx);
	void (*dismiss_remote)(enum mkd_popup_surface kind, pid_t pid,
	                       id port, void *ctx);
	void (*schedule_main)(const char *tag, void (^work)(void),
	                      void (^cleanup)(void), void *ctx);
	void (*retain)(void *ctx);
	void (*release)(void *ctx);
	void (*on_active_changed)(const struct mkd_active_popup *active,
	                          void *ctx);
};

struct mkd_panel_popup {
	const struct mkd_panel_popup_ops *ops;
	void *ctx;
	struct mkd_active_popup active;
	pid_t last_pid;
	double last_closed_at, direct_click_ts, fwd_click_ts;
	struct mkd_popup_session session;
	struct mkd_panel_popup_target last_closed;
	struct mkd_panel_popup_replay replay;
	id session_menu;
	void *defer_tmr;
	uint64_t deferred_gen;
};

void mkd_panel_popup_init(struct mkd_panel_popup *p,
                           const struct mkd_panel_popup_ops *ops, void *ctx);
void mkd_panel_popup_record_click(struct mkd_panel_popup *p, double ts);
void mkd_panel_popup_dismiss(struct mkd_panel_popup *p);
void mkd_panel_popup_teardown(struct mkd_panel_popup *p);
void mkd_panel_popup_prepare_click(struct mkd_panel_popup *p,
                                   enum mkd_popup_surface kind, pid_t pid,
                                   uint64_t idv);
void mkd_panel_popup_handle_state(struct mkd_panel_popup *p, id obj,
                                   pid_t verified_pid);
void mkd_panel_popup_owner_exited(struct mkd_panel_popup *p, pid_t pid);
int mkd_panel_popup_open_local(struct mkd_panel_popup *p,
                                enum mkd_popup_surface kind, uint64_t idv,
                                id view, double ev_ts);
