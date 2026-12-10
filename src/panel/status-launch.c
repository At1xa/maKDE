#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <objc/message.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/proc.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../objc.h"
#include "../process.h"
#include "exit-wait.h"
#include "owner-watch.h"
#include "status-launch.h"
#include "status-record.h"
#include "status-startup.h"

extern char **environ;
typedef struct mak4_status_launches SL;
typedef struct mak4_owner_watch OW;
typedef struct mak4_status_startup SS;
struct li {
	SL *own;
	struct li *next;
	dispatch_source_t src;
	pid_t child, target;
	uint64_t birth;
	void (^fin)(int);
	int reaped;
};
struct mak4_status_launches {
	struct li *items;
	unsigned refs;
	int stopped;
};
struct mak4_owner_watch {
	dispatch_source_t src;
	void (^exited)(const OW *);
	pid_t pid;
	uint64_t birth;
	int cancelled;
};
#define IF(c, a) ((c) ? (void)(a) : (void)0)
#define RETV(c) \
        if (c)  \
        return
#define RET(c, v) \
        if (c)    \
        return (v)
#define MQ dispatch_get_main_queue()
#define PSRC(p)                                                           \
        dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC, (uintptr_t)(p), \
                               DISPATCH_PROC_EXIT, MQ)
#define FAD(a, b) posix_spawn_file_actions_adddup2(&act, a, b)
#define DCAN dispatch_source_cancel
#define DRES dispatch_resume
#define DREL dispatch_release
#define DSE dispatch_source_set_event_handler_f
#define DSC dispatch_source_set_cancel_handler_f
#define BCPY Block_copy
#define BREL Block_release
#define BIR mak4_status_owner_birth
#define FN(r, n, a, ...)    \
        r n a               \
        {                   \
                __VA_ARGS__ \
        }
#define SN(b, f, ...) \
        (snprintf(b, sizeof(b), f, __VA_ARGS__) >= (int)sizeof(b))
#define REAP(p, s)                                                  \
        for ((s) = 0; waitpid((p), &(s), 0) < 0 && errno == EINTR;) \
                ;

FN(uint64_t, mak4_status_owner_birth, (pid_t p),
   return mak4_process_birth(p, 1);)
FN(int, mak4_status_startup_pending, (const SS *s), return s->pending;)
FN(int, mak4_status_startup_finish, (SS * s),
   return s->pending ? (s->pending = 0, 1) : 0;)
FN(void, mak4_owner_watch_stop, (OW * w),
   IF(w && !w->cancelled, (w->cancelled = 1, DCAN(w->src)));)
FN(SL *, mak4_status_launches_create, (void), SL *l = calloc(1, sizeof(*l));
   return IF(l, l->refs = 1), l;)
FN(static void, on_cancel, (void *arg), struct li *i = arg; SL *l = i->own;
   DREL(i->src); BREL(i->fin); free(i); IF(!--l->refs, free(l));)
FN(
	static int, w_all, (int fd, const char *buf, size_t sz, int pw),
	size_t w = 0;
	ssize_t n; while (w < sz) {
		n = pw ? pwrite(fd, buf + w, sz - w, (off_t)w) :
		         write(fd, buf + w, sz - w);
		if (n < 0 && errno == EINTR)
			continue;
		RET(n <= 0, -1);
		w += (size_t)n;
	} return 0;)
int
mak4_status_record_forget(const char *path, pid_t pid)
{
	struct stat st;
	char *data = 0, *ln, *end, *nx, *out;
	ssize_t n;
	size_t sz, r = 0;
	int fd, res = -1;
	RET((fd = open(path, O_RDWR | O_CLOEXEC)) < 0,
	    errno == ENOENT ? 0 : -1);
	if (flock(fd, LOCK_EX) < 0 || fstat(fd, &st) < 0 || st.st_size < 0 ||
	    (sz = (size_t)st.st_size) == SIZE_MAX || !(data = malloc(sz + 1)))
		goto done;
	while (r < sz) {
		if ((n = read(fd, data + r, sz - r)) < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			goto done;
		r += (size_t)n;
	}
	for (data[sz] = 0, ln = out = data; ln < data + sz; ln = nx) {
		nx = memchr(ln, '\n', (size_t)(data + sz - ln));
		nx = nx ? nx + 1 : data + sz;
		if (strtol(ln, &end, 10) == pid && end > ln &&
		    (end == nx || (end + 1 == nx && *end == '\n')))
			continue;
		memmove(out, ln, (size_t)(nx - ln)), out += nx - ln;
	}
	IF(!w_all(fd, data, (sz = (size_t)(out - data)), 1),
	   res = ftruncate(fd, (off_t)sz));
done:
	return free(data), close(fd), res;
}
FN(int, mak4_status_startup_begin, (SS * s, const char *tok), char *end;
   long pid; unsigned long long b; int len; memset(s, 0, sizeof(*s));
   RET(!tok || !*tok, 1); RET(tok[0] < '1' || tok[0] > '9', 0);
   errno = 0, pid = strtol(tok, &end, 10);
   RET(errno || pid <= 0 || pid > INT_MAX || *end++ != '.' || !*end ||
               strspn(end, "0123456789") != strlen(end) ||
               (errno = 0, b = strtoull(end, 0, 10), errno || !b),
       0);
   RET(BIR((int)pid) != b, 1);
   len = snprintf(s->notice, sizeof(s->notice),
                  "org.mak4.panel.status-setup.%s", tok);
   RET(len < 0 || (size_t)len >= sizeof(s->notice), (s->notice[0] = 0, 0));
   return s->controller = (int)pid, s->pending = 1, 1;)
FN(OW *, mak4_owner_watch_update,
   (OW * old, pid_t pid, void (^exited)(const OW *)), OW *w;
   uint64_t b; RET(pid <= 0 || !exited, (mak4_owner_watch_stop(old), (OW *)0));
   b = BIR(pid);
   RET(old && !old->cancelled && old->pid == pid && b && old->birth == b, old);
   mak4_owner_watch_stop(old);
   RET(!(w = calloc(1, sizeof(*w))) || !(w->src = PSRC(pid)),
       (free(w), (OW *)0));
   RET(!(w->exited = BCPY(exited)),
       (DCAN(w->src), DRES(w->src), DREL(w->src), free(w), (OW *)0));
   w->pid = pid, w->birth = b;
   dispatch_source_set_event_handler(w->src,
                                     ^{
				       w->exited(w);
				     });
   dispatch_source_set_cancel_handler(w->src,
                                      ^{
					BREL(w->exited);
					DREL(w->src);
					free(w);
				      });
   return DRES(w->src), w;)
FN(
	static void, on_exit, (void *arg), struct li *it = arg, **cur;
	SL *l = it->own; int st, code;
	for (cur = &l->items; *cur; cur = &(*cur)->next) if (*cur == it) {
		*cur = it->next, it->next = 0;
		break;
	} RETV(it->reaped);
	it->reaped = 1; REAP(it->child, st);
	code = WIFEXITED(st)   ? WEXITSTATUS(st) :
	       WIFSIGNALED(st) ? 128 + WTERMSIG(st) :
	                         1;
	DCAN(it->src);
	IF(!l->stopped,
	   (IF(code, fprintf(stderr, "Panel: pid %d status update failed\n",
	                     it->target)),
	    it->fin(!code && BIR(it->target) == it->birth)));)
FN(
	void, mak4_status_launches_stop, (SL * l), struct li *it; int st;
	RETV(!l); for (l->stopped = 1; (it = l->items);) {
		l->items = it->next, it->next = 0;
		if (!it->reaped) {
			it->reaped = 1, mak4_exit_wait(it->child, -1);
			REAP(it->child, st);
		}
		DCAN(it->src);
	} IF(!--l->refs, free(l));)
static int
launch_blk(SL *l, const char *root, const char *stdir, pid_t pid,
           void (^fin)(int))
{
	char exe[PATH_MAX], rec[PATH_MAX], logp[PATH_MAX], pstr[32], ln[32];
	char *argv[6] = { exe, (char *)root, "on", "--pid", pstr, 0 };
	posix_spawn_file_actions_t act;
	struct li *it;
	uint64_t b;
	pid_t child = 0;
	int dn, lf, err, st, fd, rok = -1;
	RET(!l || l->stopped || !fin || !root || !stdir || !(b = BIR(pid)) ||
	            SN(exe, "%s/build/menubar-status", root) ||
	            SN(rec, "%s/status.pids", stdir) ||
	            SN(logp, "%s/status.log", stdir) || SN(pstr, "%d", pid),
	    0);
	if (pid > 0 &&
	    (fd = open(rec, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC,
	               0600)) >= 0) {
		IF(!flock(fd, LOCK_EX),
		   rok = w_all(fd, ln,
		               (size_t)snprintf(ln, sizeof(ln), "%d\n", pid),
		               0));
		close(fd);
	}
	RET(rok,
	    (fprintf(stderr, "Panel: cannot record status owner %d\n", pid),
	     0));
	dn = open("/dev/null", O_RDONLY), lf = open(logp, O_WRONLY | O_APPEND);
	posix_spawn_file_actions_init(&act);
	IF(dn >= 0, FAD(dn, 0)), IF(lf >= 0, (FAD(lf, 1), FAD(lf, 2)));
	err = posix_spawn(&child, exe, &act, 0, argv, environ);
	posix_spawn_file_actions_destroy(&act);
	IF(dn >= 0, close(dn)), IF(lf >= 0, close(lf));
	RET(err, (fprintf(stderr, "Panel: %s\n", strerror(err)), 0));
	if (!(it = calloc(1, sizeof(*it))) || !(it->fin = BCPY(fin)) ||
	    !(it->src = PSRC(child))) {
		IF(it, (BREL(it->fin), free(it)));
		REAP(child, st);
		return 0;
	}
	it->own = l, it->child = child, it->target = pid, it->birth = b;
	it->next = l->items, l->items = it, l->refs++;
	dispatch_set_context(it->src, it), DSE(it->src, on_exit);
	DSC(it->src, on_cancel), DRES(it->src);
	return 1;
}
FN(int, mak4_status_launch_c,
   (SL * l, const char *r, const char *s, pid_t p, void (*f)(int, void *),
    void *c),
   return f ? launch_blk(l, r, s, p,
                         ^(int ok) {
			   f(ok, c);
			 }) :
              0;)
FN(int, mak4_status_launch, (SL * l, id r, id s, pid_t p, void (^f)(int)),
   return launch_blk(l, r ? mak4_cstr(r) : 0, s ? mak4_cstr(s) : 0, p, f);)
