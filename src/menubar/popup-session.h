/* Reusable modal popup session. Requires CoreGraphics/CGGeometry.h,
 * objc/runtime.h and stddef.h. Main thread only. */

#define MAK4_POPUP_SESSION_TARGET_MAX 64

enum mak4_popup_hit {
	MAK4_POPUP_HIT_PASS = 0,
	MAK4_POPUP_HIT_SWITCH = 1,
	MAK4_POPUP_HIT_CANCEL = 2,
	MAK4_POPUP_HIT_CONSUME = 3,
	MAK4_POPUP_HIT_CANCEL_REPOST = 4,
};

union mak4_popup_target_buf {
	unsigned char bytes[MAK4_POPUP_SESSION_TARGET_MAX];
	void *align_ptr;
	double align_dbl;
	unsigned long long align_ull;
};

struct Mak4NativeEventCalls;

struct mak4_popup_session_ops {
	void (*present)(const void *target, void *ctx);
	id (*active_menu)(const void *target, void *ctx);
	int (*hit_panel)(CGPoint screen_pt, int down, unsigned long btn,
	                 double ts, void *next_target_out, void *ctx);
	int (*key_event)(id ev, void *next_target_out, void *ctx);
	void (*on_state)(int open, const void *target, void *ctx);
	int (*owns_menu)(id menu, void *ctx);
	void (*repost)(CGPoint screen_pt, unsigned long btn,
	               unsigned long mods, double ts, void *ctx);
};

struct mak4_popup_session {
	const struct mak4_popup_session_ops *ops;
	void *ctx;
	size_t target_size;
	union mak4_popup_target_buf cur, pend;
	void *tracker, *auto_menu, *wake_ev, *repost_ev;
	CGPoint repost_pt;
	unsigned long repost_btn, repost_mods;
	double opened_at, closed_at, repost_at, repost_ts;
	int active, has_pend, woken, cancelling, has_repost;
};

void mak4_popup_session_init(struct mak4_popup_session *s,
                             const struct mak4_popup_session_ops *ops,
                             size_t target_size, void *ctx);
void mak4_popup_session_open(struct mak4_popup_session *s, const void *target);
void mak4_popup_session_cancel(struct mak4_popup_session *s, int instant);
int mak4_popup_session_active(const struct mak4_popup_session *s);
int mak4_popup_session_has_pending(const struct mak4_popup_session *s);
void mak4_popup_session_clear_pending(struct mak4_popup_session *s);
double mak4_popup_session_opened_at(const struct mak4_popup_session *s);
double mak4_popup_session_closed_at(const struct mak4_popup_session *s);
const void *mak4_popup_session_current(const struct mak4_popup_session *s);
void mak4_popup_session_teardown(struct mak4_popup_session *s);
int mak4_popup_session_ready(const struct mak4_popup_session *s);
void mak4_popup_session_set_repost(void (*fn)(CGPoint, unsigned long,
                                              unsigned long, double, void *),
                                   void *ctx);
const struct Mak4NativeEventCalls *mak4_popup_session_events(void);
