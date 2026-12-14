/* Panel popup session coordinator: tracks active local and remote popups,
 * handles popup-state IPC and click replay across panel views.
 * Requires CoreGraphics/CoreGraphics.h, objc/runtime.h, stdint.h,
 * sys/types.h, and ../menubar/popup-session.h. */

enum mak4_popup_surface {
	MAK4_PS_NONE = 0,
	MAK4_PS_APP = 1,
	MAK4_PS_TRAY_LOCAL = 2,
	MAK4_PS_MENU = 3,
	MAK4_PS_TRAY = 4
};

struct mak4_active_popup {
	enum mak4_popup_surface kind;
	pid_t pid;
	uint64_t id;
	id port;
	int has_id;
};

struct mak4_panel_popup_target {
	int kind;
	int pad;
	uint64_t id;
	id view;
};

struct mak4_panel_popup_replay {
	int pending, kind;
	id window, target_view;
	CGPoint screen_pt;
	unsigned long btn, mods;
};

struct mak4_panel_popup_ops {
	int (*can_interact)(void *ctx);
	id (*hit_panel)(CGPoint pt, id *win_out, id *comp_out, void *ctx);
	int (*owns_view)(int kind, id view, void *ctx);
	void (*dismiss_remote)(enum mak4_popup_surface kind, pid_t pid,
	                       id port, void *ctx);
	void (*schedule_main)(const char *tag, void (^work)(void),
	                      void (^cleanup)(void), void *ctx);
	void (*retain)(void *ctx);
	void (*release)(void *ctx);
};

struct mak4_panel_popup {
	const struct mak4_panel_popup_ops *ops;
	void *ctx;
	struct mak4_active_popup active;
	pid_t last_pid;
	double last_closed_at, direct_click_ts, fwd_click_ts;
	struct mak4_popup_session session;
	struct mak4_panel_popup_target last_closed;
	struct mak4_panel_popup_replay replay;
	id session_menu;
	void *defer_tmr;
	uint64_t deferred_gen;
	pid_t deferred_pid;
};

void mak4_panel_popup_init(struct mak4_panel_popup *p,
                           const struct mak4_panel_popup_ops *ops, void *ctx);
void mak4_panel_popup_record_click(struct mak4_panel_popup *p, double ts);
void mak4_panel_popup_dismiss(struct mak4_panel_popup *p);
void mak4_panel_popup_teardown(struct mak4_panel_popup *p);
void mak4_panel_popup_prepare_click(struct mak4_panel_popup *p,
                                    enum mak4_popup_surface kind, pid_t pid);
void mak4_panel_popup_handle_state(struct mak4_panel_popup *p, id obj,
                                   pid_t verified_pid);
void mak4_panel_popup_owner_exited(struct mak4_panel_popup *p, pid_t pid);
int mak4_panel_popup_open_local(struct mak4_panel_popup *p,
                                enum mak4_popup_surface kind, uint64_t idv,
                                id view, double ev_ts);
