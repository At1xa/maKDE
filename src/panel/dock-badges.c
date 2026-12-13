#include <Block.h>
#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <copyfile.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../asset-path.h"
#include "../digest.h"
#include "../dock/call.h"
#include "../dock/compat-server.h"
#include "../dock/minimize-target.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "dock-badges.h"
#include "dock-session.h"
#include "minimize-targets.h"

extern char **environ;
extern id NSPOSIXErrorDomain;
struct owner {
	int pid, ver;
	CFStringRef label;
};
struct badges {
	char *svc;
	struct mak4_dock_server *srv;
	struct mak4_weak *weak;
	struct owner *owns;
	size_t nown, ocap, gen;
	int serving, listening;
	Mak4DockBadgesChangedFn changed;
	Mak4DockBadgesDiedFn died;
	void *changed_ctx, *died_ctx;
};
struct mak4_dock_session {
	char *root, *state, copy[PATH_MAX], port[128], oldport[128];
	CFMessagePortRef target;
	pid_t dock;
	dispatch_queue_t q;
	unsigned refs;
	volatile sig_atomic_t stopped;
	int reuse, retired, handoff;
	void (^done)(int);
};
static Class b_cls;
static ptrdiff_t b_off;
static struct badges *ho_badges;
static struct mak4_dock_session *ho_session;
static int (*psnforpid)(int, void *);
static int (*pidforpsn)(const void *, pid_t *);
static void try_handoff(void);

#define ST(o) ((struct badges *)((char *)(o) + b_off))
#define DQ dispatch_get_main_queue()
#define IF(c, e) ((c) ? ((e), 0) : 0)
#define SN snprintf
#define G mak4_get
#define C mak4_count
#define A mak4_at
#define REF(s) __atomic_add_fetch(&(s)->refs, 1, __ATOMIC_RELAXED)
#define OK_EX(r, c, st) ((r) == (c) && WIFEXITED(st) && !WEXITSTATUS(st))
#define MX CGRectGetMaxX
#define MY CGRectGetMaxY
#define CL(v, lo, hi) fmax((lo), fmin((v), (hi)))
#define APP(x) CFDataAppendBytes(d, (void *)&(x), sizeof(x))
#define FN(R, n, a, ...)     \
        R n a                \
        {                    \
                __VA_ARGS__; \
        }

FN(static void, main_only, (void),
   IF(!mak4_mainthread(), mak4_raise(STR("NSInternalInconsistencyException"),
                                     "Badges run on the main thread")))
FN(static int, vrect, (CGRect r),
   return isfinite(r.origin.x) && isfinite(r.origin.y) && isfinite(MX(r)) &&
          isfinite(MY(r)) && r.size.width > 0 && r.size.height > 0)
static void
publish(struct badges *s, int clr)
{
	id d;
	size_t i;
	if (clr) {
		if (!s->nown)
			return;
		for (i = 0; i < s->nown; i++)
			CFRelease(s->owns[i].label);
		s->nown = 0;
	}
	if (!s->changed)
		return;
	for (d = mak4_dict(), i = 0; i < s->nown; i++)
		mak4_set(d, mak4_integer(s->owns[i].pid),
		         (id)s->owns[i].label);
	s->changed(d, s->changed_ctx);
}
static void
badges_async(struct badges *s, size_t gen, void (^fn)(struct badges *))
{
	struct mak4_weak *w = mak4_weak_retain(s->weak);
	dispatch_async(DQ, ^{
	  id o = mak4_weak_load(w);
	  fn(o && ST(o)->gen == gen ? ST(o) : 0);
	  mak4_rel(o), mak4_weak_release(w);
	});
}
static void
on_srv_event(const char *ev, void *ctx)
{
	struct badges *s = ctx;
	int listen = !strcmp(ev, "listening");
	if (!listen && strcmp(ev, "serving"))
		return;
	badges_async(s, s->gen, ^(struct badges *b) {
	  if (!b)
		  return;
	  if (listen)
		  b->listening = 1, ho_badges = b, try_handoff();
	  else
		  b->serving = 1;
	});
}
static void
apply_badge(struct badges *b, int pid, const char *copy, int ver)
{
	struct owner *cur = 0, *g;
	CFStringRef cf;
	size_t i, cap;
	int chg = 0;
	for (i = 0; i < b->nown && !cur; i++)
		IF(b->owns[i].pid == pid, cur = &b->owns[i]);
	if (copy) {
		if (!(cf = CFStringCreateWithCString(0, copy,
		                                     kCFStringEncodingUTF8)))
			return;
		if (!cur || cur->ver != ver || !CFEqual(cur->label, cf)) {
			if (!cur) {
				if (b->nown >= b->ocap &&
				    (g = realloc(b->owns,
				                 (cap = b->ocap ? b->ocap * 2 :
				                                  8) *
				                         sizeof(*g))))
					b->owns = g, b->ocap = cap;
				IF(b->nown < b->ocap,
				   (cur = &b->owns[b->nown++], cur->pid = pid,
				    cur->label = 0));
			}
			IF(cur,
			   (IF(cur->label, CFRelease(cur->label)),
			    cur->ver = ver,
			    cur->label = (CFStringRef)CFRetain(cf), chg = 1));
		}
		CFRelease(cf);
	} else if (cur && cur->ver == ver)
		CFRelease(cur->label), *cur = b->owns[--b->nown], chg = 1;
	IF(chg, publish(b, 0));
}
static void
on_srv_badge(int pid, const char *lbl, int ver, void *ctx)
{
	struct badges *s = ctx;
	char *copy = lbl ? strdup(lbl) : 0;
	if (pid <= 0 || (lbl && !copy))
		return;
	badges_async(s, s->gen, ^(struct badges *b) {
	  IF(b, apply_badge(b, pid, copy, ver));
	  free(copy);
	});
}
static void
stop_run(struct badges *s, int sync)
{
	struct mak4_dock_server *srv = s->srv;
	s->gen++, s->srv = 0;
	IF(srv, mak4_dock_server_stop(srv));
	s->serving = s->listening = 0;
	IF(ho_badges == s, ho_badges = 0);
	IF(ho_session, ho_session->handoff = 0);
	IF(sync, publish(s, 1));
}
FN(static void, b_dealloc, (id self, SEL cmd), struct badges *s = ST(self);
   size_t i; for (stop_run(s, 0), IF(ho_badges == s, ho_badges = 0), i = 0;
                  i < s->nown; i++) CFRelease(s->owns[i].label);
   mak4_weak_release(s->weak), free(s->owns), free(s->svc),
   MSUPER(void, self, objc_getClass("NSObject"), cmd))
id
mak4_dock_badges_create(const char *daemon, const char *service)
{
	static const struct mak4_method_desc m = { "dealloc", (IMP)b_dealloc,
	                                           0 };
	id o;
	(void)daemon;
	if (!b_cls)
		b_cls = mak4_define_class("NSObject", "MAK4DockBadges_",
		                          sizeof(struct badges), &m, 1,
		                          &b_off);
	if (!b_cls || !(o = MID(MID((id)b_cls, "alloc"), "init")))
		return 0;
	ST(o)->weak = mak4_weak_new(o);
	return ST(o)->svc = service ? strdup(service) : 0, mak4_ar(o);
}
FN(void, mak4_dock_badges_set_changed,
   (id o, Mak4DockBadgesChangedFn fn, void *c),
   IF(o, (ST(o)->changed = fn, ST(o)->changed_ctx = c)))
FN(void, mak4_dock_badges_set_died, (id o, Mak4DockBadgesDiedFn fn, void *c),
   IF(o, (ST(o)->died = fn, ST(o)->died_ctx = c)))
FN(int, mak4_dock_badges_running, (id o), return o && ST(o)->srv != 0)
FN(void, mak4_dock_badges_stop, (id o),
   IF(o, (main_only(), stop_run(ST(o), 1))))
int
mak4_dock_badges_start(id o, id *error)
{
	struct badges *s;
	int err = EINVAL;
	if (!o)
		return 0;
	if ((s = ST(o), main_only(), s->srv))
		return 1;
	if (!s->svc || !s->weak)
		goto err_out;
	s->serving = s->listening = 0, s->gen++;
	if ((s->srv = mak4_dock_server_start(s->svc, on_srv_event,
	                                     on_srv_badge, s, &err)))
		return 1;
err_out:
	IF(error, *error = MSG3(id, CLS("NSError"),
	                        "errorWithDomain:code:userInfo:", id,
	                        NSPOSIXErrorDomain, long, (long)err, id, 0));
	return 0;
}
static void ds_adv(struct mak4_dock_session *s, int stage);
FN(
	static void, ds_rel, (struct mak4_dock_session * s),
	if (!__atomic_sub_fetch(&s->refs, 1, __ATOMIC_ACQ_REL)) {
		IF(s->target, CFRelease(s->target));
		IF(s->done, Block_release(s->done));
		IF(s->q, dispatch_release(s->q));
		free(s->root), free(s->state), free(s);
	})
static int
ds_write_loaded(struct mak4_dock_session *s)
{
	char path[PATH_MAX], tmp[PATH_MAX];
	FILE *f;
	int ok;
	SN(path, PATH_MAX, "%s/dock-background.loaded", s->state);
	SN(tmp, PATH_MAX, "%s/dock-background.%d", s->state, getpid());
	ok = (f = fopen(tmp, "w")) ? (fprintf(f, "%d %s\n", s->dock, s->port),
	                              !fclose(f) && !rename(tmp, path)) :
	                             0;
	unlink(tmp);
	return ok;
}
static void
ds_done(struct mak4_dock_session *s, int ok)
{
	if (s->stopped)
		return;
	IF(ok, ok = ds_write_loaded(s));
	REF(s), dispatch_async(DQ, ^{
	  if (!s->stopped)
		  IF(ok, (s->retired = 1, ho_session = s, try_handoff())),
			  IF(s->done, s->done(ok));
	  ds_rel(s);
	});
}
FN(static int, ds_req,
   (struct mak4_dock_session * s, const char *v, const char *a),
   char *av[2] = { (char *)v, (char *)a };
   int st; if (!s->target && !(s->target = mak4_dock_port(s->port))) return 3;
   if ((st = mak4_dock_send(s->target, a ? 2 : 1, av, 0)) == 3)
           CFRelease(s->target),
   s->target = 0;
   return st)
static void
try_handoff(void)
{
	struct mak4_dock_session *s = ho_session;
	struct badges *b = ho_badges;
	char *svc;
	if (!s || s->stopped || !s->retired || s->handoff || !b ||
	    !b->listening || b->serving || !b->svc || !b->srv)
		return;
	if (!(svc = strdup(b->svc)))
		return;
	s->handoff = 1;
	REF(s);
	dispatch_async(s->q, ^{
	  int rc = s->stopped ? 1 : ds_req(s, "server-handoff", svc);
	  free(svc);
	  dispatch_async(DQ, ^{
	    if (rc && ho_session == s)
		    s->handoff = 0;
	    ds_rel(s);
	  });
	});
}
static void
ds_adv(struct mak4_dock_session *s, int stage)
{
	char as[PATH_MAX], ex[PATH_MAX], pid[32],
		*v = "release", *av[4] = { ex, pid, s->copy, 0 };
	CFMessagePortRef old;
	dispatch_source_t ds;
	pid_t ch, r;
	int st = 0;
	IF(!mak4_asset_dir(s->root, "panel", as, PATH_MAX),
	   SN(as, PATH_MAX, "%s/assets/panel", s->root));
	if (!stage) {
		old = mak4_dock_port(s->oldport);
		st = old ? mak4_dock_send(old, 1, &v, 0) : 3,
		IF(old, CFRelease(old));
		if (st && st != 3)
			return ds_done(s, 0);
		stage = 1;
	}
	if (stage == 1 && (!s->reuse || ds_req(s, "ping", 0))) {
		s->reuse = 0,
		SN(ex, PATH_MAX, "%s/build/mak4-inject", s->root),
		SN(pid, 32, "%d", s->dock);
		if (posix_spawn(&ch, ex, 0, 0, av, environ))
			return ds_done(s, 0);
		REF(s);
		if ((ds = dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC,
		                                 (uintptr_t)ch,
		                                 DISPATCH_PROC_EXIT, s->q))) {
			dispatch_source_set_event_handler(ds, ^{
			  int cst = 0;
			  pid_t cr;
			  while ((cr = waitpid(ch, &cst, WNOHANG)) < 0 &&
				 errno == EINTR)
				  ;
			  dispatch_source_cancel(ds);
			  IF(!s->stopped, OK_EX(cr, ch, cst) ? ds_adv(s, 2) :
				                               ds_done(s, 0));
			});
			dispatch_source_set_cancel_handler(ds, ^{
			  dispatch_release(ds), ds_rel(s);
			});
			return dispatch_resume(ds);
		}
		while ((r = waitpid(ch, &st, 0)) < 0 && errno == EINTR)
			;
		IF(!s->stopped,
		   OK_EX(r, ch, st) ? ds_adv(s, 2) : ds_done(s, 0)),
			ds_rel(s);
		return;
	}
	if (s->stopped)
		return;
	ds_write_loaded(s);
	if (!s->stopped)
		ds_done(s, !ds_req(s, "frames-retire", as));
}
struct mak4_dock_session *
mak4_dock_session_start(const char *root, const char *state, pid_t pid,
                        void (^fin)(int))
{
	struct mak4_dock_session *s = 0;
	dispatch_queue_attr_t a = dispatch_queue_attr_make_with_qos_class(
		DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0);
	if (!root || !state || !(s = calloc(1, sizeof(*s))) ||
	    !(s->root = strdup(root)) || !(s->state = strdup(state)) ||
	    !(s->q = dispatch_queue_create("org.mak4.dock-session", a))) {
		fprintf(stderr, "Panel: cannot start dock session\n");
		IF(s, (free(s->root), free(s->state), free(s)));
		if (fin) {
			void (^cb)(int) = Block_copy(fin);
			dispatch_async(DQ, ^{
			  cb(0), Block_release(cb);
			});
		}
		return 0;
	}
	s->dock = pid, s->refs = 2, s->done = fin ? Block_copy(fin) : 0;
	dispatch_async(s->q, ^{
	  char src[PATH_MAX], tmp[PATH_MAX], rec[PATH_MAX], sum[33];
	  FILE *f;
	  int op, ok, st = 1;
	  if (s->stopped)
		  return ds_rel(s);
	  ok = SN(src, PATH_MAX, "%s/build/dock-background.dylib", s->root) <
		       PATH_MAX &&
	       mak4_file_digest(src, MAK4_MD5, sum) >= 0 &&
	       SN(s->copy, PATH_MAX, "%s/dock-background-%s.dylib", s->state,
		  sum) < PATH_MAX;
	  if (ok && (SN(s->port, 128, "org.mak4.dock-background-%s", sum),
		     access(s->copy, F_OK)))
		  SN(tmp, PATH_MAX, "%s/.dock-background.%d.%d", s->state,
		     getpid(), s->dock),
			  unlink(tmp),
			  ok = !copyfile(src, tmp, 0,
			                 COPYFILE_DATA | COPYFILE_EXCL) &&
			       (!link(tmp, s->copy) || errno == EEXIST),
			  unlink(tmp);
	  if (!ok)
		  return ds_done(s, 0), ds_rel(s);
	  SN(rec, PATH_MAX, "%s/dock-background.loaded", s->state);
	  if ((f = fopen(rec, "r"))) {
		  if (fscanf(f, "%d %127s", &op, s->oldport) == 2 &&
		      op == s->dock &&
		      !strncmp(s->oldport, "org.mak4.dock-background-", 25))
			  strcmp(s->oldport, s->port) ? (st = 0) :
							(s->reuse = 1);
		  fclose(f);
	  }
	  ds_adv(s, st), ds_rel(s);
	});
	return s;
}
FN(void, mak4_dock_session_stop, (struct mak4_dock_session * s),
   IF(s && !s->stopped,
      (IF(ho_session == s, ho_session = 0), s->stopped = 1, ds_rel(s))))
static void
pick_best(const struct Mak4MinimizeQuery *qp,
          const struct Mak4MinimizeTarget *t, struct Mak4MinimizeTarget *best,
          double *ba, int *hit)
{
	CGRect ov = vrect(qp->bounds) ?
	                    CGRectIntersection(qp->bounds, t->screen) :
	                    CGRectNull;
	double a = CGRectIsNull(ov) ? 0 : ov.size.width * ov.size.height;

	IF(a > *ba, (*ba = a, *best = *t, *hit = 1));
}
CFDataRef
mak4_minimize_targets_query(void *val, CFDataRef req)
{
	CFMutableDataRef d = CFDataCreateMutable(0, 0);
	id h = val, wins, scrs, bg, cur, w, ap, its, btns, it, pids, btn;
	struct Mak4MinimizeQuery q;
	struct Mak4MinimizeTarget t, best = { 0 };
	const struct Mak4MinimizeQuery *qp = 0;
	size_t i, j, m, k, nw, ni, nb;
	double top, ba = -1, qarea = 0;
	int hit = 0, have_target = 0, use_cur = 0;
	pid_t target_pid = 0;
	CGRect s, wf, bf, *ic = &t.icon, *sc = &t.screen;
	CGPoint off;
	if (!val || !d)
		return d;
	if (req && CFDataGetLength(req)) {
		if (CFDataGetLength(req) != (CFIndex)sizeof(q))
			return d;
		memcpy(&q, CFDataGetBytePtr(req), sizeof(q)), qp = &q;
		if (vrect(qp->bounds))
			qarea = qp->bounds.size.width * qp->bounds.size.height;
	}
	IF(!psnforpid, psnforpid = dlsym(RTLD_DEFAULT, "GetProcessForPID"));
	IF(!pidforpsn, pidforpsn = dlsym(RTLD_DEFAULT, "GetProcessPID"));
	have_target = qp && pidforpsn && !pidforpsn(qp->psn, &target_pid) &&
	              target_pid > 0;
	scrs = mak4_screens();
	if ((!have_target && !psnforpid) || !C(scrs) ||
	    !(wins = mak4_ivar_obj(h, "_windows")) || !(nw = C(wins)))
		return d;
	bg = mak4_ivar_obj(h, "_background"), top = MY(mak4_frame(A(scrs, 0)));
	cur = mak4_ivar_obj(h, "_currentPanels"), use_cur = cur && C(cur) > 0;
	for (i = use_cur ? MSG(size_t, cur, "firstIndex") : 0; i < nw;
	     i = use_cur ? MSG1(size_t, cur, "indexGreaterThanIndex:", size_t,
	                        i) :
	                   i + 1) {
		w = A(wins, i);
		if (!use_cur && !MB(w, "isOnActiveSpace"))
			continue;
		off = CGPointZero, s = mak4_frame(MID(w, "screen"));
		if (bg && mak4_responds(w, "isVisible") && !mak4_visible(w) &&
		    mak4_responds(bg, "baseFrameAtIndex:")) {
			wf = mak4_frame(w),
			bf = MSG1(CGRect, bg, "baseFrameAtIndex:", size_t, i);
			IF(vrect(bf),
			   off = CGPointMake(bf.origin.x - wf.origin.x,
			                     bf.origin.y - wf.origin.y));
		}
		ap = MID(MSG1(id, h, "viewIn:", id, w), "taskApplet");
		IF(MB(ap, "needsLayout"), MV(ap, "layoutSubtreeIfNeeded"));
		its = MID(ap, "items"), btns = MID(ap, "taskButtons");
		for (j = m = 0, ni = C(its), nb = C(btns); j < nb && m < ni;
		     j++, m++) {
			while (m < ni && mak4_eq(G((it = A(its, m)), "role"),
			                         (id)CFSTR("spacer")))
				m++;
			if (m >= ni || !C((pids = G(it, "pids"))))
				continue;
			if (have_target) {
				for (k = 0; k < C(pids); k++)
					if (MSG(int, A(pids, k), "intValue") ==
					    target_pid)
						break;
				if (k == C(pids))
					continue;
			}
			btn = A(btns, j);
			*ic = MSG1(CGRect, w, "convertRectToScreen:", CGRect,
			           MSG2(CGRect, btn,
			                "convertRect:toView:", CGRect,
			                MRECT(btn, "iconRect"), id, 0));
			ic->origin.x += off.x,
				ic->origin.y = top - MY(*ic) - off.y;
			*sc = s, sc->origin.y = top - MY(s);
			ic->size.width = fmin(ic->size.width, sc->size.width);
			ic->size.height =
				fmin(ic->size.height, sc->size.height);
			ic->origin.x = CL(ic->origin.x, sc->origin.x,
			                  MX(*sc) - ic->size.width);
			ic->origin.y = CL(ic->origin.y, sc->origin.y,
			                  MY(*sc) - ic->size.height);
			if (!vrect(*ic) || !vrect(*sc))
				continue;
			if (have_target) {
				memcpy(t.psn, qp->psn, sizeof(t.psn));
				pick_best(qp, &t, &best, &ba, &hit);
				break;
			}
			for (k = 0; k < C(pids); k++)
				if (!psnforpid(
					    MSG(int, A(pids, k), "intValue"),
					    t.psn))
					!qp ? APP(t) :
					!memcmp(t.psn, qp->psn,
					        sizeof(t.psn)) ?
					      pick_best(qp, &t, &best, &ba,
					                &hit) :
					      (void)0;
		}
		if (have_target && hit && (!qarea || ba >= qarea))
			break;
	}
	return IF(qp && hit, APP(best)), d;
}
