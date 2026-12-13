#include <ApplicationServices/ApplicationServices.h>
#include <Block.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../menubar/skylight-build.h"
#include "status-notice.h"
#include "window-events.h"
#include "window-moves.h"

typedef struct mak4_window_events WE;
typedef struct mak4_status_notice SN;
typedef struct mak4_window_moves WM;
typedef void (*Nfn)(uint32_t, void *, uint32_t, void *);
struct mak4_window_events {
	uint32_t *ids, *tmp;
	size_t n, cap, tcap, regs;
	uintptr_t tok;
	unsigned refs;
	int conn, stop, sub, move_pend;
	uint32_t move_t, move_w;
	void (^cb)(uint32_t, uint32_t);
};
struct mak4_status_notice {
	SN *next;
	uintptr_t tok;
	unsigned refs;
	int conn, q, reg;
	void (^cb)(void);
};
struct mv_w {
	struct mv_w *next;
	WM *own;
	AXObserverRef obs;
	AXUIElementRef app;
	pid_t pid;
	int busy;
};
struct mak4_window_moves {
	struct mv_w *head;
	void (^cb)(void);
	size_t n;
};
static const uint32_t ev_t[] = { 0x324, 0x326, 0x32b, 0x330 };
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static WE *cur_ev;
static SN *notices;
static uintptr_t serial;
static struct {
	int in;
	int (*add)(int, Nfn, uint32_t, void *),
		(*rem)(int, Nfn, uint32_t, void *);
	int (*req)(int, const uint32_t *, uint32_t);
} sky;
#define IF(c, a) ((c) ? (void)(a) : (void)0)
#define RETV(c) \
        if (c)  \
        return
#define RET(c, v) \
        if (c)    \
        return (v)
#define REP(i, n) for ((i) = 0; (i) < (n); (i)++)
#define CF(p) CFRelease(p)
#define REL(p) IF(p, CF(p))
#define LK() pthread_mutex_lock(&lock)
#define UL() pthread_mutex_unlock(&lock)
#define MQ dispatch_get_main_queue()
#define GQ dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0)
#define RL CFRunLoopGetMain()
#define CM kCFRunLoopCommonModes
#define SRC(w) AXObserverGetRunLoopSource((w)->obs)
#define SYM(s) mak4_skylight_sym(s)
#define BCPY Block_copy
#define BREL Block_release
#define FN(r, n, a, ...)    \
        r n a               \
        {                   \
                __VA_ARGS__ \
        }
#define FIRE(m)                                                           \
        do {                                                              \
                void (^_b)(void);                                         \
                IF((m) && (m)->cb, (_b = BCPY((m)->cb), _b(), BREL(_b))); \
        } while (0)

FN(static int, sconn, (int req),
   IF(!sky.in, (sky.in = 1, sky.add = SYM("SLSRegisterConnectionNotifyProc"),
                sky.rem = SYM("SLSRemoveConnectionNotifyProc"),
                sky.req = SYM("SLSRequestNotificationsForWindows")));
   return sky.add && sky.rem && (!req || sky.req) ? mak4_skylight_conn() : 0;)
FN(static int, u32c, (const void *a, const void *b),
   uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
   return (x > y) - (x < y);)
FN(static void, ev_rel, (WE * e), int z; LK(); z = !--e->refs; UL();
   IF(z, (BREL(e->cb), free(e->ids), free(e->tmp), free(e)));)
static void
ev_rx(uint32_t t, void *b, uint32_t sz, void *ctx)
{
	WE *e;
	uint32_t w;

	RETV(!b || sz != 4);
	memcpy(&w, b, 4);
	LK();
	e = cur_ev;
	if (!e || e->tok != (uintptr_t)ctx || e->stop ||
	    (t != 0x32b && (!e->n || !bsearch(&w, e->ids, e->n, 4, u32c)))) {
		UL();
		return;
	}
	if (t == 0x324 || t == 0x326) {
		e->move_t = t;
		e->move_w = w;
		if (e->move_pend) {
			UL();
			return;
		}
		e->move_pend = 1;
		e->refs++;
		UL();
		dispatch_async(MQ, ^{
		  uint32_t mt, mw;
		  LK();
		  e->move_pend = 0;
		  mt = e->move_t;
		  mw = e->move_w;
		  UL();
		  IF(!e->stop && e->n && bsearch(&mw, e->ids, e->n, 4, u32c),
		     e->cb(mt, mw));
		  ev_rel(e);
		});
		return;
	}
	e->refs++;
	UL();
	dispatch_async(MQ, ^{
	  IF(!e->stop && (t == 0x32b ||
		          (e->n && bsearch(&w, e->ids, e->n, 4, u32c))),
	     e->cb(t, w));
	  ev_rel(e);
	});
}
FN(WE *, mak4_window_events_start, (void (^cb)(uint32_t, uint32_t)), WE *e;
   size_t i; int c;
   RET(!cb || !(c = sconn(1)) || !(e = calloc(1, sizeof(*e))), 0);
   e->refs = 1, e->conn = c, e->cb = BCPY(cb), LK();
   RET(cur_ev || serial == UINTPTR_MAX, (UL(), ev_rel(e), (WE *)0));
   e->tok = ++serial, cur_ev = e, UL(); for (i = 0; i < 4; i++, e->regs++)
           RET(sky.add(c, ev_rx, ev_t[i], (void *)e->tok),
               (mak4_window_events_stop(e), (WE *)0));
   return e;)
int
mak4_window_events_watch(WE *e, const uint32_t *ids, size_t n)
{
	uint32_t *s;
	size_t i, u = 0, cap;
	RET(!e || e->stop || (n && !ids) || n > UINT32_MAX || n > SIZE_MAX / 4,
	    -1);
	if (n > e->tcap) {
		RET(!(s = realloc(e->tmp, n * 4)), -1);
		e->tmp = s, e->tcap = n;
	}
	IF(n, (memcpy(e->tmp, ids, n * 4), qsort(e->tmp, n, 4, u32c)));
	REP(i, n)
	IF(e->tmp[i] && (!u || e->tmp[i] != e->tmp[u - 1]),
	   e->tmp[u++] = e->tmp[i]);
	RET(u == e->n && (!u || !memcmp(e->ids, e->tmp, u * 4)), 0);
	RET(sky.req(e->conn, u ? e->tmp : 0, (uint32_t)u), -1);
	LK();
	s = e->ids, cap = e->cap, e->ids = e->tmp, e->cap = e->tcap;
	e->sub = 1, e->n = u, e->tmp = s, e->tcap = cap;
	UL();
	return 1;
}
FN(void, mak4_window_events_stop, (WE * e), size_t i; RETV(!e || e->stop);
   LK(); e->stop = 1; cur_ev = cur_ev == e ? 0 : cur_ev; UL();
   REP(i, e->regs) sky.rem(e->conn, ev_rx, ev_t[i], (void *)e->tok);
   IF(e->sub, sky.req(e->conn, 0, 0)); ev_rel(e);)
FN(static void, sn_rel, (SN * n), unsigned r; LK(); r = --n->refs; UL();
   IF(!r, free(n));)
FN(
	static void, sn_rx, (uint32_t t, void *b, uint32_t sz, void *ctx),
	SN *n;
	RETV(((void)b, (void)sz, t != 0x335)); LK();
	for (n = notices; n && n->tok != (uintptr_t)ctx; n = n->next);
	if (!n || n->q) {
		UL();
		return;
	} n->q = 1,
	n->refs++, UL();
	dispatch_async(MQ, ^{
	  void (^cb)(void);
	  LK();
	  n->q = 0;
	  UL();
	  IF((cb = n->cb ? BCPY(n->cb) : 0), (cb(), BREL(cb)));
	  sn_rel(n);
	});)
FN(SN *, mak4_status_notice_start, (void (^cb)(void)), SN *n; int c;
   RET(!cb || !(c = sconn(0)) || !(n = calloc(1, sizeof(*n))), 0);
   RET(!(n->refs = 1, n->conn = c, n->cb = BCPY(cb)), (free(n), (SN *)0));
   LK(); RET(serial == UINTPTR_MAX, (UL(), BREL(n->cb), free(n), (SN *)0));
   n->tok = ++serial, n->next = notices, notices = n, UL();
   RET(sky.add(c, sn_rx, 0x335, (void *)n->tok),
       (mak4_status_notice_stop(n), (SN *)0));
   return n->reg = 1, n;)
FN(
	void, mak4_status_notice_stop, (SN * n), SN **e; RETV(!n); LK();
	for (e = &notices; *e; e = &(*e)->next) if (*e == n) {
		*e = n->next;
		break;
	} UL();
	IF(n->reg, sky.rem(n->conn, sn_rx, 0x335, (void *)n->tok));
	BREL(n->cb); n->cb = 0; sn_rel(n);)
FN(static void, mv_can, (struct mv_w * w), w->own = 0;
   CFRunLoopRemoveSource(RL, SRC(w), CM);
   IF(!w->busy, (CF(w->obs), CF(w->app), free(w)));)
FN(static void, mv_cb,
   (AXObserverRef o, AXUIElementRef el, CFStringRef nm, void *c),
   WM *m = ((struct mv_w *)c)->own;
   (void)o; (void)el; (void)nm; FIRE(m);)
FN(WM *, mak4_window_moves_create, (void (^cb)(void)),
   WM *m = calloc(1, sizeof(*m));
   IF(!m, abort()); return m->cb = BCPY(cb), m;)
FN(size_t, mak4_window_moves_count, (const WM *m), return m ? m->n : 0;)
void
mak4_window_moves_watch(WM *m, pid_t pid)
{
	struct mv_w *w;
	RETV(!m || !m->cb || pid <= 0 || pid == getpid());
	for (w = m->head; w; w = w->next)
		RETV(w->pid == pid);
	IF(!(w = calloc(1, sizeof(*w))), abort());
	if (AXObserverCreate(pid, mv_cb, &w->obs) || !w->obs ||
	    !(w->app = AXUIElementCreateApplication(pid))) {
		REL(w->obs), free(w);
		return;
	}
	AXUIElementSetMessagingTimeout(w->app, 0.5), w->own = m, w->pid = pid;
	w->busy = 1, w->next = m->head, m->head = w, m->n++;
	CFRunLoopAddSource(RL, SRC(w), CM);
	dispatch_async(GQ, ^{
	  CFStringRef ns[5] = { kAXWindowMovedNotification,
		                kAXWindowResizedNotification,
		                kAXWindowCreatedNotification,
		                kAXWindowMiniaturizedNotification,
		                kAXWindowDeminiaturizedNotification };
	  int ok = 1;
	  size_t i;
	  for (i = 0; i < 5 && ok; i++) {
		  AXError e =
			  AXObserverAddNotification(w->obs, w->app, ns[i], w);
		  IF(e && e != kAXErrorNotificationAlreadyRegistered, ok = 0);
	  }
	  dispatch_async(MQ, ^{
	    WM *own = w->own;
	    if ((w->busy = 0, !own))
		    CF(w->obs), CF(w->app), free(w);
	    else if (!ok)
		    mak4_window_moves_forget(own, w->pid);
	    else
		    FIRE(own);
	  });
	});
}
FN(
	void, mak4_window_moves_forget, (WM * m, pid_t pid), struct mv_w **lk,
	*w;
	RETV(!m);
	for (lk = &m->head; (w = *lk); lk = &w->next) if (w->pid == pid) {
		*lk = w->next;
		m->n--;
		mv_can(w);
		return;
	})
FN(void, mak4_window_moves_destroy, (WM * m), struct mv_w *w, *nx; RETV(!m);
   for (w = m->head; w; w = nx) nx = w->next, mv_can(w); BREL(m->cb); free(m);)
