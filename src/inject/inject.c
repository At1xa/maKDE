#include <Block.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <mach-o/dyld_images.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach/mig_errors.h>
#include <pthread.h>
#include <ptrauth.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/proc.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "../process.h"
#include "api.h"
#include "task-port.h"
#define SELF mach_task_self()
#define OK KERN_SUCCESS
#define VMF(t, a, n) mach_vm_deallocate(t, a, n)
#define VMR(t, a, n, p, r) mach_vm_read_overwrite(t, a, n, (uintptr_t)(p), r)
#define TI(h, f, p, c) thread_info(h, f, (thread_info_t)(p), c)
#define EX(t, r, w, d) mach_port_extract_right(t, r, 19, w, d)
#define PM(p, r, n) mach_port_mod_refs(SELF, p, r, n)
#define VA(t, a, n) mach_vm_allocate(t, a, n, VM_FLAGS_ANYWHERE)
#define VW(t, a, p, n) mach_vm_write(t, a, (vm_offset_t)(p), (unsigned)(n))
#define SE(...) set_err(err, ecap, __VA_ARGS__)
#define CK(k, o) chk_kr(k, o, err, ecap)
#define MPT                                               \
        (MACH_PORT_TYPE_SEND | MACH_PORT_TYPE_SEND_ONCE | \
         MACH_PORT_TYPE_DEAD_NAME)
#define DN mach_dead_name_notification_t
#define RCV_R MACH_PORT_RIGHT_RECEIVE
#define SND_R MACH_PORT_RIGHT_SEND
#define PTK ptrauth_key_function_pointer
#define OFF(f) offsetof(Req, f)
#define TII THREAD_IDENTIFIER_INFO
#define TIIC THREAD_IDENTIFIER_INFO_COUNT
#define A64 ARM_THREAD_STATE64
#define A64C ARM_THREAD_STATE64_COUNT
extern char **environ;
extern const unsigned char mak4_bootstrap[], mak4_worker[],
	mak4_bootstrap_end[];
typedef struct {
	uint64_t create, worker, open, path, handle, pthread;
	uint32_t error, started, done, padding;
	uint64_t detach, self;
	uint64_t lookup, command, argument, consume, token1, token2, entry;
	uint64_t close, machThread, machSend;
	uint32_t workerPort, workerError, mode, reused;
	mach_msg_header_t msg;
	char reply[4096];
} Req;
typedef char chk_l[offsetof(Req, lookup) == 80 ? 1 : -1];
typedef char chk_ms[offsetof(Req, machSend) == 152 ? 1 : -1];
typedef char chk_w[offsetof(Req, workerPort) == 160 ? 1 : -1];
typedef char chk_m[offsetof(Req, msg) == 176 ? 1 : -1];
typedef char chk_r[offsetof(Req, reply) == 200 ? 1 : -1];
typedef char chk_s[sizeof(Req) == 4296 ? 1 : -1];
struct mem {
	task_t t;
	thread_t b;
	mach_vm_address_t c, d, s;
	mach_vm_size_t cn, dn, sn;
	mach_port_t o;
};
struct tcache {
	pid_t pid;
	task_t task;
};
struct dyld_proc_state {
	uint64_t ts;
	uint32_t cnt, icnt;
	uint8_t state;
};
typedef void (^dyld_ev_blk)(unsigned char, uint64_t, uint64_t,
                            const unsigned char *, const char *);
static struct {
	void *(*create)(task_t, uint64_t, kern_return_t *);
	void (*state)(void *, struct dyld_proc_state *);
	void (*rel)(void *);
	void *(*notify)(task_t, dispatch_queue_t, dyld_ev_blk, void (^)(void),
	                kern_return_t *);
	void (*notify_main)(void *, void (^)(void));
	void (*notify_rel)(void *);
} dyld_api;
static pthread_once_t dyld_once = PTHREAD_ONCE_INIT;
static dispatch_semaphore_t dyld_sem;
static int dyld_waiters;
static pthread_mutex_t tlock = PTHREAD_MUTEX_INITIALIZER;
static struct tcache *tlist;
static size_t ntasks, cap_tasks;
static pthread_once_t loc_once = PTHREAD_ONCE_INIT;
static struct dyld_all_image_infos loc_img;
static int loc_ok;
static char loc_err[256];
static uint64_t
now_ns(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}
static void
rel(task_t t, mach_port_t p)
{
	mach_port_type_t ty = 0;
	if (MACH_PORT_VALID(p) && !mach_port_type(t, p, &ty) && (ty & MPT))
		mach_port_deallocate(t, p);
}
static int
tdead(thread_t h)
{
	thread_basic_info_data_t inf;
	mach_msg_type_number_t n = THREAD_BASIC_INFO_COUNT;
	kern_return_t r = TI(h, THREAD_BASIC_INFO, &inf, &n);
	return r == KERN_INVALID_ARGUMENT || r == KERN_TERMINATED ||
	       r == MACH_SEND_INVALID_DEST || r == MACH_RCV_PORT_DIED ||
	       r == MIG_SERVER_DIED ||
	       (!r && inf.run_state == TH_STATE_HALTED);
}
static int
tdead_task(task_t t)
{
	mach_port_type_t ty = 0;
	pid_t pid = 0;
	if (!MACH_PORT_VALID(t) || mach_port_type(SELF, t, &ty) ||
	    (ty & MACH_PORT_TYPE_DEAD_NAME))
		return 1;
	return pid_for_task(t, &pid) != OK || pid <= 0;
}
static void
drain_dn(mach_port_t rx, mach_port_t a, mach_port_t b)
{
	union {
		DN n;
		char buf[sizeof(DN) + MAX_TRAILER_SIZE];
	} m;
	while (!mach_msg(&m.n.not_header, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0,
	                 sizeof(m), rx, 0, 0))
		if (m.n.not_header.msgh_id == MACH_NOTIFY_DEAD_NAME) {
			if (MACH_PORT_VALID(a) && m.n.not_port == a)
				rel(SELF, a);
			else if (MACH_PORT_VALID(b) && m.n.not_port == b)
				rel(SELF, b);
		}
}
static int
wait_task_slice(task_t t, mach_msg_timeout_t ms)
{
	union {
		DN n;
		char b[sizeof(DN) + MAX_TRAILER_SIZE];
	} m;
	mach_port_t rx = 0, pv = 0;
	int dead = 0;
	if (tdead_task(t) || mach_port_allocate(SELF, RCV_R, &rx))
		return tdead_task(t);
	if (!mach_port_request_notification(SELF, t, MACH_NOTIFY_DEAD_NAME, 0,
	                                    rx, MACH_MSG_TYPE_MAKE_SEND_ONCE,
	                                    &pv)) {
		rel(SELF, pv);
		if (!mach_msg(&m.n.not_header, MACH_RCV_MSG | MACH_RCV_TIMEOUT,
		              0, sizeof(m), rx, ms, 0) &&
		    m.n.not_header.msgh_id == MACH_NOTIFY_DEAD_NAME &&
		    m.n.not_port == t)
			rel(SELF, t), dead = 1;
		else {
			pv = 0;
			mach_port_request_notification(
				SELF, t, MACH_NOTIFY_DEAD_NAME, 0,
				MACH_PORT_NULL, MACH_MSG_TYPE_MAKE_SEND_ONCE,
				&pv);
			rel(SELF, pv);
			drain_dn(rx, t, 0);
		}
	} else
		rel(SELF, pv), dead = tdead_task(t);
	return PM(rx, RCV_R, -1), dead || tdead_task(t);
}
static int
wait_dead(task_t t, thread_t w, mach_msg_timeout_t ms)
{
	union {
		DN n;
		char b[sizeof(DN) + MAX_TRAILER_SIZE];
	} m;
	mach_port_t rx = 0, pv = 0;
	uint64_t end = ms ? now_ns() + (uint64_t)ms * 1000000ULL : 0, now;
	mach_msg_timeout_t sl;
	kern_return_t r, rw, rt;
	int ex = 0;
	if (tdead(w) || tdead_task(t) || mach_port_allocate(SELF, RCV_R, &rx))
		return tdead(w) || tdead_task(t);
	rw = mach_port_request_notification(SELF, w, MACH_NOTIFY_DEAD_NAME, 0,
	                                    rx, MACH_MSG_TYPE_MAKE_SEND_ONCE,
	                                    &pv);
	rel(SELF, pv);
	pv = 0;
	rt = mach_port_request_notification(SELF, t, MACH_NOTIFY_DEAD_NAME, 0,
	                                    rx, MACH_MSG_TYPE_MAKE_SEND_ONCE,
	                                    &pv);
	rel(SELF, pv);
	while (!ex && !tdead(w) && !tdead_task(t)) {
		if (ms) {
			now = now_ns();
			if (now >= end)
				break;
			sl = (mach_msg_timeout_t)((end - now + 999999ULL) /
			                          1000000ULL);
			if (sl > 250)
				sl = 250;
		} else
			sl = 250;
		r = mach_msg(&m.n.not_header, MACH_RCV_MSG | MACH_RCV_TIMEOUT,
		             0, sizeof(m), rx, sl, 0);
		if (r == OK &&
		    m.n.not_header.msgh_id == MACH_NOTIFY_DEAD_NAME) {
			if (m.n.not_port == w)
				rel(SELF, w), ex = 1;
			else if (m.n.not_port == t)
				rel(SELF, t), ex = 1;
		} else if (r != MACH_RCV_TIMED_OUT)
			break;
	}
	if (!rw) {
		pv = 0;
		mach_port_request_notification(
			SELF, w, MACH_NOTIFY_DEAD_NAME, 0, MACH_PORT_NULL,
			MACH_MSG_TYPE_MAKE_SEND_ONCE, &pv);
		rel(SELF, pv);
	}
	if (!rt) {
		pv = 0;
		mach_port_request_notification(
			SELF, t, MACH_NOTIFY_DEAD_NAME, 0, MACH_PORT_NULL,
			MACH_MSG_TYPE_MAKE_SEND_ONCE, &pv);
		rel(SELF, pv);
	}
	drain_dn(rx, w, t);
	return PM(rx, RCV_R, -1), ex || tdead(w) || tdead_task(t);
}
static int
worker_done(task_t t, mach_port_t rem, unsigned ms)
{
	mach_port_t w = 0;
	mach_msg_type_name_t d;
	mach_port_type_t ty = 0;
	kern_return_t r;
	int ex;
	if (EX(t, rem, &w, &d))
		return r = mach_port_type(t, rem, &ty),
		       r == KERN_INVALID_NAME ||
		               (!r && (ty & MACH_PORT_TYPE_DEAD_NAME));
	ex = wait_dead(t, w, ms);
	return rel(SELF, w), ex;
}
static int
reclaim_task(struct mem *m, uint64_t bid, unsigned ms)
{
	Req rq;
	mach_port_t w = 0, rem;
	mach_msg_type_name_t d;
	mach_vm_size_t got, hdr = OFF(reply);
	thread_t lb = m->b, th;
	uint64_t end = ms ? now_ns() + (uint64_t)ms * 1000000ULL : 0, now;
	mach_msg_timeout_t sl;
	int ok = 0, bad = 0, al;
	if (m->dn < hdr || !m->cn)
		return 1;
	for (;;) {
		got = 0;
		if (VMR(m->t, m->d, hdr, &rq, &got) || got != hdr)
			break;
		if (bid || lb) {
			if (!rq.started)
				goto wait;
			if (!(th = lb)) {
				thread_act_array_t a;
				mach_msg_type_number_t n, sz, i;
				thread_identifier_info_data_t ti;
				if (!task_threads(m->t, &a, &n)) {
					for (i = 0; i < n; i++) {
						sz = TIIC;
						if (!th &&
						    !TI(a[i], TII, &ti, &sz) &&
						    ti.thread_id == bid)
							th = a[i];
						else
							rel(SELF, a[i]);
					}
					VMF(SELF, (uintptr_t)a,
					    n * sizeof(*a));
				}
			}
			if (th) {
				al = thread_terminate(th) && !tdead(th);
				if (!lb)
					rel(SELF, th);
				if (al)
					goto wait;
			}
			bad |= VMF(m->t, m->s, m->sn) != OK, bid = 0;
			if (lb)
				rel(SELF, lb), m->b = 0, lb = 0;
			m->s = 0, m->sn = 0;
		}
		if (rq.started && rq.error) {
			ok = 1;
			break;
		}
		if (MACH_PORT_VALID(rem = rq.workerPort)) {
			if (!EX(m->t, rem, &w, &d)) {
				now = now_ns();
				sl = !ms ? 0 :
				     end > now ?
				           (mach_msg_timeout_t)((end - now +
				                                 999999ULL) /
				                                1000000ULL) :
				           1;
				ok = wait_dead(m->t, w, sl);
				if (ok)
					rel(m->t, rem);
			} else {
				mach_port_type_t ty = 0;
				kern_return_t tr =
					mach_port_type(m->t, rem, &ty);
				if (tr == KERN_INVALID_NAME ||
				    (!tr && (ty & MACH_PORT_TYPE_DEAD_NAME)))
					rel(m->t, rem), ok = 1;
				else if (tdead_task(m->t))
					break;
				else
					goto wait;
			}
			break;
		}
		if (rq.done) {
			ok = 1;
			break;
		}
wait:
		if (ms) {
			now = now_ns();
			if (now >= end)
				break;
			sl = (mach_msg_timeout_t)((end - now + 999999ULL) /
			                          1000000ULL);
			if (sl > 100)
				sl = 100;
		} else
			sl = 100;
		if (wait_task_slice(m->t, sl))
			break;
	}
	if (ok) {
		rel(m->t, m->o);
		if (VMF(m->t, m->c, m->cn) != OK)
			ok = 0;
		if (VMF(m->t, m->d, m->dn) != OK)
			ok = 0;
	}
	return rel(SELF, w), ok && !bad ? 0 : 1;
}
int
mak4_inject_reclaim(pid_t pid, uint64_t id, uint64_t c, uint64_t cn,
                    uint64_t d, uint64_t dn, uint32_t o, uint64_t b,
                    uint64_t s, uint64_t sn)
{
	struct mem m = { 0, 0, c, d, s, cn, dn, sn, o };
	int r;
	if (!id || mak4_process_birth(pid, 0) != id)
		return 0;
	if (mak4_task_for_pid(pid, &m.t) != OK)
		return 1;
	if (mak4_process_birth(pid, 0) != id)
		return rel(SELF, m.t), 0;
	r = reclaim_task(&m, b, 0), rel(SELF, m.t);
	return !r || mak4_process_birth(pid, 0) != id ? 0 : 1;
}
static int
defer_reclaim(const struct mem *m)
{
	char exe[PATH_MAX], res[PATH_MAX], vals[10][32], *av[13], *sl;
	const char *ov;
	uint32_t cap = sizeof(exe);
	uint64_t num[10] = { 0 };
	thread_identifier_info_data_t ti;
	mach_msg_type_number_t cnt = THREAD_IDENTIFIER_INFO_COUNT;
	posix_spawn_file_actions_t fa;
	posix_spawnattr_t attr;
	pid_t tgt, ch;
	int r, st;
	unsigned i;
	if (pid_for_task(m->t, &tgt) || tgt <= 0)
		return 0;
	if ((ov = getenv("MAK4_RECLAIMER")) && *ov) {
		if (strlen(ov) >= sizeof(res))
			return ENAMETOOLONG;
		strcpy(res, ov);
	} else {
		if (_NSGetExecutablePath(exe, &cap) || !realpath(exe, res) ||
		    !(sl = strrchr(res, '/')))
			return ENOENT;
		if ((size_t)(sl - res) + 14 > sizeof(res))
			return ENAMETOOLONG;
		strcpy(sl + 1, "mak4-reclaim");
	}
	num[0] = (uint64_t)tgt, num[1] = mak4_process_birth(tgt, 0);
	num[2] = m->c, num[3] = m->cn, num[4] = m->d, num[5] = m->dn;
	num[6] = m->o;
	if (m->b) {
		if (TI(m->b, TII, &ti, &cnt))
			return EIO;
		num[7] = ti.thread_id, num[8] = m->s, num[9] = m->sn;
	}
	if (!num[1])
		return ESRCH;
	av[0] = res, av[1] = "--detach", av[12] = 0;
	for (i = 0; i < 10; i++)
		snprintf(vals[i], 32, "%llu", (unsigned long long)num[i]),
			av[i + 2] = vals[i];
	if ((r = posix_spawn_file_actions_init(&fa)))
		return r;
	for (i = 0; i < 3; i++)
		if ((r = posix_spawn_file_actions_addopen(&fa, (int)i,
		                                          "/dev/null", 2, 0)))
			goto out;
	if ((r = posix_spawnattr_init(&attr)))
		goto out;
	if (!(r = posix_spawnattr_setflags(&attr, 0x4000)))
		r = posix_spawn(&ch, res, &fa, &attr, av, environ);
	posix_spawnattr_destroy(&attr);
	if (!r) {
		do
			r = waitpid(ch, &st, 0) < 0 ? errno : 0;
		while (r == EINTR);
		if (!r && (!WIFEXITED(st) || WEXITSTATUS(st)))
			r = EIO;
	}
out:
	return posix_spawn_file_actions_destroy(&fa), r;
}
struct cf_rl_src_ctx {
	long v;
	void *p[9];
};
typedef void (*lw_ls_cb_fn)(uint32_t, double, const void *, const void *,
                            void *, int, const void *);
struct lw_ctx {
	void *rl, *src;
	void (*src_sig)(void *);
	void (*rl_wake)(void *);
	void (*rl_stop)(void *);
	dispatch_semaphore_t sem;
	int active, use_rl, refs;
};
static pthread_mutex_t lw_lock = PTHREAD_MUTEX_INITIALIZER;
static void
lw_release(void *p)
{
	struct lw_ctx *c = p;
	if (__atomic_sub_fetch(&c->refs, 1, __ATOMIC_ACQ_REL) == 0) {
		if (c->sem)
			dispatch_release(c->sem);
		free(c);
	}
}
static void
lw_nop(void *info)
{
	(void)info;
}
static void
lw_wake(struct lw_ctx *w)
{
	pthread_mutex_lock(&lw_lock);
	if (w->active) {
		if (w->use_rl)
			w->src_sig(w->src), w->rl_wake(w->rl);
		else if (w->sem)
			dispatch_semaphore_signal(w->sem);
	}
	pthread_mutex_unlock(&lw_lock);
}
static void
lw_sig_f(void *p)
{
	lw_wake(p);
}
static void
lw_ls_cb(uint32_t code, double ts, const void *data, const void *asn,
         void *ctx, int sid, const void *nid)
{
	struct lw_ctx *w = ctx;
	(void)code, (void)ts, (void)data, (void)asn, (void)sid, (void)nid;
	pthread_mutex_lock(&lw_lock);
	if (w->active && w->use_rl)
		w->src_sig(w->src), w->rl_stop(w->rl);
	pthread_mutex_unlock(&lw_lock);
}
static dispatch_source_t
lw_src(dispatch_source_type_t ty, uintptr_t h, uintptr_t mask,
       dispatch_queue_t q, struct lw_ctx *w, dispatch_function_t fn)
{
	dispatch_source_t ds = dispatch_source_create(ty, h, mask, q);
	if (!ds)
		return NULL;
	__atomic_add_fetch(&w->refs, 1, __ATOMIC_RELAXED);
	dispatch_set_context(ds, w);
	dispatch_source_set_event_handler_f(ds, fn);
	dispatch_source_set_cancel_handler_f(ds, lw_release);
	if (ty == DISPATCH_SOURCE_TYPE_TIMER)
		dispatch_source_set_timer(
			ds, dispatch_time(DISPATCH_TIME_NOW, 50000000LL),
			50000000ULL, 10000000ULL);
	return dispatch_resume(ds), ds;
}
static pid_t
find_pid_excl(const char *name, pid_t old)
{
	pid_t pids[4096];
	char found[2 * MAXCOMLEN + 1];
	int n = proc_listallpids(pids, sizeof(pids)), i;
	for (i = 0; i < n; i++)
		if (pids[i] > 0 && pids[i] != old &&
		    proc_name(pids[i], found, sizeof(found)) > 0 &&
		    !strcmp(found, name))
			return pids[i];
	return 0;
}
static void
dyld_init(void)
{
	dyld_api.create = dlsym(RTLD_DEFAULT, "_dyld_process_info_create");
	dyld_api.state = dlsym(RTLD_DEFAULT, "_dyld_process_info_get_state");
	dyld_api.rel = dlsym(RTLD_DEFAULT, "_dyld_process_info_release");
	dyld_api.notify = dlsym(RTLD_DEFAULT, "_dyld_process_info_notify");
	dyld_api.notify_main =
		dlsym(RTLD_DEFAULT, "_dyld_process_info_notify_main");
	dyld_api.notify_rel =
		dlsym(RTLD_DEFAULT, "_dyld_process_info_notify_release");
	dyld_sem = dispatch_semaphore_create(0);
}
static void
dyld_wake_all(void)
{
	int n = __atomic_load_n(&dyld_waiters, __ATOMIC_ACQUIRE);
	int i;
	for (i = 0; i < (n > 1 ? n : 1); i++)
		dispatch_semaphore_signal(dyld_sem);
}
static int
dyld_proc_ready(task_t task)
{
	kern_return_t kr = 0;
	void *info = dyld_api.create(task, 0, &kr);
	if (info) {
		struct dyld_proc_state st = { 0 };
		dyld_api.state(info, &st);
		dyld_api.rel(info);
		if (st.state >= 0x50 && st.state < 0x60)
			return 1;
		if (st.state >= 0x60)
			return -1;
		return 0;
	}
	{
		task_dyld_info_data_t ti;
		mach_msg_type_number_t cnt = TASK_DYLD_INFO_COUNT;
		if (task_info(task, TASK_DYLD_INFO, (task_info_t)&ti, &cnt))
			return -1;
		return 0;
	}
}
static int
wait_libsystem_fb(task_t task, uint64_t dl)
{
	size_t off =
		offsetof(struct dyld_all_image_infos, libSystemInitialized);
	dispatch_semaphore_t rsem = NULL;
	int rdy = 0;
	do {
		task_dyld_info_data_t ti;
		mach_msg_type_number_t cnt = TASK_DYLD_INFO_COUNT;
		mach_vm_size_t sz = 0;
		unsigned char done = 0;
		if (task_info(task, TASK_DYLD_INFO, (task_info_t)&ti, &cnt))
			rdy = -1;
		else if (!ti.all_image_info_addr)
			rdy = 0;
		else if (ti.all_image_info_format !=
		         TASK_DYLD_ALL_IMAGE_INFO_64)
			rdy = -1;
		else if (!VMR(task, ti.all_image_info_addr + off, 1, &done,
		              &sz) &&
		         sz == 1)
			rdy = done ? 1 : 0;
		if (!rdy) {
			uint64_t now = now_ns(), wait_ns = 1000000ULL;
			if (now >= dl)
				break;
			if (dl - now < wait_ns)
				wait_ns = dl - now;
			if (!rsem && !(rsem = dispatch_semaphore_create(0)))
				break;
			dispatch_semaphore_wait(
				rsem, dispatch_time(DISPATCH_TIME_NOW,
				                    (int64_t)wait_ns));
		}
	} while (!rdy && now_ns() <= dl);
	if (rsem)
		dispatch_release(rsem);
	return rdy;
}
static int
wait_main_ready(task_t task, uint64_t dl)
{
	__block int main_seen = 0, exit_seen = 0;
	void (^ex_blk)(void) = NULL, (^mn_blk)(void) = NULL;
	dispatch_queue_t q;
	dispatch_semaphore_t rsem = NULL;
	void *notif = NULL;
	int rdy;
	pthread_once(&dyld_once, dyld_init);
	if (!dyld_api.create || !dyld_api.state || !dyld_api.rel)
		return wait_libsystem_fb(task, dl);
	if ((rdy = dyld_proc_ready(task)) != 0)
		return rdy;
	q = dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0);
	__atomic_add_fetch(&dyld_waiters, 1, __ATOMIC_ACQ_REL);
	do {
		uint64_t now;
		if (!notif && dyld_api.notify && dyld_api.notify_main &&
		    dyld_api.notify_rel && dyld_sem) {
			kern_return_t kr = 0;
			if (!ex_blk)
				ex_blk = Block_copy(^{
				  __atomic_store_n(&exit_seen, 1,
					           __ATOMIC_RELEASE);
				  dyld_wake_all();
				});
			if (ex_blk)
				notif = dyld_api.notify(
					task, q,
					^(unsigned char u, uint64_t t,
					  uint64_t mh,
					  const unsigned char *uuid,
					  const char *p) {
					  (void)u, (void)t, (void)mh,
						  (void)uuid, (void)p;
					},
					ex_blk, &kr);
			if (notif) {
				if (!mn_blk)
					mn_blk = Block_copy(^{
					  __atomic_store_n(&main_seen, 1,
						           __ATOMIC_RELEASE);
					  dyld_wake_all();
					});
				if (mn_blk)
					dyld_api.notify_main(notif, mn_blk);
			}
		}
		if (__atomic_load_n(&exit_seen, __ATOMIC_ACQUIRE)) {
			rdy = -1;
			break;
		}
		if (__atomic_load_n(&main_seen, __ATOMIC_ACQUIRE)) {
			rdy = 1;
			break;
		}
		if ((rdy = dyld_proc_ready(task)) != 0)
			break;
		now = now_ns();
		if (now >= dl)
			break;
		if (notif) {
			dispatch_semaphore_wait(
				dyld_sem, dispatch_time(DISPATCH_TIME_NOW,
				                        (int64_t)(dl - now)));
		} else {
			uint64_t wait_ns = 1000000ULL;
			if (dl - now < wait_ns)
				wait_ns = dl - now;
			if (!rsem && !(rsem = dispatch_semaphore_create(0)))
				break;
			dispatch_semaphore_wait(
				rsem, dispatch_time(DISPATCH_TIME_NOW,
				                    (int64_t)wait_ns));
		}
	} while (now_ns() <= dl);
	__atomic_sub_fetch(&dyld_waiters, 1, __ATOMIC_ACQ_REL);
	if (notif)
		dyld_api.notify_rel(notif);
	if (mn_blk)
		Block_release(mn_blk);
	if (ex_blk)
		Block_release(ex_blk);
	if (rsem)
		dispatch_release(rsem);
	return rdy;
}
pid_t
mak4_launch_wait(const char *name, pid_t old, int timeout, const char **err)
{
	uint64_t dl =
		now_ns() + (timeout > 0 ? (uint64_t)timeout * 1000000ULL : 0);
	pid_t pid = find_pid_excl(name, old);
	task_t task = 0;
	int rdy = 0;
	if (!pid && timeout > 0) {
		static const uint32_t codes[4] = { 0x100, 0x110, 0x120,
		                                   0x231 };
		void *(*rl_cur)(void);
		void *(*src_new)(void *, long, struct cf_rl_src_ctx *);
		void (*rl_add)(void *, void *, void *);
		void (*rl_rem)(void *, void *, void *);
		void (*src_sig)(void *);
		void (*rl_wake)(void *);
		int32_t (*rl_run)(void *, double, unsigned char);
		void (*rl_stop)(void *);
		void (*cf_rel)(const void *);
		void *const *p_mode;
		void *mode = NULL, *rl = NULL, *src = NULL;
		const void *(*ls_sched)(int, lw_ls_cb_fn, void *, const void *,
		                        void *, void *);
		int32_t (*ls_mod)(const void *, uint32_t, const uint32_t *,
		                  uint32_t, const uint32_t *, const void *,
		                  const void *);
		int32_t (*ls_unsched)(const void *);
		dispatch_queue_t q;
		dispatch_source_t ds_p = NULL, ds_t = NULL;
		struct cf_rl_src_ctx sc = { 0,
		                            { NULL, NULL, NULL, NULL, NULL,
			                      NULL, NULL, NULL,
			                      (void *)lw_nop } };
		struct lw_ctx *w;
		const void *nid = NULL;
		void *cf, *ls;
		int ls_reg = 0, use_rl = 0;
		if ((w = calloc(1, sizeof(*w)))) {
			w->refs = 1;
			cf = dlopen("/System/Library/Frameworks/"
			            "CoreFoundation.framework/CoreFoundation",
			            RTLD_LAZY);
			rl_cur = cf ? dlsym(cf, "CFRunLoopGetCurrent") : NULL;
			src_new =
				cf ? dlsym(cf, "CFRunLoopSourceCreate") : NULL;
			rl_add = cf ? dlsym(cf, "CFRunLoopAddSource") : NULL;
			rl_rem =
				cf ? dlsym(cf, "CFRunLoopRemoveSource") : NULL;
			src_sig =
				cf ? dlsym(cf, "CFRunLoopSourceSignal") : NULL;
			rl_wake = cf ? dlsym(cf, "CFRunLoopWakeUp") : NULL;
			rl_run = cf ? dlsym(cf, "CFRunLoopRunInMode") : NULL;
			rl_stop = cf ? dlsym(cf, "CFRunLoopStop") : NULL;
			cf_rel = cf ? dlsym(cf, "CFRelease") : NULL;
			p_mode =
				cf ? dlsym(cf, "kCFRunLoopDefaultMode") : NULL;
			mode = p_mode ? *p_mode : NULL;
			if (rl_cur && src_new && rl_add && rl_rem && src_sig &&
			    rl_wake && rl_run && rl_stop && cf_rel && mode &&
			    (rl = rl_cur()) && (src = src_new(NULL, 0, &sc))) {
				rl_add(rl, src, mode);
				use_rl = w->use_rl = 1;
				w->rl = rl, w->src = src;
				w->src_sig = src_sig, w->rl_wake = rl_wake,
				w->rl_stop = rl_stop;
			} else if (!(w->sem = dispatch_semaphore_create(0))) {
				free(w);
				w = NULL;
			}
		}
		if (w) {
			w->active = 1;
			if (use_rl) {
				ls = dlopen(
					"/System/Library/Frameworks/"
					"CoreServices.framework/Frameworks/"
					"LaunchServices.framework/"
					"LaunchServices",
					RTLD_LAZY);
				ls_sched = ls ? dlsym(ls, "_LSScheduleNotifica"
				                          "tionFunc"
				                          "tion") :
				                NULL;
				ls_mod = ls ? dlsym(ls,
				                    "_LSModifyNotification") :
				              NULL;
				ls_unsched = ls ? dlsym(ls, "_LSUnscheduleNoti"
				                            "ficationFu"
				                            "nction") :
				                  NULL;
				if (ls_sched && ls_mod && ls_unsched &&
				    (nid = ls_sched(-2, lw_ls_cb, w, NULL, rl,
				                    mode))) {
					if (ls_mod(nid, 4, codes, 0, NULL,
					           NULL, NULL) == 0)
						ls_reg = 1;
					else
						ls_unsched(nid), nid = NULL;
				}
			}
			q = dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,
			                              0);
			if (old > 0)
				ds_p = lw_src(DISPATCH_SOURCE_TYPE_PROC,
				              (uintptr_t)old,
				              DISPATCH_PROC_EXIT, q, w,
				              lw_sig_f);
			if (!ls_reg)
				ds_t = lw_src(DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
				              q, w, lw_sig_f);
			while (!(pid = find_pid_excl(name, old))) {
				uint64_t now = now_ns();
				if (now >= dl)
					break;
				if (use_rl)
					rl_run(rl,
					       (double)(dl - now) /
					               1000000000.0,
					       1);
				else
					dispatch_semaphore_wait(
						w->sem,
						dispatch_time(
							DISPATCH_TIME_NOW,
							(int64_t)(dl - now)));
			}
			pthread_mutex_lock(&lw_lock);
			w->active = 0;
			pthread_mutex_unlock(&lw_lock);
			if (ds_t)
				dispatch_source_cancel(ds_t),
					dispatch_release(ds_t);
			if (ds_p)
				dispatch_source_cancel(ds_p),
					dispatch_release(ds_p);
			if (nid)
				ls_unsched(nid);
			if (use_rl)
				rl_rem(rl, src, mode), cf_rel(src);
			lw_release(w);
		}
	}
	if (!pid)
		return *err = "the process did not start", -1;
	if (mak4_task_for_pid(pid, &task))
		return *err = "task_for_pid failed for the new process", -1;
	{
		uint64_t rdy_dl = now_ns() + 2000000000ULL;
		if (dl > rdy_dl)
			rdy_dl = dl;
		rdy = wait_main_ready(task, rdy_dl);
	}
	mach_port_deallocate(SELF, task);
	if (rdy != 1)
		return *err = rdy < 0 ? "dyld information unreadable" :
		                        "libSystem did not initialize in time",
		       -1;
	return pid;
}

static int
set_err(char *err, size_t cap, const char *fmt, ...)
{
	va_list ap;
	if (err && cap)
		va_start(ap, fmt), vsnprintf(err, cap, fmt, ap), va_end(ap);
	return -1;
}
static int
chk_kr(kern_return_t kr, const char *op, char *err, size_t ecap)
{
	return kr == OK ? 0 : SE("%s: %s", op, mach_error_string(kr));
}
static int
rd_rem(task_t t, mach_vm_address_t a, void *out, size_t n, char *err,
       size_t ecap)
{
	mach_vm_size_t got = 0;
	kern_return_t kr = VMR(t, a, n, out, &got);
	if (kr != OK)
		return SE("read target: %s", mach_error_string(kr));
	return got == n ? 0 : SE("short target read");
}
static int
rd_imgs(task_t t, struct dyld_all_image_infos *out, char *err, size_t ecap)
{
	task_dyld_info_data_t ti = { 0 };
	mach_msg_type_number_t cnt = TASK_DYLD_INFO_COUNT;
	size_t pre =
		offsetof(struct dyld_all_image_infos, sharedCacheBaseAddress) +
		sizeof(uintptr_t);
	if (CK(task_info(t, TASK_DYLD_INFO, (task_info_t)&ti, &cnt), "dyld"))
		return -1;
	if (ti.all_image_info_format != TASK_DYLD_ALL_IMAGE_INFO_64 ||
	    ti.all_image_info_size < pre)
		return SE("unsupported target dyld info");
	memset(out, 0, sizeof(*out));
	if (rd_rem(t, ti.all_image_info_addr, out, pre, err, ecap))
		return -1;
	return out->version < 15 ? SE("unsupported dyld version") : 0;
}
static void
init_local(void)
{
	loc_ok = rd_imgs(SELF, &loc_img, loc_err, sizeof(loc_err)) == 0;
}
void
mak4_inject_forget(pid_t pid)
{
	size_t i;
	pthread_mutex_lock(&tlock);
	for (i = 0; i < ntasks; i++)
		if (tlist[i].pid == pid) {
			rel(SELF, tlist[i].task), tlist[i] = tlist[--ntasks];
			break;
		}
	pthread_mutex_unlock(&tlock);
}
static kern_return_t
insert_done_port(task_t task, mach_port_t rx, mach_port_t *out)
{
	mach_port_t rem = 0;
	kern_return_t kr = KERN_FAILURE;
	unsigned i;
	*out = 0;
	for (i = 0; i < 128; i++) {
		if ((kr = mach_port_allocate(task, MACH_PORT_RIGHT_DEAD_NAME,
		                             &rem)) != OK)
			break;
		mach_port_deallocate(task, rem);
		kr = mach_port_insert_right(task, rem, rx,
		                            MACH_MSG_TYPE_MAKE_SEND_ONCE);
		if (kr != KERN_NAME_EXISTS)
			break;
	}
	if (kr == OK)
		*out = rem;
	return kr;
}
static int
run_int(pid_t pid, const char *path, const char *cmd, const char *arg,
        const char *t1, const char *t2, const char *entry, int existing,
        uint32_t offd, int *owned, task_t prov, char *rep, size_t rcap,
        char *err, size_t ecap)
{
	static const char snames[] =
		"pthread_create_from_mach_thread\0dlopen\0pthread_detach\0"
		"pthread_self\0dlsym\0dlclose\0mach_thread_self\0"
		"mach_msg_send\0sandbox_extension_consume\0";
	static const uint8_t soffs[9] = {
		OFF(create),     OFF(open),     OFF(detach),
		OFF(self),       OFF(lookup),   OFF(close),
		OFF(machThread), OFF(machSend), OFF(consume),
	};
	task_t task = 0;
	struct dyld_all_image_infos rem;
	const char *strs[6], *sp = snames;
	mach_vm_address_t code = 0, data = 0, stk = 0;
	thread_t th = 0;
	mach_port_t rx = 0, done_rem = 0;
	int launched = 0, safe = 0, unconf = 1, rc = -1, pend, r;
	size_t csz = (size_t)(mak4_bootstrap_end - mak4_bootstrap),
	       ssz = 65536;
	size_t offs[6], dsz = sizeof(Req), pos = sizeof(Req), i, nsym = 8, n;
	char *pay = 0;
	Req rq = { 0 };
	arm_thread_state64_t st = { 0 }, rst = { 0 };
	mach_msg_type_number_t sc = A64C, tc = 0, ti;
	thread_act_array_t ths = 0;
	kern_return_t cv;
	int64_t delta;
	struct mem m;
	pid_t act = 0;
	if (owned)
		*owned = 0;
	if (rep && rcap)
		rep[0] = 0;
	if (err && ecap)
		err[0] = 0;
	if (pid <= 0 || pid == getpid())
		return SE("invalid target PID");
	if (!path || path[0] != '/' || access(path, R_OK))
		return SE("dylib must be readable abs path");
	if (prov) {
		if (task = prov, CK(pid_for_task(task, &act), "offered task"))
			return -1;
		if (act != pid)
			return SE("offered task identity changed");
	} else {
		pthread_mutex_lock(&tlock);
		for (i = 0; i < ntasks; i++) {
			mach_port_type_t ty = 0;
			if (tlist[i].pid != pid)
				continue;
			if (!mach_port_type(SELF, tlist[i].task, &ty) &&
			    (ty & MACH_PORT_TYPE_SEND) &&
			    !PM(tlist[i].task, SND_R, 1))
				task = tlist[i].task;
			else
				rel(SELF, tlist[i].task),
					tlist[i] = tlist[--ntasks];
			break;
		}
		if (!task) {
			if (CK(mak4_task_for_pid(pid, &task), "task_for_pid"))
				return pthread_mutex_unlock(&tlock), -1;
			if (ntasks == cap_tasks) {
				size_t nx = cap_tasks ? cap_tasks * 2 : 16;
				struct tcache *g =
					realloc(tlist, nx * sizeof(*g));
				if (g)
					tlist = g, cap_tasks = nx;
			}
			if (ntasks < cap_tasks && !PM(task, SND_R, 1))
				tlist[ntasks++] = (struct tcache){ pid, task };
		}
		pthread_mutex_unlock(&tlock);
	}
	pthread_once(&loc_once, init_local);
	if (!loc_ok && SE("%s", loc_err))
		goto done;
	{
		int wr = wait_main_ready(task, now_ns() + 5000000000ULL);
		if (wr != 1) {
			SE("%s", wr < 0 ? "dyld information unreadable" :
			                  "process did not finish "
			                  "initialization in time");
			goto done;
		}
	}
	if (rd_imgs(task, &rem, err, ecap))
		goto done;
	if ((!loc_img.sharedCacheBaseAddress || !rem.sharedCacheBaseAddress ||
	     memcmp(loc_img.sharedCacheUUID, rem.sharedCacheUUID, 16)) &&
	    SE("target shared cache differs"))
		goto done;
	delta = (int64_t)(rem.sharedCacheBaseAddress -
	                  loc_img.sharedCacheBaseAddress);
	strs[0] = path, strs[1] = cmd ? cmd : "", strs[2] = arg ? arg : "";
	strs[3] = t1 ? t1 : "", strs[4] = t2 ? t2 : "";
	strs[5] = entry ? entry : "";
	if (owned)
		*owned = 1;
	for (i = 0; i < 6; i++)
		dsz += strlen(strs[i]) + 1;
	if (!(pay = calloc(1, dsz)) && SE("out of memory"))
		goto out;
	for (i = 0; i < 6; i++)
		n = strlen(strs[i]) + 1, offs[i] = pos,
		memcpy(pay + pos, strs[i], n), pos += n;
	if (CK(VA(task, &code, csz), "alloc code") ||
	    CK(VA(task, &data, dsz), "alloc req") ||
	    CK(VA(task, &stk, ssz), "alloc stack") ||
	    CK(VW(task, code, mak4_bootstrap, csz), "write code") ||
	    CK(mach_vm_protect(task, code, csz, 0, 5), "protect code") ||
	    CK(mach_port_allocate(SELF, RCV_R, &rx), "alloc reply port") ||
	    CK(insert_done_port(task, rx, &done_rem), "insert reply port"))
		goto out;
	if (*strs[3] || *strs[4])
		nsym = 9, rq.token1 = *strs[3] ? data + offs[3] : 0,
		rq.token2 = *strs[4] ? data + offs[4] : 0;
	for (i = 0; i < nsym; i++, sp += strlen(sp) + 1) {
		void *p = dlsym(RTLD_DEFAULT, sp);
		uint64_t v;
		if (!p && SE("missing symbol: %s", sp))
			goto out;
		v = (uint64_t)((int64_t)(uint64_t)ptrauth_strip(p, PTK) +
		               delta);
		memcpy((char *)&rq + soffs[i], &v, 8);
	}
	rq.worker = code + (uint64_t)(mak4_worker - mak4_bootstrap);
	rq.path = data + offs[0], rq.command = *strs[1] ? data + offs[1] : 0;
	rq.argument = data + offs[2], rq.entry = data + offs[5];
	rq.mode = existing || !strcmp(strs[1], "verify") ||
	          !strcmp(strs[1], "restore") || !strcmp(strs[1], "release");
	rq.msg.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_MOVE_SEND_ONCE, 0);
	rq.msg.msgh_size = sizeof(mach_msg_header_t);
	rq.msg.msgh_remote_port = done_rem;
	rq.msg.msgh_local_port = MACH_PORT_NULL;
	rq.msg.msgh_voucher_port = MACH_PORT_NULL;
	rq.msg.msgh_id = 0x4d344b34;
	memcpy(pay, &rq, sizeof(rq));
	if (CK(VW(task, data, pay, dsz), "write req"))
		goto out;
	st.__x[0] = data, arm_thread_state64_set_sp(st, stk + ssz - 16);
	arm_thread_state64_set_pc_fptr(
		st,
		ptrauth_sign_unauthenticated((void *)(uintptr_t)code, PTK, 0));
	if (CK(task_threads(task, &ths, &tc), "target threads"))
		goto out;
	cv = tc ? thread_convert_thread_state(ths[0], 2, A64,
	                                      (thread_state_t)&st, A64C,
	                                      (thread_state_t)&rst, &sc) :
	          KERN_FAILURE;
	for (ti = 0; ti < tc; ti++)
		rel(SELF, ths[ti]);
	VMF(SELF, (uintptr_t)ths, tc * sizeof(thread_t));
	if (CK(cv, "convert thread state") ||
	    CK(thread_create_running(task, A64, (thread_state_t)&rst, sc, &th),
	       "start bootstrap"))
		goto out;
	launched = 1;
	{
		union {
			mach_msg_header_t h;
			char b[sizeof(mach_msg_header_t) + MAX_TRAILER_SIZE];
		} rm;
		kern_return_t mr =
			mach_msg(&rm.h, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0,
			         sizeof(rm), rx, 10000, 0);
		if (mr == OK && rm.h.msgh_id == 0x4d344b34) {
			done_rem = 0;
			if (rd_rem(task, data, &rq, OFF(reply), err, ecap))
				goto out;
			if (rq.started && rq.error) {
				safe = 1, SE("pthread failed: %u", rq.error);
				goto out;
			}
			if (!rq.done) {
				SE("worker exited before completion");
				goto out;
			}
			if ((safe = worker_done(task, rq.workerPort, 20)))
				rel(task, rq.workerPort);
		} else if (mr == OK && rm.h.msgh_id == MACH_NOTIFY_SEND_ONCE) {
			done_rem = 0;
			SE("worker exited before completion");
			goto out;
		} else {
			SE("load timed out");
			goto out;
		}
	}
	if ((rq.workerError &&
	     SE("worker failed at stage %u", rq.workerError)) ||
	    (!rq.handle && SE("runtime unavailable: %s", strs[0])) ||
	    rd_rem(task, data + OFF(reply), rq.reply, sizeof(rq.reply), err,
	           ecap))
		goto out;
	if (rq.reply[sizeof(rq.reply) - 1] = 0, rep && rcap)
		snprintf(rep, rcap, "%s", rq.reply);
	unconf = 0;
out:
	free(pay);
	if (MACH_PORT_VALID(done_rem)) {
		mach_port_type_t dty = 0;
		if (!launched || (!mach_port_type(task, done_rem, &dty) &&
		                  (dty & MACH_PORT_TYPE_SEND_ONCE)))
			rel(task, done_rem);
	}
	if (MACH_PORT_VALID(rx))
		PM(rx, RCV_R, -1);
	m = (struct mem){ task, th, code, data, stk, csz, dsz, ssz, offd };
	pend = launched && !safe;
	if (m.b && !pend &&
	    (!rq.started || (thread_terminate(m.b) && !tdead(m.b))))
		pend = 1;
	if (pend) {
		r = 1;
		if (unconf && (r = reclaim_task(&m, 0, 5000)) &&
		    (pid_for_task(m.t, &act) || act <= 0 ||
		     !mak4_process_birth(act, 0)))
			r = 0;
		if (r && (r = defer_reclaim(&m)))
			fprintf(stderr, "mak4-inject: cleanup failed: %s\n",
			        strerror(r));
		rel(SELF, m.b);
	} else {
		rel(SELF, m.b), rel(m.t, m.o);
		if (m.s)
			VMF(m.t, m.s, m.sn);
		if (m.c)
			VMF(m.t, m.c, m.cn);
		if (m.d)
			VMF(m.t, m.d, m.dn);
	}
	rc = unconf ? -1 : 0;
done:
	if (!prov)
		(rc ? mak4_inject_forget(pid) : (void)0), rel(SELF, task);
	return rc;
}
int
mak4_inject_run(pid_t pid, const char *path, const char *cmd, const char *arg,
                const char *t1, const char *t2, const char *entry,
                int existing, char *rep, size_t rcap, char *err, size_t ecap)
{
	return run_int(pid, path, cmd, arg, t1, t2, entry, existing, 0, 0, 0,
	               rep, rcap, err, ecap);
}
int
mak4_inject_run_with_right(pid_t pid, const char *path, const char *cmd,
                           const char *arg, const char *tok, const char *entry,
                           uint32_t task, uint32_t right, int *owned,
                           char *rep, size_t rcap, char *err, size_t ecap)
{
	if (owned)
		*owned = 0;
	if (!task || !right || !owned)
		return SE("offered right requires task/owned");
	return run_int(pid, path, cmd, arg, tok, "", entry, 0, right, owned,
	               task, rep, rcap, err, ecap);
}
