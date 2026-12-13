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
#include "../dock/minimize-target.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "dock-badges.h"
#include "dock-session.h"
#include "exit-wait.h"
#include "minimize-targets.h"

extern char **environ;
extern id NSPOSIXErrorDomain;
struct owner {
	int pid, ver;
	CFStringRef label;
};
struct badges;
struct run {
	struct badges *own;
	size_t gen;
	pid_t child;
	int fd, reaped;
	unsigned refs;
	dispatch_source_t rs, ps;
};
struct badges {
	char *daemon, *svc, *pend;
	size_t plen, pcap, nown, ocap, gen;
	struct run *run;
	struct owner *owns;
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
#define DSC dispatch_source_create
#define DSE dispatch_source_set_event_handler
#define DSX dispatch_source_set_cancel_handler
#define DSK dispatch_source_cancel
#define DSR dispatch_release
#define IF(c, e) ((c) ? ((e), 0) : 0)
#define SN snprintf
#define CEQ(a, s) CFEqual((a), CFSTR(s))
#define G mak4_get
#define K mak4_kind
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
FN(static int, ji64, (id d, const char *k, long long *p),
   id v = mak4_get_string(d, k);
   return v && CFGetTypeID(v) == CFNumberGetTypeID() &&
          !CFNumberIsFloatType((void *)v) &&
          CFNumberGetValue((void *)v, kCFNumberSInt64Type, p))
FN(static int, vrect, (CGRect r),
   return isfinite(r.origin.x) && isfinite(r.origin.y) && isfinite(MX(r)) &&
          isfinite(MY(r)) && r.size.width > 0 && r.size.height > 0)
FN(static void, detach, (struct badges * s, struct run *r), s->run = 0,
   r->own = 0, s->plen = 0, IF(r->rs, DSK(r->rs)), IF(r->ps, DSK(r->ps)),
   IF(!--r->refs, free(r)))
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
recv_line(struct badges *s, const char *ln, size_t len)
{
	id d, o, ev, lbl;
	long long pid = 0, ver = 0;
	struct owner *cur = 0, *g;
	size_t i, cap;
	if (!len)
		return;
	d = MSG3(id, CLS("NSData"),
	         "dataWithBytesNoCopy:length:freeWhenDone:", void *,
	         (void *)ln, size_t, len, BOOL, NO);
	o = mak4_json_decode(d, 0);
	if (!K((ev = K(o, "NSDictionary") ? G(o, "event") : 0), "NSString"))
		return;
	if (CEQ(ev, "listening")) {
		s->listening = 1;
		ho_badges = s;
		try_handoff();
		return;
	}
	if (CEQ(ev, "serving")) {
		s->serving = 1;
		return;
	}
	if (!ji64(o, "pid", &pid) || pid <= 0 || pid > INT_MAX ||
	    !ji64(o, "pidVersion", &ver))
		return;
	for (i = 0; i < s->nown && !cur; i++)
		IF(s->owns[i].pid == (int)pid, cur = &s->owns[i]);
	if (CEQ(ev, "set")) {
		lbl = G(o, "label");
		if (!K(lbl, "NSString") ||
		    (cur && cur->ver == (int)ver && CFEqual(cur->label, lbl)))
			return;
		if (!cur) {
			if (s->nown >= s->ocap) {
				cap = s->ocap ? s->ocap * 2 : 8;
				if (!(g = realloc(s->owns, cap * sizeof(*g))))
					return;
				s->owns = g, s->ocap = cap;
			}
			cur = &s->owns[s->nown++], cur->pid = (int)pid,
			cur->label = 0;
		}
		IF(cur->label, CFRelease(cur->label)), cur->ver = (int)ver;
		cur->label = (CFStringRef)CFRetain(lbl);
	} else if ((CEQ(ev, "clear") || CEQ(ev, "exit")) && cur &&
	           cur->ver == (int)ver)
		CFRelease(cur->label), *cur = s->owns[--s->nown];
	else
		return;
	publish(s, 0);
}
static void
drain_pipe(struct run *r)
{
	char buf[4096], *g, *nl;
	ssize_t n;
	size_t need, cap, at;
	struct badges *s;
	while (r->fd >= 0 && (n = read(r->fd, buf, sizeof(buf))) != 0) {
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return;
		}
		if (!(s = r->own) || s->gen != r->gen)
			return;
		if ((need = s->plen + (size_t)n) > s->pcap) {
			for (cap = s->pcap ? s->pcap : 1024; cap < need;
			     cap *= 2)
				;
			if (!(g = realloc(s->pend, cap)))
				return;
			s->pend = g, s->pcap = cap;
		}
		memcpy(s->pend + s->plen, buf, (size_t)n), s->plen = need;
		for (at = 0; at < s->plen && (nl = memchr(s->pend + at, '\n',
		                                          s->plen - at));) {
			recv_line(s, s->pend + at,
			          (size_t)(nl - (s->pend + at)));
			if ((at = (size_t)(nl - s->pend) + 1,
			     !r->own || s->gen != r->gen))
				return;
		}
		IF(at && (s->plen -= at),
		   memmove(s->pend, s->pend + at, s->plen));
		IF(s->plen > 65536, s->plen = 0);
	}
	IF(r->fd >= 0 && r->rs, DSK(r->rs));
}
static int
wait_ch(pid_t pid, int ms)
{
	int st;
	pid_t r;
	if ((r = waitpid(pid, &st, WNOHANG)) == pid ||
	    (r < 0 && errno == ECHILD))
		return 1;
	if (mak4_exit_wait(pid, ms) != 1)
		return 0;
	while ((r = waitpid(pid, &st, 0)) < 0 && errno == EINTR)
		;
	return r == pid || (r < 0 && errno == ECHILD);
}
static void
stop_run(struct badges *s, int sync)
{
	struct run *r = s->run;
	if ((s->gen++, r)) {
		if (!r->reaped && r->child > 0) {
			kill(r->child, SIGTERM);
			if (sync) {
				if (!wait_ch(r->child, 2500))
					fprintf(stderr,
					        "Panel badges: mak4-dockd %d "
					        "ignored SIGTERM; SIGKILL\n",
					        r->child),
						kill(r->child, SIGKILL),
						wait_ch(r->child, 1000);
				r->reaped = 1;
			}
		}
		detach(s, r);
	}
	s->serving = s->listening = 0;
	IF(ho_badges == s, ho_badges = 0);
	IF(ho_session, ho_session->handoff = 0);
	IF(sync, publish(s, 1));
}
FN(static void, b_dealloc, (id self, SEL cmd), struct badges *s = ST(self);
   size_t i; for (stop_run(s, 0), IF(ho_badges == s, ho_badges = 0), i = 0;
                  i < s->nown; i++) CFRelease(s->owns[i].label);
   free(s->owns), free(s->pend), free(s->daemon), free(s->svc),
   MSUPER(void, self, objc_getClass("NSObject"), cmd))
id
mak4_dock_badges_create(const char *daemon, const char *service)
{
	static const struct mak4_method_desc m = { "dealloc", (IMP)b_dealloc,
	                                           0 };
	id o;
	if (!b_cls)
		b_cls = mak4_define_class("NSObject", "MAK4DockBadges_",
		                          sizeof(struct badges), &m, 1,
		                          &b_off);
	if (!b_cls || !(o = MID(MID((id)b_cls, "alloc"), "init")))
		return 0;
	ST(o)->daemon = daemon ? strdup(daemon) : 0;
	return ST(o)->svc = service ? strdup(service) : 0, mak4_ar(o);
}
FN(void, mak4_dock_badges_set_changed,
   (id o, Mak4DockBadgesChangedFn fn, void *c),
   IF(o, (ST(o)->changed = fn, ST(o)->changed_ctx = c)))
FN(void, mak4_dock_badges_set_died, (id o, Mak4DockBadgesDiedFn fn, void *c),
   IF(o, (ST(o)->died = fn, ST(o)->died_ctx = c)))
FN(int, mak4_dock_badges_running, (id o),
   return o && ST(o)->run && !ST(o)->run->reaped)
FN(void, mak4_dock_badges_stop, (id o),
   IF(o, (main_only(), stop_run(ST(o), 1))))
int
mak4_dock_badges_start(id o, id *error)
{
	struct badges *s;
	struct run *r;
	char penv[64], *av[3], **envp;
	int pfd[2] = { -1, -1 }, err = EINVAL, fl, rep = 0;
	size_t n = 0, i;
	posix_spawn_file_actions_t act;
	pid_t ch = 0;
	if (!o)
		return 0;
	if ((s = ST(o), main_only(), s->run && !s->run->reaped))
		return 1;
	IF(s->run, stop_run(s, 1));
	if (!s->daemon || !s->svc)
		goto err_out;
	if ((s->serving = s->listening = 0, pipe(pfd) < 0)) {
		err = errno;
		goto err_out;
	}
	fcntl(pfd[0], F_SETFD, FD_CLOEXEC), fcntl(pfd[1], F_SETFD, FD_CLOEXEC);
	IF((fl = fcntl(pfd[0], F_GETFL, 0)) >= 0,
	   fcntl(pfd[0], F_SETFL, fl | O_NONBLOCK));
	SN(penv, 64, "MAK4_DOCK_PARENT_PID=%d", (int)getpid());
	for (; environ && environ[n]; n++)
		;
	if (!(envp = malloc((n + 2) * sizeof(*envp)))) {
		err = ENOMEM;
		goto fd_out;
	}
	for (i = 0; i < n; i++)
		envp[i] = !strncmp(environ[i], "MAK4_DOCK_PARENT_PID=", 21) ?
		                  (rep = 1, penv) :
		                  environ[i];
	IF(!rep, envp[n++] = penv), envp[n] = 0, av[0] = s->daemon,
				    av[1] = s->svc, av[2] = 0;
	posix_spawn_file_actions_init(&act);
	posix_spawn_file_actions_addopen(&act, 0, "/dev/null", O_RDONLY, 0);
	posix_spawn_file_actions_adddup2(&act, pfd[1], 1);
	posix_spawn_file_actions_addclose(&act, pfd[0]);
	posix_spawn_file_actions_addclose(&act, pfd[1]);
	err = posix_spawn(&ch, s->daemon, &act, 0, av, envp);
	posix_spawn_file_actions_destroy(&act), free(envp), close(pfd[1]);
	if ((pfd[1] = -1, err))
		goto fd_out;
	if (!(r = calloc(1, sizeof(*r))))
		goto child_out;
	r->own = s, r->gen = ++s->gen, r->child = ch, r->fd = pfd[0],
	r->refs = 3;
	r->rs = DSC(DISPATCH_SOURCE_TYPE_READ, (uintptr_t)pfd[0], 0, DQ);
	r->ps = DSC(DISPATCH_SOURCE_TYPE_PROC, (uintptr_t)ch,
	            DISPATCH_PROC_EXIT, DQ);
	if (!r->rs || !r->ps) {
		IF(r->rs, DSR(r->rs)), IF(r->ps, DSR(r->ps)), free(r);
		goto child_out;
	}
	s->run = r;
	DSE(r->rs, ^{
	  IF(r->own && r->own->gen == r->gen, drain_pipe(r));
	});
	DSX(r->rs, ^{
	  IF(r->fd >= 0, (close(r->fd), r->fd = -1)), DSR(r->rs),
		  r->rs = 0, IF(!--r->refs, free(r));
	});
	DSE(r->ps, ^{
	  struct badges *own = r->own;
	  int st = 0, code = 1, srv;
	  if (!own || own->gen != r->gen ||
	      (drain_pipe(r), !r->own || r->own->gen != r->gen))
		  return;
	  if (!r->reaped && (r->reaped = 1)) {
		  while (waitpid(r->child, &st, 0) < 0 && errno == EINTR)
			  ;
		  code = WIFEXITED(st)   ? WEXITSTATUS(st) :
			 WIFSIGNALED(st) ? 128 + WTERMSIG(st) :
			                   1;
	  }
	  detach(own, r),
		  fprintf(stderr, "Panel badges: mak4-dockd exited (%d)\n",
		          code);
	  publish(own, 1), srv = own->serving,
			   own->serving = own->listening = 0;
	  IF(ho_badges == own, ho_badges = 0);
	  IF(ho_session, ho_session->handoff = 0);
	  IF(own->died, own->died(srv, own->died_ctx));
	});
	DSX(r->ps, ^{
	  DSR(r->ps), r->ps = 0, IF(!--r->refs, free(r));
	});
	return dispatch_resume(r->rs), dispatch_resume(r->ps), 1;
child_out:
	kill(ch, SIGKILL), wait_ch(ch, 1000), err = ENOMEM;
fd_out:
	IF(pfd[0] >= 0, close(pfd[0])), IF(pfd[1] >= 0, close(pfd[1]));
err_out:
	IF(error, *error = MSG3(id, CLS("NSError"),
	                        "errorWithDomain:code:userInfo:", id,
	                        NSPOSIXErrorDomain, long, (long)err, id, 0));
	return 0;
}
static void ds_adv(struct mak4_dock_session *s, int stage);
FN(static void, ds_rel, (struct mak4_dock_session * s),
   if (!__atomic_sub_fetch(&s->refs, 1, __ATOMIC_ACQ_REL))
           IF(s->target, CFRelease(s->target)),
   IF(s->done, Block_release(s->done)), IF(s->q, DSR(s->q)), free(s->root),
   free(s->state), free(s))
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
	if (ok)
		ok = ds_write_loaded(s);
	REF(s), dispatch_async(DQ, ^{
	  if (!s->stopped) {
		  if (ok) {
			  s->retired = 1;
			  ho_session = s;
			  try_handoff();
		  }
		  IF(s->done, s->done(ok));
	  }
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
	    !b->listening || b->serving || !b->svc || !b->run ||
	    b->run->reaped)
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
		if (st && st != 3) {
			ds_done(s, 0);
			return;
		}
		stage = 1;
	}
	if (stage == 1 && (!s->reuse || ds_req(s, "ping", 0))) {
		s->reuse = 0,
		SN(ex, PATH_MAX, "%s/build/mak4-inject", s->root),
		SN(pid, 32, "%d", s->dock);
		if (posix_spawn(&ch, ex, 0, 0, av, environ)) {
			ds_done(s, 0);
			return;
		}
		REF(s);
		if (!(ds = DSC(DISPATCH_SOURCE_TYPE_PROC, (uintptr_t)ch,
		               DISPATCH_PROC_EXIT, s->q))) {
			while ((r = waitpid(ch, &st, 0)) < 0 && errno == EINTR)
				;
			IF(!s->stopped,
			   OK_EX(r, ch, st) ? ds_adv(s, 2) : ds_done(s, 0)),
				ds_rel(s);
			return;
		}
		DSE(ds, ^{
		  int cst = 0;
		  pid_t cr;
		  while ((cr = waitpid(ch, &cst, WNOHANG)) < 0 &&
			 errno == EINTR)
			  ;
		  DSK(ds), IF(!s->stopped, OK_EX(cr, ch, cst) ? ds_adv(s, 2) :
			                                        ds_done(s, 0));
		});
		DSX(ds,
		    ^{
		      DSR(ds), ds_rel(s);
		    }),
			dispatch_resume(ds);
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
	  if (s->stopped) {
		  ds_rel(s);
		  return;
	  }
	  ok = SN(src, PATH_MAX, "%s/build/dock-background.dylib", s->root) <
		       PATH_MAX &&
	       mak4_file_digest(src, MAK4_MD5, sum) >= 0 &&
	       SN(s->copy, PATH_MAX, "%s/dock-background-%s.dylib", s->state,
		  sum) < PATH_MAX;
	  if (ok) {
		  SN(s->port, 128, "org.mak4.dock-background-%s", sum);
		  if (access(s->copy, F_OK)) {
			  SN(tmp, PATH_MAX, "%s/.dock-background.%d.%d",
			     s->state, getpid(), s->dock);
			  unlink(tmp);
			  ok = !copyfile(src, tmp, 0,
				         COPYFILE_DATA | COPYFILE_EXCL) &&
			       (!link(tmp, s->copy) || errno == EEXIST);
			  unlink(tmp);
		  }
	  }
	  if (!ok) {
		  ds_done(s, 0), ds_rel(s);
		  return;
	  }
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
CFDataRef
mak4_minimize_targets_query(void *val, CFDataRef req)
{
	CFMutableDataRef d = CFDataCreateMutable(0, 0);
	id h = val, wins, scrs, bg, w, ap, its, btns, it, pids, btn;
	struct Mak4MinimizeQuery q;
	struct Mak4MinimizeTarget t, best = { 0 };
	const struct Mak4MinimizeQuery *qp = 0;
	size_t i, j, m, k, ni, nb;
	double top, ba = -1, a;
	int hit = 0, have_target = 0;
	pid_t target_pid = 0;
	CGRect f, s, ov, wf, bf, *ic = &t.icon, *sc = &t.screen;
	CGPoint off;
	if (!val || !d)
		return d;
	if (req && CFDataGetLength(req)) {
		if (CFDataGetLength(req) != (CFIndex)sizeof(q))
			return d;
		memcpy(&q, CFDataGetBytePtr(req), sizeof(q)), qp = &q;
	}
	IF(!psnforpid, psnforpid = dlsym(RTLD_DEFAULT, "GetProcessForPID"));
	IF(!pidforpsn, pidforpsn = dlsym(RTLD_DEFAULT, "GetProcessPID"));
	if (qp && pidforpsn && !pidforpsn(qp->psn, &target_pid) &&
	    target_pid > 0)
		have_target = 1;
	scrs = mak4_screens();
	if ((!have_target && !psnforpid) || !C(scrs) ||
	    !(wins = mak4_ivar_obj(h, "_windows")))
		return d;
	bg = mak4_ivar_obj(h, "_background"), top = MY(mak4_frame(A(scrs, 0)));
	for (i = 0; i < C(wins); i++) {
		if (!MB((w = A(wins, i)), "isOnActiveSpace"))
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
			if (m >= ni)
				break;
			pids = G(it, "pids");
			if (!C(pids))
				continue;
			if (have_target) {
				int match = 0;
				for (k = 0; k < C(pids); k++)
					if (MSG(int, A(pids, k), "intValue") ==
					    target_pid) {
						match = 1;
						break;
					}
				if (!match)
					continue;
			}
			btn = A(btns, j);
			f = MSG2(CGRect, btn, "convertRect:toView:", CGRect,
			         MRECT(btn, "iconRect"), id, 0);
			*ic = MSG1(CGRect, w, "convertRectToScreen:", CGRect,
			           f);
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
				ov = vrect(qp->bounds) ?
				             CGRectIntersection(qp->bounds,
				                                *sc) :
				             CGRectNull;
				a = CGRectIsNull(ov) ?
				            0 :
				            ov.size.width * ov.size.height;
				IF(a > ba, (ba = a, best = t, hit = 1));
				continue;
			}
			for (k = 0; k < C(pids); k++) {
				pid_t cur_pid =
					MSG(int, A(pids, k), "intValue");
				if (psnforpid(cur_pid, t.psn))
					continue;
				if (!qp)
					APP(t);
				else if (!memcmp(t.psn, qp->psn,
				                 sizeof(t.psn))) {
					ov = vrect(qp->bounds) ?
					             CGRectIntersection(
							     qp->bounds, *sc) :
					             CGRectNull;
					a = CGRectIsNull(ov) ?
					            0 :
					            ov.size.width *
					                    ov.size.height;
					IF(a > ba,
					   (ba = a, best = t, hit = 1));
				}
			}
		}
	}
	return IF(qp && hit, APP(best)), d;
}
