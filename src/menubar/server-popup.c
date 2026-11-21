/* WindowServer popup-menu anchoring, hover filter, and switch hold.
 */
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../inject/calls.h"
#include "arm64-match.h"
#include "code-page.h"
#include "popup-place.h"
#include "popup-anchor-shm.h"
#include "server-popup-place.h"
#include "server-popup.h"
#include "server-sky.h"

#define F MKD_A64_EXACT
#define B MKD_A64_BRANCH
#define SFN(p) mkd_code_sign_fn(p)

enum {
	MAX_CHILD_WINS = 8,
	MAX_HELD_WINS = 8,
	ORDER_STACK_CAP = 32
};

typedef int (*order_list_fn)(void *, const uint32_t *, const int *,
                             const uint32_t *, uint32_t, int);
typedef void (*set_level_fn)(void *, void *, int, short);
typedef int (*shape_win_fn)(void *, void *, void *, int);
typedef int (*move_list_fn)(void *, const uint32_t *, uint32_t, void *, float,
                            float);
typedef void (*add_tap_fn)(void *, void *);
typedef void (*sign_send_fn)(void *, void *);
typedef void *(*win_by_id_fn)(uint32_t);
typedef void *(*conn_by_id_fn)(uint32_t);
typedef CGRect (*win_bounds_fn)(void *);
typedef CGRect (*reg_bounds_fn)(void *);
typedef int (*accum_group_fn)(void *, uint32_t *, int, int);
typedef void (*post_move_fn)(void *);
typedef void (*sched_move_fn)(void *, void *);
typedef void (*freeze_win_fn)(void *);
typedef void (*thaw_win_fn)(void *, int);
typedef void (*reg_retain_fn)(void *);
typedef void (*reg_release_fn)(void *);

enum {
	HK_ORD = 0,
	HK_LVL,
	HK_SHP,
	HK_MOV,
	HK_TAP,
	HK_SEND,
	HK_CNT
};

struct popup_hook {
	uint32_t *site;
	uint32_t orig[4];
	int orig_ok;
	void *page;
	void *cont;
	const void *handler;
	const char *err_pro;
};

struct held_win {
	uint32_t wid;
	int has_shape;
	int ordered_out;
	int frozen;
	void *r1;
	void *r2;
	int flags;
};

/* CGXOrderWindow+32..+64 -> bl CGXOrderWindowListSpaceSwitchOptions at +7. */
static const uint32_t ORD_PAT[8] = { 0xb81f43a1u, 0x29018be3u, 0xd10033a1u,
                                     0x910043e2u, 0x910033e3u, 0x52800024u,
                                     0x52800005u, 0x94000000u };
static const uint32_t ORD_MSK[8] = { F, F, F, F, F, F, F, B };

/* PKGWindowSetLevel+0..+56 -> bl CGXWindow::set_level_internal at +13. */
static const uint32_t LVL_PAT[14] = { 0xb9402028u, 0x6b02011fu, 0x54000041u,
                                      0xd65f03c0u, 0xd503237fu, 0xa9be4ff4u,
                                      0xa9017bfdu, 0x910043fdu, 0xaa0103f3u,
                                      0xaa0003f4u, 0x79c05023u, 0xaa0103e0u,
                                      0xaa1403e1u, 0x94000000u };
static const uint32_t LVL_MSK[14] = {
	F, F, F, F, F, F, F, F, F, F, F, F, F, B
};

/* PKGTransactionSetWindowShape+252..+312 -> bl CGXWindow::shape_window at +14.
 */
static const uint32_t SHP_PAT[15] = { 0x52800003u, 0x52800004u, 0x94000000u,
                                      0xb4fffd20u, 0xaa0003f4u, 0xf940c000u,
                                      0x94000000u, 0xf94007e0u, 0x94000000u,
                                      0xaa0003f3u, 0xaa1403e0u, 0xaa1303e1u,
                                      0xd2800002u, 0x52800003u, 0x94000000u };
static const uint32_t SHP_MSK[15] = { F, F, B, F, F, F, B, F,
                                      B, F, F, F, F, F, B };

/* PKGTransactionMoveWindowWithGroup+320..+384:
 *   +7  bl window_by_id
 *   +10 bl WSCurrentUntransformedWindowBounds
 *   +16 bl WSMoveWindowWithGroupByOffset
 */
static const uint32_t MOV_PAT[17] = { 0xaa1403e1u, 0x528000a2u, 0x52800223u,
                                      0x52800004u, 0x94000000u, 0xb4000180u,
                                      0xaa1403e0u, 0x94000000u, 0xaa0003f4u,
                                      0xf9400673u, 0x94000000u, 0x1e603900u,
                                      0x1e613921u, 0xaa1303e0u, 0xaa1403e1u,
                                      0xd2800002u, 0x94000000u };
static const uint32_t MOV_MSK[17] = { F, F, F, F, B, F, F, B, F,
                                      F, B, F, F, F, F, F, B };

/* CGXFilterEventToConnection+168..+220:
 *   -10 bl CGXConnectionForConnectionID (preceded by ldr w0, [x19, #0x7c])
 *   +9  b  add_event_to_tap
 *   +12 bl sign_event_for_connection_and_send
 */
static const uint32_t EVT_PAT[13] = { 0xf940a280u, 0xb4000120u, 0xaa1303e1u,
                                      0xa9417bfdu, 0xa8c24ff4u, 0xd50323ffu,
                                      0xca1e07d0u, 0xb6f00050u, 0xd4388e20u,
                                      0x14000000u, 0xaa1303e0u, 0xaa1403e1u,
                                      0x94000000u };
static const uint32_t EVT_MSK[13] = { F, F, F, F, F, F, F, F, F, B, F, F, B };

/* window_post_move_event */
static const uint32_t PMV_PAT[17] = { 0xd503237fu, 0x6dbb2bebu, 0x6d0123e9u,
                                      0xa90257f6u, 0xa9034ff4u, 0xa9047bfdu,
                                      0x910103fdu, 0xb4000780u, 0xaa0003f3u,
                                      0x39659408u, 0x36280728u, 0xaa1303e0u,
                                      0x94000000u, 0x370006c0u, 0xf9401a74u,
                                      0xb4000634u, 0xf940c260u };
static const uint32_t PMV_MSK[17] = { F, F, F, F, F, F, F, F, F,
                                      F, F, F, B, F, F, F, F };

/* WSWindowFreezeContent */
static const uint32_t FRZ_PAT[10] = { 0xd503237fu, 0xd10103ffu, 0xa9024ff4u,
                                      0xa9037bfdu, 0x9100c3fdu, 0xaa0003f3u,
                                      0x6f00e400u, 0x6f00e401u, 0x94000000u,
                                      0x36000500u };
static const uint32_t FRZ_MSK[10] = { F, F, F, F, F, F, F, F, B, F };

/* WSWindowThawContent */
static const uint32_t THW_PAT[12] = { 0xd503237fu, 0xd100c3ffu, 0xa9014ff4u,
                                      0xa9027bfdu, 0x910083fdu, 0xb40001a0u,
                                      0xaa0003f3u, 0xf944b008u, 0xb6180108u,
                                      0xf9424e69u, 0x925c350au, 0x924fcd4au };
static const uint32_t THW_MSK[12] = { F, F, F, F, F, F, F, F, F, F, F, F };

static int on_order_list(void *, const uint32_t *, const int *,
                         const uint32_t *, uint32_t, int);
static void on_set_level(void *, void *, int, short);
static int on_shape_window(void *, void *, void *, int);
static int on_move_list(void *, const uint32_t *, uint32_t, void *, float,
                        float);
static void on_add_event_to_tap(void *, void *);
static void on_sign_event_and_send(void *, void *);

static struct popup_hook hooks[HK_CNT] = {
	{ NULL,
	  { 0 },
	  0,
	  NULL,
	  NULL,
	  (const void *)on_order_list,
	  "SkyLight order-list prologue unavailable" },
	{ NULL,
	  { 0 },
	  0,
	  NULL,
	  NULL,
	  (const void *)on_set_level,
	  "SkyLight set-level prologue unavailable" },
	{ NULL,
	  { 0 },
	  0,
	  NULL,
	  NULL,
	  (const void *)on_shape_window,
	  "SkyLight shape-window prologue unavailable" },
	{ NULL,
	  { 0 },
	  0,
	  NULL,
	  NULL,
	  (const void *)on_move_list,
	  "SkyLight move-list prologue unavailable" },
	{ NULL,
	  { 0 },
	  0,
	  NULL,
	  NULL,
	  (const void *)on_add_event_to_tap,
	  "SkyLight tap-event prologue unavailable" },
	{ NULL,
	  { 0 },
	  0,
	  NULL,
	  NULL,
	  (const void *)on_sign_event_and_send,
	  "SkyLight send-event prologue unavailable" },
};

static win_by_id_fn fn_win_by_id;
static conn_by_id_fn fn_conn_by_id;
static win_bounds_fn fn_win_bounds;
static reg_bounds_fn fn_region_bounds;
static accum_group_fn fn_accum_group;
static post_move_fn fn_post_move;
static sched_move_fn fn_sched_move;
static freeze_win_fn fn_freeze;
static thaw_win_fn fn_thaw;
static reg_retain_fn fn_reg_retain;
static reg_release_fn fn_reg_release;
static volatile struct mkd_ws_popup_anchor *anchor_shm;
static uint64_t expired_anchor_seq;
static uintptr_t hook_tids[8];
static int hold_active;

static int
hook_enter(void)
{
	uintptr_t self = (uintptr_t)pthread_self();
	int i, slot = -1;

	for (i = 0; i < 8; i++) {
		uintptr_t v = __atomic_load_n(&hook_tids[i], __ATOMIC_ACQUIRE);
		if (v == self)
			return -1;
		if (!v && slot < 0)
			slot = i;
	}
	if (slot >= 0) {
		uintptr_t zero = 0;
		if (__atomic_compare_exchange_n(&hook_tids[slot], &zero, self,
		                                0, __ATOMIC_ACQ_REL,
		                                __ATOMIC_RELAXED))
			return slot;
	}
	for (i = 0; i < 8; i++) {
		uintptr_t zero = 0;
		if (__atomic_compare_exchange_n(&hook_tids[i], &zero, self, 0,
		                                __ATOMIC_ACQ_REL,
		                                __ATOMIC_RELAXED))
			return i;
	}
	return -1;
}

static void
hook_leave(int slot)
{
	if (slot >= 0 && slot < 8)
		__atomic_store_n(&hook_tids[slot], 0, __ATOMIC_RELEASE);
}

static struct {
	uint64_t seq;
	int32_t pid;
	int32_t valid;
	CGRect rect;
} vis_box;

static pthread_mutex_t popup_mu = PTHREAD_MUTEX_INITIALIZER;

static struct {
	uint64_t seq;
	uint64_t root_seq;
	uint64_t root_ordered_seq;
	int32_t pid;
	uint32_t root_wid;
	uint32_t child_wids[MAX_CHILD_WINS];
	int nchildren;
	CGPoint root_target;
	CGSize root_size;
} active_popup;

struct popup_snap {
	uint64_t root_seq;
	uint64_t root_ordered_seq;
	uint32_t root_wid;
	uint32_t child_wids[MAX_CHILD_WINS];
	int nchildren;
	CGPoint root_target;
	CGSize root_size;
};

static struct {
	pthread_mutex_t mu;
	uint64_t gen;
	int32_t pid;
	int count;
	struct held_win w[MAX_HELD_WINS];
	dispatch_source_t timer;
} sw_hold = { .mu = PTHREAD_MUTEX_INITIALIZER };

static void
vis_box_set_locked(int32_t pid, int32_t valid, CGRect rect)
{
	uint64_t s = __atomic_load_n(&vis_box.seq, __ATOMIC_RELAXED);

	s = (s & ~1ULL) + 1ULL;
	__atomic_store_n(&vis_box.seq, s, __ATOMIC_RELEASE);
	__atomic_thread_fence(__ATOMIC_RELEASE);
	vis_box.pid = pid;
	__atomic_store_n(&vis_box.valid, valid, __ATOMIC_RELAXED);
	vis_box.rect = rect;
	__atomic_store_n(&vis_box.seq, s + 1ULL, __ATOMIC_RELEASE);
}

static void
popup_snap_read(struct popup_snap *s)
{
	pthread_mutex_lock(&popup_mu);
	s->root_seq = active_popup.root_seq;
	s->root_ordered_seq = active_popup.root_ordered_seq;
	s->root_wid = active_popup.root_wid;
	s->nchildren = active_popup.nchildren;
	if (s->nchildren > 0)
		memcpy(s->child_wids, active_popup.child_wids,
		       (size_t)s->nchildren * sizeof(*s->child_wids));
	s->root_target = active_popup.root_target;
	s->root_size = active_popup.root_size;
	pthread_mutex_unlock(&popup_mu);
}

static int
snap_has_child(const struct popup_snap *s, uint32_t wid)
{
	int i;

	for (i = 0; i < s->nchildren; i++)
		if (s->child_wids[i] == wid)
			return 1;
	return 0;
}

static int
vis_box_read(int32_t *pid, int32_t *valid, CGRect *rect)
{
	uint64_t s0, s1;
	int tries;

	for (tries = 0; tries < 4; tries++) {
		s0 = __atomic_load_n(&vis_box.seq, __ATOMIC_ACQUIRE);
		if (s0 & 1ULL)
			continue;
		*pid = vis_box.pid;
		*valid = __atomic_load_n(&vis_box.valid, __ATOMIC_RELAXED);
		*rect = vis_box.rect;
		__atomic_thread_fence(__ATOMIC_ACQUIRE);
		s1 = __atomic_load_n(&vis_box.seq, __ATOMIC_RELAXED);
		if (s0 == s1)
			return 1;
	}
	return 0;
}

static uint32_t
win_id_of(void *win)
{
	uint32_t wid = 0;

	if (win)
		memcpy(&wid, win, sizeof(wid));
	return wid;
}

static void *
win_owner_of(void *win)
{
	void *owner = NULL;

	if (win)
		memcpy(&owner, (const char *)win + 0x30, sizeof(owner));
	return owner;
}

static int
win_is_menu_for_pid(void *win, int32_t pid, void **owner_out)
{
	void *owner = NULL;
	int32_t level = 0, wpid = 0;

	if (!win)
		return 0;
	memcpy(&level, (const char *)win + 0x20, sizeof(level));
	if (level != 101)
		return 0;
	owner = win_owner_of(win);
	if (!owner)
		return 0;
	memcpy(&wpid, (const char *)owner + 0x268, sizeof(wpid));
	if (wpid != pid)
		return 0;
	if (owner_out)
		*owner_out = owner;
	return 1;
}

static void
reg_drop(void *r)
{
	if (r && fn_reg_release)
		fn_reg_release(r);
}

static void
release_held_entries(struct held_win *list, int count, int order_out,
                     void *conn)
{
	int i;

	for (i = 0; i < count; i++) {
		void *win = fn_win_by_id ? fn_win_by_id(list[i].wid) : NULL;

		if (win && list[i].has_shape && hooks[HK_SHP].cont)
			((shape_win_fn)hooks[HK_SHP].cont)(
				win, list[i].r1, list[i].r2, list[i].flags);
		if (win && list[i].frozen && fn_thaw)
			fn_thaw(win, 1);
		if (win && order_out && list[i].ordered_out &&
		    hooks[HK_ORD].cont) {
			void *owner = win_owner_of(win);
			void *c = owner ? owner : conn;

			if (c) {
				int zop = 0;
				uint32_t zrel = 0;

				((order_list_fn)hooks[HK_ORD].cont)(
					c, &list[i].wid, &zop, &zrel, 1, 0);
			}
		}
		reg_drop(list[i].r1);
		reg_drop(list[i].r2);
	}
}

static void
hold_disarm_timer_locked(void)
{
	if (sw_hold.timer)
		dispatch_source_set_timer(sw_hold.timer, DISPATCH_TIME_FOREVER,
		                          DISPATCH_TIME_FOREVER, 0);
}

static void
reset_active_popup_locked(void)
{
	active_popup.seq = 0;
	active_popup.root_seq = 0;
	active_popup.root_ordered_seq = 0;
	__atomic_store_n(&active_popup.pid, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&active_popup.root_wid, 0, __ATOMIC_RELAXED);
	active_popup.nchildren = 0;
	active_popup.root_target = CGPointZero;
	active_popup.root_size = CGSizeZero;
	vis_box_set_locked(0, 0, CGRectZero);
}

static void
reset_active_popup(void)
{
	pthread_mutex_lock(&popup_mu);
	reset_active_popup_locked();
	pthread_mutex_unlock(&popup_mu);
}

static void
hold_flush_all(int order_out)
{
	struct held_win local[MAX_HELD_WINS];
	int n, i;

	if (!__atomic_load_n(&hold_active, __ATOMIC_ACQUIRE))
		return;
	pthread_mutex_lock(&sw_hold.mu);
	n = sw_hold.count;
	if (n > 0)
		memcpy(local, sw_hold.w, (size_t)n * sizeof(*local));
	sw_hold.count = 0;
	sw_hold.pid = 0;
	sw_hold.gen++;
	hold_disarm_timer_locked();
	__atomic_store_n(&hold_active, 0, __ATOMIC_RELEASE);
	pthread_mutex_unlock(&sw_hold.mu);
	if (n > 0) {
		if (order_out) {
			pthread_mutex_lock(&popup_mu);
			if (active_popup.root_wid) {
				for (i = 0; i < n; i++) {
					if (local[i].wid ==
					    active_popup.root_wid) {
						reset_active_popup_locked();
						break;
					}
				}
			}
			pthread_mutex_unlock(&popup_mu);
		}
		release_held_entries(local, n, order_out, NULL);
	}
}

static void
hold_timer_fired(void *ctx)
{
	(void)ctx;
	hold_flush_all(1);
}

static void
hold_arm_timer_locked(void)
{
	if (!sw_hold.timer) {
		dispatch_source_t t =
			dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0,
			                       0, dispatch_get_main_queue());

		if (!t)
			return;
		dispatch_group_enter(mkd_calls());
		dispatch_source_set_event_handler_f(t, hold_timer_fired);
		dispatch_source_set_cancel_handler(t, ^{
		  dispatch_release(t);
		  dispatch_group_leave(mkd_calls());
		});
		sw_hold.timer = t;
		dispatch_resume(t);
	}
	dispatch_source_set_timer(
		sw_hold.timer,
		dispatch_time(DISPATCH_TIME_NOW,
		              (int64_t)MKD_POPUP_HOLD_MS * NSEC_PER_MSEC),
		DISPATCH_TIME_FOREVER, 5LL * NSEC_PER_MSEC);
}

static void
hold_destroy_timer(void)
{
	dispatch_source_t t;

	pthread_mutex_lock(&sw_hold.mu);
	t = sw_hold.timer;
	sw_hold.timer = NULL;
	pthread_mutex_unlock(&sw_hold.mu);
	if (t)
		dispatch_source_cancel(t);
}

static void
hold_add_win(int32_t pid, uint32_t wid, int ordered_out)
{
	void *win = wid && fn_win_by_id ? fn_win_by_id(wid) : NULL;
	uint64_t my_gen = 0;
	int i, added = 0, still_held = 0;

	if (!win || !fn_freeze || !fn_thaw)
		return;
	pthread_mutex_lock(&sw_hold.mu);
	if (sw_hold.pid && sw_hold.pid != pid) {
		pthread_mutex_unlock(&sw_hold.mu);
		hold_flush_all(1);
		pthread_mutex_lock(&sw_hold.mu);
	}
	for (i = 0; i < sw_hold.count; i++) {
		if (sw_hold.w[i].wid == wid) {
			if (ordered_out)
				sw_hold.w[i].ordered_out = 1;
			hold_arm_timer_locked();
			pthread_mutex_unlock(&sw_hold.mu);
			return;
		}
	}
	if (sw_hold.count < MAX_HELD_WINS) {
		sw_hold.pid = pid;
		sw_hold.w[sw_hold.count++] =
			(struct held_win){ wid,  0, ordered_out, 0, NULL,
			                   NULL, 0 };
		my_gen = sw_hold.gen;
		__atomic_store_n(&hold_active, 1, __ATOMIC_RELEASE);
		hold_arm_timer_locked();
		added = 1;
	}
	pthread_mutex_unlock(&sw_hold.mu);
	if (added) {
		fn_freeze(win);
		pthread_mutex_lock(&sw_hold.mu);
		if (sw_hold.gen == my_gen) {
			for (i = 0; i < sw_hold.count; i++) {
				if (sw_hold.w[i].wid == wid) {
					sw_hold.w[i].frozen = 1;
					still_held = 1;
					break;
				}
			}
		}
		pthread_mutex_unlock(&sw_hold.mu);
		if (!still_held)
			fn_thaw(win, 1);
	}
}

static int
wid_is_held_locked(uint32_t wid)
{
	int i;

	for (i = 0; i < sw_hold.count; i++)
		if (sw_hold.w[i].wid == wid)
			return 1;
	return 0;
}

static void
reset_active_root_locked(void)
{
	__atomic_store_n(&active_popup.root_wid, 0, __ATOMIC_RELAXED);
	active_popup.root_seq = 0;
	active_popup.root_ordered_seq = 0;
	active_popup.nchildren = 0;
}

static int
popup_hooks_idle(void)
{
	const volatile struct mkd_ws_popup_anchor *shm =
		__atomic_load_n(&anchor_shm, __ATOMIC_ACQUIRE);
	uint64_t seq = shm ? __atomic_load_n(&shm->seq, __ATOMIC_ACQUIRE) : 0;

	if (seq &&
	    seq != __atomic_load_n(&expired_anchor_seq, __ATOMIC_ACQUIRE))
		return 0;
	if (__atomic_load_n(&hold_active, __ATOMIC_ACQUIRE) ||
	    __atomic_load_n(&vis_box.valid, __ATOMIC_RELAXED))
		return 0;
	return !__atomic_load_n(&active_popup.pid, __ATOMIC_RELAXED) &&
	       !__atomic_load_n(&active_popup.root_wid, __ATOMIC_RELAXED);
}

static void
clear_active_if_set(void)
{
	if (__atomic_load_n(&active_popup.pid, __ATOMIC_RELAXED) ||
	    __atomic_load_n(&active_popup.root_wid, __ATOMIC_RELAXED) ||
	    __atomic_load_n(&vis_box.valid, __ATOMIC_RELAXED) ||
	    __atomic_load_n(&hold_active, __ATOMIC_ACQUIRE)) {
		reset_active_popup();
		hold_flush_all(1);
	}
}

static int
anchor_read_active(struct mkd_ws_popup_anchor *a, uint64_t *now_out)
{
	const volatile struct mkd_ws_popup_anchor *shm =
		__atomic_load_n(&anchor_shm, __ATOMIC_ACQUIRE);
	uint64_t cur_seq, now;
	int flush_hold = 0;

	if (!shm)
		return 0;
	cur_seq = __atomic_load_n(&shm->seq, __ATOMIC_ACQUIRE);
	if (!cur_seq || cur_seq == __atomic_load_n(&expired_anchor_seq,
	                                           __ATOMIC_ACQUIRE)) {
		clear_active_if_set();
		return 0;
	}
	if (!mkd_ws_popup_anchor_read(shm, a))
		return 0;
	if (a->pid <= 0) {
		clear_active_if_set();
		return 0;
	}
	now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
	if (now > a->deadline_ns) {
		__atomic_store_n(&expired_anchor_seq, a->seq,
		                 __ATOMIC_RELEASE);
		clear_active_if_set();
		return 0;
	}
	pthread_mutex_lock(&popup_mu);
	if (active_popup.pid != a->pid) {
		reset_active_popup_locked();
		__atomic_store_n(&active_popup.pid, a->pid, __ATOMIC_RELAXED);
		active_popup.seq = a->seq;
		flush_hold = 1;
	} else if (active_popup.seq != a->seq) {
		active_popup.root_seq = 0;
		active_popup.root_ordered_seq = 0;
		active_popup.seq = a->seq;
	}
	pthread_mutex_unlock(&popup_mu);
	if (flush_hold)
		hold_flush_all(1);
	if (now_out)
		*now_out = now;
	return 1;
}

static void
post_move_now(void *win)
{
	if (!win)
		return;
	if (fn_sched_move)
		fn_sched_move(win, NULL);
	if (fn_post_move)
		fn_post_move(win);
}

static void
move_single_win(void *conn, void *win, uint32_t wid, double dx, double dy,
                int post)
{
	move_list_fn orig = (move_list_fn)hooks[HK_MOV].cont;

	if (!orig || !win || !wid)
		return;
	if (fabs(dx) < 0.5 && fabs(dy) < 0.5)
		return;
	orig(conn, &wid, 1, NULL, (float)dx, (float)dy);
	if (post)
		post_move_now(win);
}

static struct PopupMargin
win_margin(void *win, CGRect sh)
{
	struct PopupMargin m = { 0 };
	void *ev_reg = NULL;
	CGRect ev;

	if (!win || !fn_region_bounds)
		return m;
	memcpy(&ev_reg, (const char *)win + 0x110, sizeof(ev_reg));
	if (!ev_reg)
		return m;
	ev = fn_region_bounds(ev_reg);
	if (ev.size.width < 20.0 || ev.size.height < 20.0 ||
	    ev.origin.x < -1.0 || ev.origin.y < -1.0 ||
	    CGRectGetMaxX(ev) > sh.size.width + 1.0 ||
	    CGRectGetMaxY(ev) > sh.size.height + 1.0)
		return m;
	m.left = fmax(0.0, ev.origin.x);
	m.top = fmax(0.0, ev.origin.y);
	m.right = fmax(0.0, sh.size.width - CGRectGetMaxX(ev));
	m.bottom = fmax(0.0, sh.size.height - CGRectGetMaxY(ev));
	return m;
}

static void
align_child_win(void *conn, void *cwin, uint32_t cwid, int post,
                CGPoint root_target, CGSize root_size)
{
	CGRect cb;
	double px, py, tx, ty;

	if (!cwin || !cwid || root_size.width < 20.0 ||
	    root_size.height < 20.0)
		return;
	cb = fn_win_bounds(cwin);
	if (cb.size.width < 20.0 || cb.size.height < 20.0)
		return;
	px = floor((cb.size.width - root_size.width) * 0.5 + 0.5);
	py = floor((cb.size.height - root_size.height) * 0.5 + 0.5);
	tx = root_target.x - px;
	ty = root_target.y - py;
	move_single_win(conn, cwin, cwid, tx - cb.origin.x, ty - cb.origin.y,
	                post);
}

static void
anchor_place_win(void *conn, void *win, const struct mkd_ws_popup_anchor *a,
                 int ordering, const uint32_t *pre_grp, int pre_ng)
{
	void *owner = NULL;
	uint32_t wid = win_id_of(win), grp[16];
	const uint32_t *gptr;
	struct popup_snap ps;
	CGRect b, vr;
	struct PopupMargin m;
	CGPoint target;
	int ng, k, held = 0;

	if (!wid || !win_is_menu_for_pid(win, a->pid, &owner))
		return;
	if (__atomic_load_n(&hold_active, __ATOMIC_ACQUIRE)) {
		pthread_mutex_lock(&sw_hold.mu);
		held = wid_is_held_locked(wid);
		pthread_mutex_unlock(&sw_hold.mu);
		if (held)
			return;
	}
	b = fn_win_bounds(win);
	if (b.size.width < 20.0 || b.size.height < 20.0)
		return;
	popup_snap_read(&ps);
	if (ps.root_wid && snap_has_child(&ps, wid)) {
		align_child_win(conn ? conn : owner, win, wid, !ordering,
		                ps.root_target, ps.root_size);
		return;
	}
	if (pre_ng >= 0) {
		gptr = pre_grp;
		ng = pre_ng;
	} else {
		gptr = grp;
		ng = fn_accum_group ? fn_accum_group(win, grp, 0, 16) : 0;
	}
	if (ps.root_wid && wid != ps.root_wid) {
		int parent_of_root = 0, root_held = 0;

		if (ordering) {
			if (ps.root_ordered_seq == a->seq) {
				if (ng > 1) {
					for (k = 0; k < ng; k++) {
						if (gptr[k] == ps.root_wid) {
							parent_of_root = 1;
							break;
						}
					}
				}
				if (!parent_of_root)
					return;
			}
		} else if (ps.root_seq == a->seq) {
			return;
		} else {
			if (__atomic_load_n(&hold_active, __ATOMIC_ACQUIRE)) {
				pthread_mutex_lock(&sw_hold.mu);
				root_held = wid_is_held_locked(ps.root_wid);
				pthread_mutex_unlock(&sw_hold.mu);
			}
			if (!root_held)
				return;
		}
	}
	m = win_margin(win, b);
	target = mkd_ws_popup_place(a, b.size, m);
	vr = CGRectMake(target.x + m.left, target.y + m.top,
	                fmax(0.0, b.size.width - m.left - m.right),
	                fmax(0.0, b.size.height - m.top - m.bottom));
	pthread_mutex_lock(&popup_mu);
	__atomic_store_n(&active_popup.root_wid, wid, __ATOMIC_RELAXED);
	active_popup.root_seq = a->seq;
	if (ordering)
		active_popup.root_ordered_seq = a->seq;
	active_popup.root_target = target;
	active_popup.root_size = b.size;
	active_popup.nchildren = 0;
	for (k = 0; k < ng; k++) {
		if (!gptr[k] || gptr[k] == wid)
			continue;
		if (active_popup.nchildren < MAX_CHILD_WINS)
			active_popup.child_wids[active_popup.nchildren++] =
				gptr[k];
	}
	vis_box_set_locked(a->pid, 1, vr);
	pthread_mutex_unlock(&popup_mu);
	move_single_win(conn ? conn : owner, win, wid, target.x - b.origin.x,
	                target.y - b.origin.y, !ordering);
	for (k = 0; k < ng; k++) {
		void *cwin;

		if (!gptr[k] || gptr[k] == wid)
			continue;
		cwin = fn_win_by_id ? fn_win_by_id(gptr[k]) : NULL;
		if (cwin && win_is_menu_for_pid(cwin, a->pid, NULL))
			align_child_win(conn ? conn : owner, cwin, gptr[k],
			                !ordering, target, b.size);
	}
}

static int
filter_switch_hold(const struct mkd_ws_popup_anchor *a, uint64_t now,
                   const struct popup_snap *ps, const uint32_t *wids,
                   const int *ops, const uint32_t *rel_wids, uint32_t count,
                   uint32_t *fwids, int *fops, uint32_t *frel)
{
	int can_hold = a && a->pid > 0 && a->switching &&
	               now < a->hold_deadline_ns && fn_freeze && fn_thaw &&
	               ps->root_wid;
	uint32_t out = 0, i;
	int held_any = 0, k;

	for (i = 0; i < count; i++) {
		if (can_hold && ops[i] == 0 && wids[i] &&
		    (wids[i] == ps->root_wid || snap_has_child(ps, wids[i])) &&
		    win_is_menu_for_pid(fn_win_by_id ? fn_win_by_id(wids[i]) :
		                                       NULL,
		                        a->pid, NULL)) {
			hold_add_win(a->pid, wids[i], 1);
			held_any = 1;
			continue;
		}
		fwids[out] = wids[i];
		fops[out] = ops[i];
		frel[out] = rel_wids[i];
		out++;
	}
	if (held_any)
		for (k = 0; k < ps->nchildren; k++)
			hold_add_win(a->pid, ps->child_wids[k], 0);
	return (int)out;
}

static int
match_held_reused(const uint32_t *wids, const int *ops, uint32_t count,
                  int32_t hpid, const struct held_win *local, int n,
                  uint8_t *rmask)
{
	uint32_t grp[16];
	uint32_t i;
	int matched = 0, k, ng, j;

	memset(rmask, 0, (size_t)n);
	for (i = 0; i < count; i++) {
		void *win;

		if (!wids[i] || ops[i] == 0)
			continue;
		win = fn_win_by_id(wids[i]);
		if (!win_is_menu_for_pid(win, hpid, NULL))
			continue;
		matched = 1;
		for (k = 0; k < n; k++)
			if (local[k].wid == wids[i])
				rmask[k] = 1;
		if (!fn_accum_group)
			continue;
		ng = fn_accum_group(win, grp, 0, 16);
		for (j = 0; j < ng; j++)
			for (k = 0; k < n; k++)
				if (local[k].wid == grp[j])
					rmask[k] = 1;
	}
	return matched;
}

static int
on_order_list(void *conn, const uint32_t *wids, const int *ops,
              const uint32_t *rel_wids, uint32_t count, int space_switch)
{
	struct held_win stale[MAX_HELD_WINS];
	int nst = 0;
	uint32_t sw[ORDER_STACK_CAP], sr[ORDER_STACK_CAP];
	uint32_t *fw = (uint32_t *)(uintptr_t)wids;
	uint32_t *fr = (uint32_t *)(uintptr_t)rel_wids;
	uint32_t post_wids[1 + MAX_CHILD_WINS];
	int so[ORDER_STACK_CAP], *fo = (int *)(uintptr_t)ops;
	int fcnt = (int)count, rc, n_post = 0, aok = 0, hslot = -1;
	struct mkd_ws_popup_anchor a;
	uint64_t now = 0;
	uint32_t i;

	dispatch_group_enter(mkd_calls());
	if (!wids || !ops || !rel_wids || !count || !fn_win_by_id ||
	    !fn_win_bounds || popup_hooks_idle() || (hslot = hook_enter()) < 0) {
		rc = ((order_list_fn)hooks[HK_ORD].cont)(
			conn, wids, ops, rel_wids, count, space_switch);
		dispatch_group_leave(mkd_calls());
		return rc;
	}
	aok = anchor_read_active(&a, &now);
	if (__atomic_load_n(&hold_active, __ATOMIC_ACQUIRE)) {
		/* Peek whether incoming op!=0 triggers a thaw/stale list. */
		struct held_win local[MAX_HELD_WINS], reused[MAX_HELD_WINS];
		uint8_t rmask[MAX_HELD_WINS] = { 0 };
		int n = 0, nre = 0, matched = 0, hpid = 0, k;

		pthread_mutex_lock(&sw_hold.mu);
		if (sw_hold.count > 0) {
			hpid = sw_hold.pid;
			n = sw_hold.count;
			memcpy(local, sw_hold.w, (size_t)n * sizeof(*local));
		}
		pthread_mutex_unlock(&sw_hold.mu);
		if (n > 0 && hpid > 0)
			matched = match_held_reused(wids, ops, count, hpid,
			                            local, n, rmask);
		if (matched) {
			int changed = 0;

			pthread_mutex_lock(&sw_hold.mu);
			if (sw_hold.pid == hpid && sw_hold.count > 0) {
				changed = (sw_hold.count != n);
				n = sw_hold.count;
				memcpy(local, sw_hold.w,
				       (size_t)n * sizeof(*local));
				sw_hold.count = 0;
				sw_hold.pid = 0;
				sw_hold.gen++;
				hold_disarm_timer_locked();
				__atomic_store_n(&hold_active, 0,
				                 __ATOMIC_RELEASE);
			} else {
				n = 0;
			}
			pthread_mutex_unlock(&sw_hold.mu);
			if (n > 0 && changed)
				(void)match_held_reused(wids, ops, count, hpid,
				                        local, n, rmask);
			for (k = 0; k < n; k++) {
				if (rmask[k] || !local[k].ordered_out)
					reused[nre++] = local[k];
				else
					stale[nst++] = local[k];
			}
			if (nst > 0) {
				pthread_mutex_lock(&popup_mu);
				for (k = 0; k < nst && active_popup.root_wid;
				     k++) {
					if (stale[k].wid ==
					    active_popup.root_wid)
						reset_active_root_locked();
				}
				pthread_mutex_unlock(&popup_mu);
			}
			if (nre > 0)
				release_held_entries(reused, nre, 0, conn);
		}
	}
	if (aok && a.switching && now < a.hold_deadline_ns && fn_freeze &&
	    fn_thaw) {
		struct popup_snap ps;

		popup_snap_read(&ps);
		if (ps.root_wid) {
			int has_order_in = 0;

			for (i = 0; i < count; i++) {
				if (wids[i] && ops[i] != 0 &&
				    win_is_menu_for_pid(fn_win_by_id(wids[i]),
				                        a.pid, NULL)) {
					has_order_in = 1;
					break;
				}
			}
			if (!has_order_in) {
				fw = count > ORDER_STACK_CAP ?
				             malloc(count * sizeof(*fw)) :
				             sw;
				fo = count > ORDER_STACK_CAP ?
				             malloc(count * sizeof(*fo)) :
				             so;
				fr = count > ORDER_STACK_CAP ?
				             malloc(count * sizeof(*fr)) :
				             sr;
				if (fw && fo && fr) {
					fcnt = filter_switch_hold(
						&a, now, &ps, wids, ops,
						rel_wids, count, fw, fo, fr);
				} else {
					if (fw != sw)
						free(fw);
					if (fo != so)
						free(fo);
					if (fr != sr)
						free(fr);
					fw = (uint32_t *)(uintptr_t)wids;
					fo = (int *)(uintptr_t)ops;
					fr = (uint32_t *)(uintptr_t)rel_wids;
					fcnt = (int)count;
				}
			}
		}
	}
	if (fcnt > 0 &&
	    __atomic_load_n(&active_popup.root_wid, __ATOMIC_RELAXED)) {
		pthread_mutex_lock(&popup_mu);
		for (i = 0; (int)i < fcnt && active_popup.root_wid; i++) {
			if (fw[i] && fo[i] == 0 &&
			    fw[i] == active_popup.root_wid) {
				reset_active_root_locked();
				vis_box_set_locked(0, 0, CGRectZero);
			}
		}
		pthread_mutex_unlock(&popup_mu);
	}
	if (aok) {
		struct {
			void *w;
			uint32_t g0;
			int ng;
		} solo[ORDER_STACK_CAP];
		int nsolo = 0, s;

		for (i = 0; (int)i < fcnt; i++) {
			uint32_t grp[16];
			void *w;
			int ng;

			if (!fw[i] || fo[i] == 0 ||
			    !(w = fn_win_by_id(fw[i])) ||
			    !win_is_menu_for_pid(w, a.pid, NULL))
				continue;
			ng = fn_accum_group ? fn_accum_group(w, grp, 0, 16) :
			                      0;
			if (ng > 1) {
				anchor_place_win(conn, w, &a, 1, grp, ng);
			} else if (nsolo < ORDER_STACK_CAP) {
				solo[nsolo].w = w;
				solo[nsolo].g0 = ng > 0 ? grp[0] : 0;
				solo[nsolo].ng = ng;
				nsolo++;
			} else {
				anchor_place_win(conn, w, &a, 1, grp, ng);
			}
		}
		for (s = 0; s < nsolo; s++)
			anchor_place_win(conn, solo[s].w, &a, 1, &solo[s].g0,
			                 solo[s].ng);
	}
	if (aok) {
		struct popup_snap ps;

		popup_snap_read(&ps);
		if (ps.root_wid) {
			int ordered_popup = 0;

			for (i = 0; (int)i < fcnt; i++) {
				if (fw[i] && fo[i] != 0 &&
				    (fw[i] == ps.root_wid ||
				     snap_has_child(&ps, fw[i]))) {
					ordered_popup = 1;
					break;
				}
			}
			if (ordered_popup) {
				post_wids[n_post++] = ps.root_wid;
				for (i = 0; (int)i < ps.nchildren &&
				            n_post < 1 + MAX_CHILD_WINS;
				     i++)
					post_wids[n_post++] = ps.child_wids[i];
			}
		}
	}
	rc = fcnt > 0 ? ((order_list_fn)hooks[HK_ORD].cont)(conn, fw, fo, fr,
	                                                    (uint32_t)fcnt,
	                                                    space_switch) :
	                0;
	for (i = 0; (int)i < n_post; i++)
		post_move_now(fn_win_by_id(post_wids[i]));
	if (fw != sw && fw != wids)
		free(fw);
	if (fo != so && fo != ops)
		free(fo);
	if (fr != sr && fr != rel_wids)
		free(fr);
	if (nst > 0)
		release_held_entries(stale, nst, 1, conn);
	hook_leave(hslot);
	dispatch_group_leave(mkd_calls());
	return rc;
}

static void
on_set_level(void *win, void *conn, int level, short sublevel)
{
	dispatch_group_enter(mkd_calls());
	((set_level_fn)hooks[HK_LVL].cont)(win, conn, level, sublevel);
	if (level == 101 && win && fn_win_bounds && !popup_hooks_idle()) {
		int hslot = hook_enter();
		if (hslot >= 0) {
			struct mkd_ws_popup_anchor a;

			if (anchor_read_active(&a, NULL))
				anchor_place_win(conn, win, &a, 0, NULL, -1);
			hook_leave(hslot);
		}
	}
	dispatch_group_leave(mkd_calls());
}

static int
on_shape_window(void *win, void *r1, void *r2, int flags)
{
	int rc;

	dispatch_group_enter(mkd_calls());
	if (win && __atomic_load_n(&hold_active, __ATOMIC_ACQUIRE)) {
		uint32_t wid = win_id_of(win);
		int i, deferred = 0;
		void *old1 = NULL, *old2 = NULL;

		pthread_mutex_lock(&sw_hold.mu);
		for (i = 0; i < sw_hold.count; i++) {
			if (sw_hold.w[i].wid == wid) {
				old1 = sw_hold.w[i].r1;
				old2 = sw_hold.w[i].r2;
				if (r1 && fn_reg_retain)
					fn_reg_retain(r1);
				if (r2 && fn_reg_retain)
					fn_reg_retain(r2);
				sw_hold.w[i].r1 = r1;
				sw_hold.w[i].r2 = r2;
				sw_hold.w[i].flags = flags;
				sw_hold.w[i].has_shape = 1;
				deferred = 1;
				break;
			}
		}
		pthread_mutex_unlock(&sw_hold.mu);
		if (deferred) {
			reg_drop(old1);
			reg_drop(old2);
			dispatch_group_leave(mkd_calls());
			return 0;
		}
	}
	rc = ((shape_win_fn)hooks[HK_SHP].cont)(win, r1, r2, flags);
	if (win && fn_win_bounds && !popup_hooks_idle()) {
		int hslot = hook_enter();
		if (hslot >= 0) {
			struct mkd_ws_popup_anchor a;

			if (anchor_read_active(&a, NULL))
				anchor_place_win(NULL, win, &a, 0, NULL, -1);
			hook_leave(hslot);
		}
	}
	dispatch_group_leave(mkd_calls());
	return rc;
}

static int
on_move_list(void *conn, const uint32_t *wids, uint32_t count, void *extra,
             float dx, float dy)
{
	int r;

	dispatch_group_enter(mkd_calls());
	r = ((move_list_fn)hooks[HK_MOV].cont)(conn, wids, count, extra, dx,
	                                       dy);
	if (wids && count > 0 && fn_win_by_id && fn_win_bounds &&
	    !popup_hooks_idle()) {
		int hslot = hook_enter();
		if (hslot >= 0) {
			struct mkd_ws_popup_anchor a;
			uint32_t i;

			if (anchor_read_active(&a, NULL)) {
				for (i = 0; i < count; i++) {
					if (!wids[i])
						continue;
					anchor_place_win(conn,
					                 fn_win_by_id(wids[i]),
					                 &a, 0, NULL, -1);
				}
			}
			hook_leave(hslot);
		}
	}
	dispatch_group_leave(mkd_calls());
	return r;
}

static int
ev_is_hover_type(void *ev)
{
	uint32_t type = 0;

	if (!ev)
		return 0;
	memcpy(&type, (const char *)ev + 0x08, sizeof(type));
	return type == 5u || type == 6u || type == 7u;
}

static int
should_suppress_panel_hover(void *ev, int32_t pid)
{
	const volatile struct mkd_ws_popup_anchor *shm =
		__atomic_load_n(&anchor_shm, __ATOMIC_ACQUIRE);
	double xy[2] = { 0 };
	struct mkd_ws_popup_anchor a;
	uint64_t now;
	int32_t vb_pid = 0, vb_valid = 0;
	CGRect vb_rect = CGRectZero;

	if (!ev || pid <= 0 || !shm)
		return 0;
	if (!mkd_ws_popup_anchor_read(shm, &a) || a.pid != pid ||
	    a.panel_w <= 0.0 || a.panel_h <= 0.0)
		return 0;
	now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
	if (now > a.deadline_ns) {
		__atomic_store_n(&expired_anchor_seq, a.seq, __ATOMIC_RELEASE);
		return 0;
	}
	memcpy(xy, (const char *)ev + 0x10, sizeof(xy));
	if (xy[0] < a.panel_x || xy[0] > a.panel_x + a.panel_w ||
	    xy[1] < a.panel_y || xy[1] > a.panel_y + a.panel_h)
		return 0;
	if (vis_box_read(&vb_pid, &vb_valid, &vb_rect) && vb_valid &&
	    vb_pid == pid && !CGRectIsEmpty(vb_rect) &&
	    CGRectContainsPoint(vb_rect, CGPointMake(xy[0], xy[1])))
		return 0;
	return 1;
}

static int
hover_filter_armed(void)
{
	const volatile struct mkd_ws_popup_anchor *shm;
	uint64_t seq;

	shm = __atomic_load_n(&anchor_shm, __ATOMIC_ACQUIRE);
	if (!shm)
		return 0;
	seq = __atomic_load_n(&shm->seq, __ATOMIC_ACQUIRE);
	if (!seq ||
	    seq == __atomic_load_n(&expired_anchor_seq, __ATOMIC_ACQUIRE))
		return 0;
	return (seq & 1ULL) ||
	       __atomic_load_n(&shm->pid, __ATOMIC_RELAXED) > 0;
}

static void
on_add_event_to_tap(void *tap, void *ev)
{
	dispatch_group_enter(mkd_calls());
	if (tap && ev && fn_conn_by_id && ev_is_hover_type(ev) &&
	    hover_filter_armed()) {
		uint32_t cid = 0;
		void *conn;
		int32_t pid = 0;

		memcpy(&cid, (const char *)tap + 0x78, sizeof(cid));
		conn = cid ? fn_conn_by_id(cid) : NULL;
		if (conn) {
			memcpy(&pid, (const char *)conn + 0x268, sizeof(pid));
			if (pid > 0 && should_suppress_panel_hover(ev, pid)) {
				dispatch_group_leave(mkd_calls());
				return;
			}
		}
	}
	((add_tap_fn)hooks[HK_TAP].cont)(tap, ev);
	dispatch_group_leave(mkd_calls());
}

static void
on_sign_event_and_send(void *ev, void *conn)
{
	dispatch_group_enter(mkd_calls());
	if (ev && conn && ev_is_hover_type(ev) && hover_filter_armed()) {
		int32_t pid = 0;

		memcpy(&pid, (const char *)conn + 0x268, sizeof(pid));
		if (pid > 0 && should_suppress_panel_hover(ev, pid)) {
			dispatch_group_leave(mkd_calls());
			return;
		}
	}
	((sign_send_fn)hooks[HK_SEND].cont)(ev, conn);
	dispatch_group_leave(mkd_calls());
}

int
mkd_server_popup_installed(void)
{
	int i;

	for (i = 0; i < HK_CNT; i++)
		if (!mkd_code_jumps_to(hooks[i].site, hooks[i].handler))
			return 0;
	return 1;
}

int
mkd_server_popup_any_installed(void)
{
	int i;

	for (i = 0; i < HK_CNT; i++)
		if (mkd_code_jumps_to(hooks[i].site, hooks[i].handler))
			return 1;
	return 0;
}

struct popup_resolved {
	const uint32_t *tgts[HK_CNT], *wb, *bd, *rb, *ag, *pm, *sm, *cb, *rr,
		*rl, *frz, *thw;
};

static const uint32_t *cached_stxt;
static size_t cached_scnt;
static struct popup_resolved cached_res;
static int cached_ok;

static const char *
resolve_popup_sites(const uint32_t *stxt, size_t scnt,
                    struct popup_resolved *out)
{
	static const struct mkd_arm64_pat pats[8] = {
		{ ORD_PAT, ORD_MSK, 8 },  { LVL_PAT, LVL_MSK, 14 },
		{ SHP_PAT, SHP_MSK, 15 }, { MOV_PAT, MOV_MSK, 17 },
		{ EVT_PAT, EVT_MSK, 13 }, { PMV_PAT, PMV_MSK, 17 },
		{ FRZ_PAT, FRZ_MSK, 10 }, { THW_PAT, THW_MSK, 12 },
	};
	const uint32_t *m[8], *mv, *ss;
	int i;

	if (cached_ok && cached_stxt == stxt && cached_scnt == scnt) {
		*out = cached_res;
		return NULL;
	}
	memset(out, 0, sizeof(*out));
	mkd_arm64_find_batch(stxt, scnt, pats, 8, m);
	for (i = 0; i < 8; i++)
		if (!m[i])
			return "SkyLight popup-anchor patterns do not match";
	out->tgts[HK_ORD] = mkd_arm64_branch_target(m[0] + 7);
	out->tgts[HK_LVL] = mkd_arm64_branch_target(m[1] + 13);
	out->tgts[HK_SHP] = mkd_arm64_branch_target(m[2] + 14);
	out->wb = mkd_arm64_branch_target(m[3] + 7);
	out->bd = mkd_arm64_branch_target(m[3] + 10);
	mv = mkd_arm64_branch_target(m[3] + 16);
	out->tgts[HK_MOV] = mv && mv >= stxt && mv + 50 <= stxt + scnt ?
	                            mkd_arm64_branch_target(mv + 49) :
	                            NULL;
	out->tgts[HK_TAP] = mkd_arm64_branch_target(m[4] + 9);
	out->tgts[HK_SEND] = mkd_arm64_branch_target(m[4] + 12);
	out->cb = m[4] - 11 >= stxt && m[4][-11] == 0xb9407e60u ?
	                  mkd_arm64_bl(m[4] - 10) :
	                  NULL;
	out->rb = out->bd && out->bd >= stxt && out->bd + 11 <= stxt + scnt ?
	                  mkd_arm64_bl(out->bd + 10) :
	                  NULL;
	out->ag = mv && mv >= stxt && mv + 43 <= stxt + scnt ?
	                  mkd_arm64_bl(mv + 42) :
	                  NULL;
	out->pm = m[5];
	out->sm = out->tgts[HK_MOV] && out->tgts[HK_MOV] >= stxt &&
	                          out->tgts[HK_MOV] + 404 <= stxt + scnt &&
	                          out->tgts[HK_MOV][401] == 0xaa1503e0u &&
	                          out->tgts[HK_MOV][402] == 0xaa1403e1u ?
	                  mkd_arm64_bl(out->tgts[HK_MOV] + 403) :
	                  NULL;
	ss = out->tgts[HK_MOV] && out->tgts[HK_MOV] >= stxt &&
	                     out->tgts[HK_MOV] + 327 <= stxt + scnt &&
	                     out->tgts[HK_MOV][324] == 0xaa1703e0u &&
	                     out->tgts[HK_MOV][325] == 0xaa1903e1u ?
	             mkd_arm64_bl(out->tgts[HK_MOV] + 326) :
	             NULL;
	out->rr = ss && ss >= stxt && ss + 33 <= stxt + scnt &&
	                          ss[26] == 0xb4000074u &&
	                          ss[27] == 0xaa1403e0u ?
	                  mkd_arm64_bl(ss + 28) :
	                  NULL;
	out->rl = ss && ss >= stxt && ss + 33 <= stxt + scnt &&
	                          ss[30] == 0xb4000075u &&
	                          ss[31] == 0xaa1503e0u ?
	                  mkd_arm64_bl(ss + 32) :
	                  NULL;
	out->frz = m[6];
	out->thw = m[7];
	if (!out->wb || !out->bd || !mv || !out->rb || !out->ag || !out->pm ||
	    !out->sm || !out->cb || !out->rr || !out->rl)
		return "SkyLight popup-anchor branch targets invalid";
	if (out->cb < stxt || out->cb + 4 > stxt + scnt || out->pm < stxt ||
	    out->pm + 4 > stxt + scnt || out->sm < stxt ||
	    out->sm + 4 > stxt + scnt || out->ag < stxt ||
	    out->ag + 4 > stxt + scnt)
		return "SkyLight popup-anchor helper targets invalid";
	for (i = 0; i < HK_CNT; i++)
		if (!out->tgts[i] || out->tgts[i] < stxt ||
		    out->tgts[i] + 4 > stxt + scnt)
			return "SkyLight popup-anchor branch targets invalid";
	cached_stxt = stxt;
	cached_scnt = scnt;
	cached_res = *out;
	cached_ok = 1;
	return NULL;
}

const char *
mkd_server_popup_verify(const uint32_t *stxt, size_t scnt)
{
	struct popup_resolved res;
	const char *err = resolve_popup_sites(stxt, scnt, &res);
	int i;

	if (err)
		return err;
	for (i = 0; i < HK_CNT; i++)
		if (!mkd_arm64_prologue_ok(res.tgts[i], 4))
			return hooks[i].err_pro;
	return NULL;
}

const char *
mkd_server_popup_install(const uint32_t *stxt, size_t scnt)
{
	struct popup_resolved res;
	const char *err;
	uint32_t jw[HK_CNT][4];
	int i;

	if (!__atomic_load_n(&anchor_shm, __ATOMIC_ACQUIRE))
		__atomic_store_n(&anchor_shm, mkd_ws_popup_anchor_map(0),
		                 __ATOMIC_RELEASE);
	if (mkd_server_popup_installed())
		return NULL;
	if ((err = resolve_popup_sites(stxt, scnt, &res)))
		return err;
	for (i = 0; i < HK_CNT; i++) {
		if (!hooks[i].orig_ok && !mkd_code_is_jump(res.tgts[i])) {
			if (!mkd_arm64_prologue_ok(res.tgts[i], 4))
				return hooks[i].err_pro;
			memcpy(hooks[i].orig, res.tgts[i],
			       sizeof(hooks[i].orig));
			hooks[i].orig_ok = 1;
		}
		if (!hooks[i].orig_ok)
			return "SkyLight popup hooks already patched without "
			       "backup";
	}
	for (i = 0; i < HK_CNT; i++) {
		if (!hooks[i].cont) {
			void *page = NULL;

			err = mkd_code_continuation_err(
				hooks[i].orig, (uintptr_t)(res.tgts[i] + 4),
				&page, "SkyLight");
			if (err)
				return err;
			hooks[i].page = page;
			hooks[i].cont = SFN(page);
		}
	}
	fn_win_by_id = (win_by_id_fn)SFN(res.wb);
	fn_conn_by_id = (conn_by_id_fn)SFN(res.cb);
	fn_win_bounds = (win_bounds_fn)SFN(res.bd);
	fn_region_bounds = (reg_bounds_fn)SFN(res.rb);
	fn_accum_group = (accum_group_fn)SFN(res.ag);
	fn_post_move = (post_move_fn)SFN(res.pm);
	fn_sched_move = (sched_move_fn)SFN(res.sm);
	fn_freeze = (freeze_win_fn)SFN(res.frz);
	fn_thaw = (thaw_win_fn)SFN(res.thw);
	fn_reg_retain = (reg_retain_fn)SFN(res.rr);
	fn_reg_release = (reg_release_fn)SFN(res.rl);
	for (i = 0; i < HK_CNT; i++) {
		hooks[i].site = (uint32_t *)(uintptr_t)res.tgts[i];
		mkd_code_jump_words(jw[i], hooks[i].handler);
	}
	mkd_server_patch_clear();
	for (i = 0; i < HK_CNT; i++)
		mkd_server_patch(hooks[i].site, jw[i], 4);
	err = mkd_server_patch_error();
	if (err)
		(void)mkd_server_popup_restore();
	return err;
}

const char *
mkd_server_popup_restore(void)
{
	const char *err = NULL;
	int i;

	hold_flush_all(1);
	hold_destroy_timer();
	mkd_server_patch_clear();
	for (i = 0; i < HK_CNT; i++)
		if (hooks[i].site && hooks[i].orig_ok &&
		    mkd_code_is_jump(hooks[i].site))
			mkd_server_restore_patch(hooks[i].site, hooks[i].orig,
			                         4);
	err = mkd_server_patch_error();
	reset_active_popup();
	return err;
}

void
mkd_server_popup_destroy(void)
{
	volatile struct mkd_ws_popup_anchor *shm;
	int i;

	hold_flush_all(0);
	hold_destroy_timer();
	__atomic_store_n(&expired_anchor_seq, 0, __ATOMIC_RELEASE);
	shm = __atomic_exchange_n(&anchor_shm, NULL, __ATOMIC_ACQ_REL);
	if (shm)
		mkd_ws_popup_anchor_unmap(shm);
	cached_ok = 0;
	cached_stxt = NULL;
	cached_scnt = 0;
	for (i = 0; i < HK_CNT; i++) {
		mkd_code_page_free(&hooks[i].page);
		hooks[i].cont = NULL;
		hooks[i].site = NULL;
		hooks[i].orig_ok = 0;
	}
}

struct mkd_server_popup_test_env {
	volatile struct mkd_ws_popup_anchor *shm;
	void *order_cont, *shape_cont, *move_cont, *tap_cont, *send_cont;
	void *win_by_id, *conn_by_id, *win_bounds, *region_bounds;
	void *accum_group, *post_move, *sched_move, *freeze, *thaw;
};

__attribute__((visibility("hidden"))) void
mkd_server_popup_test_bind(const struct mkd_server_popup_test_env *env)
{
	static const struct mkd_server_popup_test_env empty = { 0 };

	hold_flush_all(0);
	hold_destroy_timer();
	reset_active_popup();
	__atomic_store_n(&expired_anchor_seq, 0, __ATOMIC_RELEASE);
	memset(hook_tids, 0, sizeof(hook_tids));
	cached_ok = 0;
	cached_stxt = NULL;
	cached_scnt = 0;
	if (!env)
		env = &empty;
	__atomic_store_n(&anchor_shm, env->shm, __ATOMIC_RELEASE);
	hooks[HK_ORD].cont = env->order_cont;
	hooks[HK_SHP].cont = env->shape_cont;
	hooks[HK_MOV].cont = env->move_cont;
	hooks[HK_TAP].cont = env->tap_cont;
	hooks[HK_SEND].cont = env->send_cont;
	fn_win_by_id = (win_by_id_fn)env->win_by_id;
	fn_conn_by_id = (conn_by_id_fn)env->conn_by_id;
	fn_win_bounds = (win_bounds_fn)env->win_bounds;
	fn_region_bounds = (reg_bounds_fn)env->region_bounds;
	fn_accum_group = (accum_group_fn)env->accum_group;
	fn_post_move = (post_move_fn)env->post_move;
	fn_sched_move = (sched_move_fn)env->sched_move;
	fn_freeze = (freeze_win_fn)env->freeze;
	fn_thaw = (thaw_win_fn)env->thaw;
}

__attribute__((visibility("hidden"))) int
mkd_server_popup_test_order(void *conn, const uint32_t *wids, const int *ops,
                            const uint32_t *rel_wids, uint32_t count)
{
	return on_order_list(conn, wids, ops, rel_wids, count, 0);
}

__attribute__((visibility("hidden"))) int
mkd_server_popup_test_move(void *conn, const uint32_t *wids, uint32_t count,
                           float dx, float dy)
{
	return on_move_list(conn, wids, count, NULL, dx, dy);
}

__attribute__((visibility("hidden"))) int
mkd_server_popup_test_shape(void *win, void *r1, void *r2, int flags)
{
	return on_shape_window(win, r1, r2, flags);
}

__attribute__((visibility("hidden"))) void
mkd_server_popup_test_tap(void *tap, void *ev)
{
	on_add_event_to_tap(tap, ev);
}

__attribute__((visibility("hidden"))) void
mkd_server_popup_test_send(void *ev, void *conn)
{
	on_sign_event_and_send(ev, conn);
}

__attribute__((visibility("hidden"))) void
mkd_server_popup_test_flush(int order_out)
{
	hold_flush_all(order_out);
}

__attribute__((visibility("hidden"))) void
mkd_server_popup_test_state(uint32_t *root_wid, uint64_t *root_seq,
                            uint64_t *root_ordered_seq, int *vis_valid,
                            int *held)
{
	pthread_mutex_lock(&popup_mu);
	if (root_wid)
		*root_wid = active_popup.root_wid;
	if (root_seq)
		*root_seq = active_popup.root_seq;
	if (root_ordered_seq)
		*root_ordered_seq = active_popup.root_ordered_seq;
	pthread_mutex_unlock(&popup_mu);
	if (vis_valid)
		*vis_valid = __atomic_load_n(&vis_box.valid, __ATOMIC_RELAXED);
	if (held)
		*held = __atomic_load_n(&hold_active, __ATOMIC_ACQUIRE);
}
