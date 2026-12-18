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
#include <mach/task_policy.h>
#include <pthread.h>
#include <ptrauth.h>
#include <spawn.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/proc.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "../process.h"
#include "../util.h"
#include "api.h"
#include "task-port.h"
#define SE(...) set_err(err, ecap, __VA_ARGS__)
#define MPT                                               \
        (MACH_PORT_TYPE_SEND | MACH_PORT_TYPE_SEND_ONCE | \
         MACH_PORT_TYPE_DEAD_NAME)
extern char **environ;
extern const unsigned char mkd_bootstrap[], mkd_worker[],
	mkd_bootstrap_end[];
typedef struct {
	uint64_t create, worker, open, path, handle, pthread;
	uint32_t error, started, done, padding;
	uint64_t detach, self;
	uint64_t lookup, command, argument, consume, token1, token2, entry;
	uint64_t close, machThread, machSend;
	uint32_t workerPort, workerError, mode, reused;
	mach_msg_header_t msg;
	uint64_t dlerr;
	char reply[4096];
} Req;
typedef char chk_l[offsetof(Req, lookup) == 80 ? 1 : -1];
typedef char chk_ms[offsetof(Req, machSend) == 152 ? 1 : -1];
typedef char chk_w[offsetof(Req, workerPort) == 160 ? 1 : -1];
typedef char chk_m[offsetof(Req, msg) == 176 ? 1 : -1];
typedef char chk_de[offsetof(Req, dlerr) == 200 ? 1 : -1];
typedef char chk_r[offsetof(Req, reply) == 208 ? 1 : -1];
typedef char chk_s[sizeof(Req) == 4304 ? 1 : -1];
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
	int ready;
	int64_t delta;
};
struct dyld_proc_state {
	uint64_t ts;
	uint32_t cnt, icnt;
	uint8_t state;
};
static struct {
	void *(*create)(task_t, uint64_t, kern_return_t *);
	void (*state)(void *, struct dyld_proc_state *);
	void (*rel)(void *);
} dyld_api;
static pthread_once_t dyld_once = PTHREAD_ONCE_INIT;
static pthread_mutex_t tlock = PTHREAD_MUTEX_INITIALIZER;
static struct tcache *tlist;
static size_t ntasks, cap_tasks;
static pthread_once_t loc_once = PTHREAD_ONCE_INIT;
static struct dyld_all_image_infos loc_img;
static uint64_t loc_syms[10];
static int loc_ok;
static char loc_err[256];
static const char loc_snames[] =
	"pthread_create_from_mach_thread\0dlopen\0pthread_detach\0"
	"pthread_self\0dlsym\0dlclose\0mach_thread_self\0"
	"mach_msg_send\0dlerror\0sandbox_extension_consume\0";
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
	kern_return_t r =
		thread_info(h, THREAD_BASIC_INFO, (thread_info_t)(&inf), &n);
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
	if (!MACH_PORT_VALID(t) || mach_port_type(mach_task_self(), t, &ty) ||
	    (ty & MACH_PORT_TYPE_DEAD_NAME))
		return 1;
	return pid_for_task(t, &pid) != KERN_SUCCESS || pid <= 0;
}
static void
drain_dn(mach_port_t rx, mach_port_t a, mach_port_t b)
{
	union {
		mach_dead_name_notification_t n;
		char buf[sizeof(mach_dead_name_notification_t) +
		         MAX_TRAILER_SIZE];
	} m;
	while (!mach_msg(&m.n.not_header, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0,
	                 sizeof(m), rx, 0, 0))
		if (m.n.not_header.msgh_id == MACH_NOTIFY_DEAD_NAME) {
			if (MACH_PORT_VALID(a) && m.n.not_port == a)
				rel(mach_task_self(), a);
			else if (MACH_PORT_VALID(b) && m.n.not_port == b)
				rel(mach_task_self(), b);
		}
}
static int
wait_task_slice(task_t t, mach_msg_timeout_t ms)
{
	union {
		mach_dead_name_notification_t n;
		char b[sizeof(mach_dead_name_notification_t) +
		       MAX_TRAILER_SIZE];
	} m;
	mach_port_t rx = 0, pv = 0;
	int dead = 0;
	if (tdead_task(t) ||
	    mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &rx))
		return tdead_task(t);
	if (!mach_port_request_notification(
		    mach_task_self(), t, MACH_NOTIFY_DEAD_NAME, 0, rx,
		    MACH_MSG_TYPE_MAKE_SEND_ONCE, &pv)) {
		rel(mach_task_self(), pv);
		if (!mach_msg(&m.n.not_header, MACH_RCV_MSG | MACH_RCV_TIMEOUT,
		              0, sizeof(m), rx, ms, 0) &&
		    m.n.not_header.msgh_id == MACH_NOTIFY_DEAD_NAME &&
		    m.n.not_port == t) {
			rel(mach_task_self(), t);
			dead = 1;
		} else {
			pv = 0;
			mach_port_request_notification(
				mach_task_self(), t, MACH_NOTIFY_DEAD_NAME, 0,
				MACH_PORT_NULL, MACH_MSG_TYPE_MAKE_SEND_ONCE,
				&pv);
			rel(mach_task_self(), pv);
			drain_dn(rx, t, 0);
		}
	} else {
		rel(mach_task_self(), pv);
		dead = tdead_task(t);
	}
	mach_port_mod_refs(mach_task_self(), rx, MACH_PORT_RIGHT_RECEIVE, -1);
	return dead || tdead_task(t);
}
static int
wait_dead(task_t t, thread_t w, mach_msg_timeout_t ms)
{
	union {
		mach_dead_name_notification_t n;
		char b[sizeof(mach_dead_name_notification_t) +
		       MAX_TRAILER_SIZE];
	} m;
	mach_port_t rx = 0, pv = 0;
	uint64_t end = ms ? now_ns() + (uint64_t)ms * 1000000ULL : 0, now;
	mach_msg_timeout_t sl;
	kern_return_t r, rw, rt;
	int ex = 0;
	if (tdead(w) || tdead_task(t) ||
	    mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &rx))
		return tdead(w) || tdead_task(t);
	rw = mach_port_request_notification(mach_task_self(), w,
	                                    MACH_NOTIFY_DEAD_NAME, 0, rx,
	                                    MACH_MSG_TYPE_MAKE_SEND_ONCE, &pv);
	rel(mach_task_self(), pv);
	pv = 0;
	rt = mach_port_request_notification(mach_task_self(), t,
	                                    MACH_NOTIFY_DEAD_NAME, 0, rx,
	                                    MACH_MSG_TYPE_MAKE_SEND_ONCE, &pv);
	rel(mach_task_self(), pv);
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
		if (r == KERN_SUCCESS &&
		    m.n.not_header.msgh_id == MACH_NOTIFY_DEAD_NAME) {
			if (m.n.not_port == w) {
				rel(mach_task_self(), w);
				ex = 1;
			} else if (m.n.not_port == t) {
				rel(mach_task_self(), t);
				ex = 1;
			}
		} else if (r != MACH_RCV_TIMED_OUT)
			break;
	}
	if (!rw) {
		pv = 0;
		mach_port_request_notification(
			mach_task_self(), w, MACH_NOTIFY_DEAD_NAME, 0,
			MACH_PORT_NULL, MACH_MSG_TYPE_MAKE_SEND_ONCE, &pv);
		rel(mach_task_self(), pv);
	}
	if (!rt) {
		pv = 0;
		mach_port_request_notification(
			mach_task_self(), t, MACH_NOTIFY_DEAD_NAME, 0,
			MACH_PORT_NULL, MACH_MSG_TYPE_MAKE_SEND_ONCE, &pv);
		rel(mach_task_self(), pv);
	}
	drain_dn(rx, w, t);
	mach_port_mod_refs(mach_task_self(), rx, MACH_PORT_RIGHT_RECEIVE, -1);
	return ex || tdead(w) || tdead_task(t);
}
static int
worker_done(task_t t, mach_port_t rem, unsigned ms)
{
	mach_port_t w = 0;
	mach_msg_type_name_t d;
	mach_port_type_t ty = 0;
	kern_return_t r;
	int ex;
	if (mach_port_extract_right(t, rem, 19, &w, &d)) {
		r = mach_port_type(t, rem, &ty);
		return r == KERN_INVALID_NAME ||
		       (!r && (ty & MACH_PORT_TYPE_DEAD_NAME));
	}
	ex = wait_dead(t, w, ms);
	rel(mach_task_self(), w);
	return ex;
}
static int
reclaim_task(struct mem *m, uint64_t bid, unsigned ms)
{
	Req rq;
	mach_port_t w = 0, rem;
	mach_msg_type_name_t d;
	mach_vm_size_t got, hdr = offsetof(Req, reply);
	thread_t lb = m->b, th;
	uint64_t end = ms ? now_ns() + (uint64_t)ms * 1000000ULL : 0, now;
	mach_msg_timeout_t sl;
	int ok = 0, bad = 0, al;
	if (m->dn < hdr || !m->cn)
		return 1;
	for (;;) {
		got = 0;
		if (mach_vm_read_overwrite(m->t, m->d, hdr, (uintptr_t)(&rq),
		                           &got) ||
		    got != hdr)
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
						sz = THREAD_IDENTIFIER_INFO_COUNT;
						if (!th &&
						    !thread_info(
							    a[i],
							    THREAD_IDENTIFIER_INFO,
							    (thread_info_t)(&ti),
							    &sz) &&
						    ti.thread_id == bid)
							th = a[i];
						else
							rel(mach_task_self(),
							    a[i]);
					}
					mach_vm_deallocate(mach_task_self(),
					                   (uintptr_t)a,
					                   n * sizeof(*a));
				}
			}
			if (th) {
				al = thread_terminate(th) && !tdead(th);
				if (!lb)
					rel(mach_task_self(), th);
				if (al)
					goto wait;
			}
			if (m->s && m->sn)
				bad |= mach_vm_deallocate(m->t, m->s, m->sn) !=
				       KERN_SUCCESS;
			bid = 0;
			if (lb) {
				rel(mach_task_self(), lb);
				m->b = 0;
				lb = 0;
			}
			m->s = 0;
			m->sn = 0;
		}
		if (rq.started && rq.error) {
			ok = 1;
			break;
		}
		if (MACH_PORT_VALID(rem = rq.workerPort)) {
			if (!mach_port_extract_right(m->t, rem, 19, &w, &d)) {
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
				    (!tr && (ty & MACH_PORT_TYPE_DEAD_NAME))) {
					rel(m->t, rem);
					ok = 1;
				} else if (tdead_task(m->t))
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
		if (mach_vm_deallocate(m->t, m->c, m->cn) != KERN_SUCCESS)
			ok = 0;
		if (mach_vm_deallocate(m->t, m->d, m->dn) != KERN_SUCCESS)
			ok = 0;
	}
	return rel(mach_task_self(), w), ok && !bad ? 0 : 1;
}
int
mkd_inject_reclaim(pid_t pid, uint64_t id, uint64_t c, uint64_t cn,
                    uint64_t d, uint64_t dn, uint32_t o, uint64_t b,
                    uint64_t s, uint64_t sn)
{
	struct mem m = { 0, 0, c, d, s, cn, dn, sn, o };
	int r;
	if (!id || mkd_process_birth(pid, 0) != id)
		return 0;
	if (mkd_task_for_pid(pid, &m.t) != KERN_SUCCESS)
		return 1;
	if (mkd_process_birth(pid, 0) != id) {
		rel(mach_task_self(), m.t);
		return 0;
	}
	r = reclaim_task(&m, b, 0);
	rel(mach_task_self(), m.t);
	return !r || mkd_process_birth(pid, 0) != id ? 0 : 1;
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
	if ((ov = getenv("MKD_RECLAIMER")) && *ov) {
		if (strlen(ov) >= sizeof(res))
			return ENAMETOOLONG;
		strcpy(res, ov);
	} else {
		if (_NSGetExecutablePath(exe, &cap) || !realpath(exe, res) ||
		    !(sl = strrchr(res, '/')))
			return ENOENT;
		if ((size_t)(sl - res) + 14 > sizeof(res))
			return ENAMETOOLONG;
		strcpy(sl + 1, "mkd-reclaim");
	}
	num[0] = (uint64_t)tgt;
	num[1] = mkd_process_birth(tgt, 0);
	num[2] = m->c;
	num[3] = m->cn;
	num[4] = m->d;
	num[5] = m->dn;
	num[6] = m->o;
	if (m->b) {
		if (thread_info(m->b, THREAD_IDENTIFIER_INFO,
		                (thread_info_t)(&ti), &cnt))
			return EIO;
		num[7] = ti.thread_id;
		num[8] = m->s;
		num[9] = m->sn;
	}
	if (!num[1])
		return ESRCH;
	av[0] = res;
	av[1] = "--detach";
	av[12] = 0;
	for (i = 0; i < 10; i++) {
		snprintf(vals[i], 32, "%llu", (unsigned long long)num[i]);
		av[i + 2] = vals[i];
	}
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
static pid_t
find_pid_excl(const char *name, pid_t old)
{
	struct kinfo_proc *procs;
	size_t count = 0;
	pid_t hit;

	procs = mkd_processes(&count);
	if (!procs)
		return 0;
	hit = mkd_find_proc_in(procs, count, name, 0, old);
	free(procs);
	return hit;
}
static pid_t
find_pid_excl_cb(const char *name, void *ctx)
{
	return find_pid_excl(name, *(const pid_t *)ctx);
}
static void
dyld_init(void)
{
	dyld_api.create = dlsym(RTLD_DEFAULT, "_dyld_process_info_create");
	dyld_api.state = dlsym(RTLD_DEFAULT, "_dyld_process_info_get_state");
	dyld_api.rel = dlsym(RTLD_DEFAULT, "_dyld_process_info_release");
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
wait_1ms(dispatch_semaphore_t *rsem, uint64_t now, uint64_t dl)
{
	uint64_t wait_ns = 1000000ULL;
	if (now >= dl)
		return 0;
	if (dl - now < wait_ns)
		wait_ns = dl - now;
	if (!*rsem && !(*rsem = dispatch_semaphore_create(0)))
		return 0;
	dispatch_semaphore_wait(
		*rsem, dispatch_time(DISPATCH_TIME_NOW, (int64_t)wait_ns));
	return 1;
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
		else if (!mach_vm_read_overwrite(task,
		                                 ti.all_image_info_addr + off,
		                                 1, (uintptr_t)(&done), &sz) &&
		         sz == 1)
			rdy = done ? 1 : 0;
		if (!rdy && !wait_1ms(&rsem, now_ns(), dl))
			break;
	} while (!rdy && now_ns() <= dl);
	if (rsem)
		dispatch_release(rsem);
	return rdy;
}
static int
wait_main_ready(task_t task, uint64_t dl)
{
	size_t off =
		offsetof(struct dyld_all_image_infos, libSystemInitialized);
	dispatch_semaphore_t rsem = NULL;
	int rdy = 0, libsys = 0;
	pthread_once(&dyld_once, dyld_init);
	if (!dyld_api.create || !dyld_api.state || !dyld_api.rel)
		return wait_libsystem_fb(task, dl);
	do {
		uint64_t now;
		if (!libsys) {
			task_dyld_info_data_t ti;
			mach_msg_type_number_t dc = TASK_DYLD_INFO_COUNT;
			mach_vm_size_t sz = 0;
			unsigned char done = 0;
			if (task_info(task, TASK_DYLD_INFO, (task_info_t)&ti,
			              &dc)) {
				rdy = -1;
				break;
			}
			if (ti.all_image_info_addr &&
			    ti.all_image_info_format ==
			            TASK_DYLD_ALL_IMAGE_INFO_64 &&
			    !mach_vm_read_overwrite(
				    task, ti.all_image_info_addr + off, 1,
				    (uintptr_t)(&done), &sz) &&
			    sz == 1 && done)
				libsys = 1;
		}
		if (libsys && (rdy = dyld_proc_ready(task)) != 0)
			break;
		now = now_ns();
		if (now >= dl || !wait_1ms(&rsem, now, dl))
			break;
	} while (now_ns() <= dl);
	if (rsem)
		dispatch_release(rsem);
	return rdy;
}
pid_t
mkd_launch_wait(const char *name, pid_t old, int timeout, const char **err)
{
	uint64_t dl =
		now_ns() + (timeout > 0 ? (uint64_t)timeout * 1000000ULL : 0);
	pid_t pid = mkd_wait_proc_launch(name, old, timeout, find_pid_excl_cb,
	                                 &old);
	task_t task = 0;
	int rdy = 0;
	if (!pid) {
		*err = "the process did not start";
		return -1;
	}
	if (mkd_task_for_pid(pid, &task)) {
		*err = "task_for_pid failed for the new process";
		return -1;
	}
	{
		uint64_t rdy_dl = now_ns() + 2000000000ULL;
		if (dl > rdy_dl)
			rdy_dl = dl;
		rdy = wait_main_ready(task, rdy_dl);
	}
	if (rdy == 1) {
		size_t i;
		pthread_mutex_lock(&tlock);
		for (i = 0; i < ntasks; i++)
			if (tlist[i].pid == pid)
				break;
		if (i == ntasks) {
			if (ntasks == cap_tasks) {
				size_t nx = cap_tasks ? cap_tasks * 2 : 16;
				struct tcache *g =
					realloc(tlist, nx * sizeof(*g));
				if (g) {
					tlist = g;
					cap_tasks = nx;
				}
			}
			if (ntasks < cap_tasks) {
				tlist[ntasks++] =
					(struct tcache){ pid, task, 0, 0 };
				task = 0;
			}
		}
		pthread_mutex_unlock(&tlock);
	}
	if (task)
		mach_port_deallocate(mach_task_self(), task);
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
	if (err && cap) {
		va_start(ap, fmt);
		vsnprintf(err, cap, fmt, ap);
		va_end(ap);
	}
	return -1;
}
static int
chk_kr(kern_return_t kr, const char *op, char *err, size_t ecap)
{
	return kr == KERN_SUCCESS ? 0 :
	                            SE("%s: %s", op, mach_error_string(kr));
}
static int
rd_rem(task_t t, mach_vm_address_t a, void *out, size_t n, char *err,
       size_t ecap)
{
	mach_vm_size_t got = 0;
	kern_return_t kr =
		mach_vm_read_overwrite(t, a, n, (uintptr_t)out, &got);
	if (kr != KERN_SUCCESS)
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
	if (chk_kr(task_info(t, TASK_DYLD_INFO, (task_info_t)&ti, &cnt),
	           "dyld", err, ecap))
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
	const char *sp = loc_snames;
	size_t i;

	loc_ok = rd_imgs(mach_task_self(), &loc_img, loc_err,
	                 sizeof(loc_err)) == 0;
	for (i = 0; i < 10; i++, sp += strlen(sp) + 1) {
		void *p = dlsym(RTLD_DEFAULT, sp);
		loc_syms[i] = p ? (uint64_t)ptrauth_strip(
					  p, ptrauth_key_function_pointer) :
		                  0;
	}
}
void
mkd_inject_forget(pid_t pid)
{
	size_t i;
	pthread_mutex_lock(&tlock);
	for (i = 0; i < ntasks; i++)
		if (tlist[i].pid == pid) {
			rel(mach_task_self(), tlist[i].task);
			tlist[i] = tlist[--ntasks];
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
		                             &rem)) != KERN_SUCCESS)
			break;
		mach_port_deallocate(task, rem);
		kr = mach_port_insert_right(task, rem, rx,
		                            MACH_MSG_TYPE_MAKE_SEND_ONCE);
		if (kr != KERN_NAME_EXISTS && kr != KERN_FAILURE)
			break;
	}
	if (kr == KERN_SUCCESS)
		*out = rem;
	return kr;
}
struct boost_guard {
	int fd, qos_set, cat_set;
	char path[PATH_MAX];
	struct task_qos_policy prev_qos;
	struct task_category_policy prev_cat;
};
static int
same_inode(int fd, const char *path)
{
	struct stat fst, pst;
	return !fstat(fd, &fst) && !stat(path, &pst) &&
	       fst.st_dev == pst.st_dev && fst.st_ino == pst.st_ino;
}
static mach_msg_timeout_t
inject_timeout_ms(void)
{
	const char *built = getenv("MKD_BUILT"), *v;
	char *end = NULL;
	long ms;
	if (!built || strcmp(built, "1") ||
	    !(v = getenv("MKD_INJECT_TIMEOUT_MS")) || !*v)
		return 10000;
	ms = strtol(v, &end, 10);
	if (end == v || *end)
		return 10000;
	if (ms < 50)
		ms = 50;
	else if (ms > 10000)
		ms = 10000;
	return (mach_msg_timeout_t)ms;
}
static void
boost_begin(pid_t pid, task_t task, uint32_t flags, struct boost_guard *g)
{
	char tb[PATH_MAX], dir[PATH_MAX];
	mach_msg_type_number_t cnt;
	boolean_t gd = 0;
	struct task_qos_policy nq = { LATENCY_QOS_TIER_0,
	                              THROUGHPUT_QOS_TIER_0 };
	struct task_category_policy nc = { TASK_FOREGROUND_APPLICATION };
	int tries;

	memset(g, 0, sizeof(*g));
	g->fd = -1;
	cnt = TASK_CATEGORY_POLICY_COUNT;
	if (task_policy_get(task, TASK_CATEGORY_POLICY,
	                    (task_policy_t)&g->prev_cat, &cnt,
	                    &gd) == KERN_SUCCESS &&
	    g->prev_cat.role != TASK_FOREGROUND_APPLICATION &&
	    g->prev_cat.role != TASK_GRAPHICS_SERVER &&
	    task_policy_set(task, TASK_CATEGORY_POLICY, (task_policy_t)&nc,
	                    TASK_CATEGORY_POLICY_COUNT) == KERN_SUCCESS)
		g->cat_set = 1;
	cnt = TASK_QOS_POLICY_COUNT;
	gd = 0;
	if (task_policy_get(task, TASK_OVERRIDE_QOS_POLICY,
	                    (task_policy_t)&g->prev_qos, &cnt,
	                    &gd) == KERN_SUCCESS &&
	    (g->prev_qos.task_latency_qos_tier != LATENCY_QOS_TIER_0 ||
	     g->prev_qos.task_throughput_qos_tier != THROUGHPUT_QOS_TIER_0) &&
	    task_policy_set(task, TASK_OVERRIDE_QOS_POLICY, (task_policy_t)&nq,
	                    TASK_QOS_POLICY_COUNT) == KERN_SUCCESS)
		g->qos_set = 1;
	if (snprintf(dir, sizeof(dir), "%s/makde",
	             mkd_tmpdir(tb, sizeof(tb))) >= (int)sizeof(dir) ||
	    snprintf(g->path, sizeof(g->path), "%s/boost.%d", dir, (int)pid) >=
	            (int)sizeof(g->path))
		return;
	if (!(flags & PROC_FLAG_SUPPRESSED)) {
		for (tries = 0; tries < 8; tries++) {
			int fd = open(g->path, O_RDONLY | O_CLOEXEC);
			if (fd < 0)
				return;
			if (flock(fd, LOCK_SH) < 0) {
				close(fd);
				return;
			}
			if (same_inode(fd, g->path)) {
				g->fd = fd;
				return;
			}
			close(fd);
		}
		return;
	}
	for (tries = 0; tries < 8; tries++) {
		int fd = open(g->path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
		if (fd < 0 && errno == ENOENT) {
			(void)mkdir(dir, 0700);
			fd = open(g->path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
		}
		if (fd < 0)
			return;
		if (flock(fd, LOCK_EX) < 0) {
			close(fd);
			return;
		}
		if (same_inode(fd, g->path)) {
			g->fd = fd;
			break;
		}
		close(fd);
	}
	if (g->fd < 0)
		return;
	{
		integer_t sup[16] = { 0 }, z[16] = { 0 };
		cnt = 16;
		gd = 0;
		if (task_policy_get(task, TASK_SUPPRESSION_POLICY,
		                    (task_policy_t)sup, &cnt,
		                    &gd) == KERN_SUCCESS &&
		    sup[0]) {
			(void)pwrite(g->fd, sup, sizeof(sup), 0);
			(void)task_policy_set(task, TASK_SUPPRESSION_POLICY,
			                      (task_policy_t)z, cnt);
		}
	}
	(void)flock(g->fd, LOCK_SH);
}
static void
boost_end(task_t task, struct boost_guard *g)
{
	if (g->fd >= 0) {
		if (!flock(g->fd, LOCK_EX | LOCK_NB)) {
			integer_t sup[16] = { 0 };
			if (pread(g->fd, sup, sizeof(sup), 0) ==
			            (ssize_t)sizeof(sup) &&
			    sup[0])
				(void)task_policy_set(task,
				                      TASK_SUPPRESSION_POLICY,
				                      (task_policy_t)sup, 16);
			if (same_inode(g->fd, g->path))
				unlink(g->path);
		}
		close(g->fd);
		g->fd = -1;
	}
	if (g->qos_set) {
		(void)task_policy_set(task, TASK_OVERRIDE_QOS_POLICY,
		                      (task_policy_t)&g->prev_qos,
		                      TASK_QOS_POLICY_COUNT);
		g->qos_set = 0;
	}
	if (g->cat_set) {
		(void)task_policy_set(task, TASK_CATEGORY_POLICY,
		                      (task_policy_t)&g->prev_cat,
		                      TASK_CATEGORY_POLICY_COUNT);
		g->cat_set = 0;
	}
}
static int
run_int(pid_t pid, const char *path, const char *cmd, const char *arg,
        const char *t1, const char *t2, const char *entry, int existing,
        uint32_t offd, int *owned, task_t prov, char *rep, size_t rcap,
        char *err, size_t ecap)
{
	static const uint8_t soffs[10] = {
		offsetof(Req, create),     offsetof(Req, open),
		offsetof(Req, detach),     offsetof(Req, self),
		offsetof(Req, lookup),     offsetof(Req, close),
		offsetof(Req, machThread), offsetof(Req, machSend),
		offsetof(Req, dlerr),      offsetof(Req, consume),
	};
	task_t task = 0;
	struct dyld_all_image_infos rem;
	const char *strs[6], *sp = loc_snames;
	mach_vm_address_t code = 0, data = 0, stk = 0;
	thread_t th = 0;
	mach_port_t rx = 0, done_rem = 0;
	int launched = 0, safe = 0, unconf = 1, rc = -1, pend, r;
	size_t csz = (size_t)(mkd_bootstrap_end - mkd_bootstrap),
	       ssz = 65536;
	size_t offs[6], dsz = sizeof(Req), pos = sizeof(Req), i, nsym = 9, n;
	size_t stk_off = 0, alloc_sz = 0;
	char *pay = 0;
	Req rq = { 0 };
	arm_thread_state64_t st = { 0 }, rst = { 0 };
	mach_msg_type_number_t sc = ARM_THREAD_STATE64_COUNT, tc = 0, ti;
	thread_act_array_t ths = 0;
	kern_return_t cv;
	int64_t delta = 0;
	struct mem m;
	pid_t act = 0;
	struct boost_guard bg = { 0 };
	int cached_ready = 0;
	bg.fd = -1;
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
		if (task = prov, chk_kr(pid_for_task(task, &act),
		                        "offered task", err, ecap))
			return -1;
		if (act != pid)
			return SE("offered task identity changed");
	} else {
		pthread_mutex_lock(&tlock);
		for (i = 0; i < ntasks; i++) {
			mach_port_type_t ty = 0;
			if (tlist[i].pid != pid)
				continue;
			if (!mach_port_type(mach_task_self(), tlist[i].task,
			                    &ty) &&
			    (ty & MACH_PORT_TYPE_SEND) &&
			    !mach_port_mod_refs(mach_task_self(),
			                        tlist[i].task,
			                        MACH_PORT_RIGHT_SEND, 1)) {
				task = tlist[i].task;
				cached_ready = tlist[i].ready;
				delta = tlist[i].delta;
			} else {
				rel(mach_task_self(), tlist[i].task);
				tlist[i] = tlist[--ntasks];
			}
			break;
		}
		pthread_mutex_unlock(&tlock);
		if (!task) {
			if (chk_kr(mkd_task_for_pid(pid, &task),
			           "task_for_pid", err, ecap))
				return -1;
			pthread_mutex_lock(&tlock);
			for (i = 0; i < ntasks; i++)
				if (tlist[i].pid == pid)
					break;
			if (i == ntasks) {
				if (ntasks == cap_tasks) {
					size_t nx =
						cap_tasks ? cap_tasks * 2 : 16;
					struct tcache *g = realloc(
						tlist, nx * sizeof(*g));
					if (g) {
						tlist = g;
						cap_tasks = nx;
					}
				}
				if (ntasks < cap_tasks &&
				    !mach_port_mod_refs(mach_task_self(), task,
				                        MACH_PORT_RIGHT_SEND,
				                        1))
					tlist[ntasks++] =
						(struct tcache){ pid, task, 0,
						                 0 };
			}
			pthread_mutex_unlock(&tlock);
		}
	}
	pthread_once(&loc_once, init_local);
	if (!loc_ok && SE("%s", loc_err))
		goto done;
	{
		struct proc_bsdinfo bi;
		int have_bi = proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &bi,
		                           sizeof(bi)) == sizeof(bi);
		int old_proc =
			have_bi && (time_t)bi.pbi_start_tvsec + 2 < time(NULL);
		if (have_bi)
			boost_begin(pid, task, bi.pbi_flags, &bg);
		if (!cached_ready) {
			if (!old_proc || rd_imgs(task, &rem, err, ecap) ||
			    !rem.libSystemInitialized ||
			    !rem.sharedCacheBaseAddress) {
				int wr = wait_main_ready(
					task, now_ns() + 5000000000ULL);
				if (wr != 1) {
					SE("%s",
					   wr < 0 ? "dyld information "
					            "unreadable" :
					            "process did not finish "
					            "initialization in time");
					goto done;
				}
				if (rd_imgs(task, &rem, err, ecap))
					goto done;
			}
			if ((!loc_img.sharedCacheBaseAddress ||
			     !rem.sharedCacheBaseAddress ||
			     memcmp(loc_img.sharedCacheUUID,
			            rem.sharedCacheUUID, 16)) &&
			    SE("target shared cache differs"))
				goto done;
			delta = (int64_t)(rem.sharedCacheBaseAddress -
			                  loc_img.sharedCacheBaseAddress);
		}
	}
	strs[0] = path, strs[1] = cmd ? cmd : "", strs[2] = arg ? arg : "";
	strs[3] = t1 ? t1 : "", strs[4] = t2 ? t2 : "";
	strs[5] = entry ? entry : "";
	if (owned)
		*owned = 1;
	for (i = 0; i < 6; i++)
		dsz += strlen(strs[i]) + 1;
	if (!(pay = calloc(1, dsz)) && SE("out of memory"))
		goto out;
	for (i = 0; i < 6; i++) {
		n = strlen(strs[i]) + 1;
		offs[i] = pos;
		memcpy(pay + pos, strs[i], n);
		pos += n;
	}
	stk_off = (dsz + 15u) & ~(size_t)15u;
	alloc_sz = stk_off + ssz;
	if (chk_kr(mach_vm_allocate(task, &code, csz, VM_FLAGS_ANYWHERE),
	           "alloc code", err, ecap) ||
	    chk_kr(mach_vm_allocate(task, &data, alloc_sz, VM_FLAGS_ANYWHERE),
	           "alloc req", err, ecap) ||
	    chk_kr(mach_vm_write(task, code, (vm_offset_t)mkd_bootstrap,
	                         (unsigned)csz),
	           "write code", err, ecap) ||
	    chk_kr(mach_vm_protect(task, code, csz, 0, 5), "protect code", err,
	           ecap) ||
	    chk_kr(mach_port_allocate(mach_task_self(),
	                              MACH_PORT_RIGHT_RECEIVE, &rx),
	           "alloc reply port", err, ecap) ||
	    chk_kr(insert_done_port(task, rx, &done_rem), "insert reply port",
	           err, ecap))
		goto out;
	stk = data + stk_off;
	if (*strs[3] || *strs[4])
		nsym = 10, rq.token1 = *strs[3] ? data + offs[3] : 0,
		rq.token2 = *strs[4] ? data + offs[4] : 0;
	for (i = 0; i < nsym; i++, sp += strlen(sp) + 1) {
		uint64_t v;
		if (!loc_syms[i] && SE("missing symbol: %s", sp))
			goto out;
		v = (uint64_t)((int64_t)loc_syms[i] + delta);
		memcpy((char *)&rq + soffs[i], &v, 8);
	}
	rq.worker = code + (uint64_t)(mkd_worker - mkd_bootstrap);
	rq.path = data + offs[0], rq.command = *strs[1] ? data + offs[1] : 0;
	rq.argument = data + offs[2];
	rq.entry = data + offs[5];
	rq.mode = existing || !strcmp(strs[1], "verify") ||
	          !strcmp(strs[1], "restore") || !strcmp(strs[1], "release");
	rq.msg.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_MOVE_SEND_ONCE, 0);
	rq.msg.msgh_size = sizeof(mach_msg_header_t);
	rq.msg.msgh_remote_port = done_rem;
	rq.msg.msgh_local_port = MACH_PORT_NULL;
	rq.msg.msgh_voucher_port = MACH_PORT_NULL;
	rq.msg.msgh_id = 0x4d344b34;
	memcpy(pay, &rq, sizeof(rq));
	if (chk_kr(mach_vm_write(task, data, (vm_offset_t)pay, (unsigned)dsz),
	           "write req", err, ecap))
		goto out;
	st.__x[0] = data;
	arm_thread_state64_set_sp(st, stk + ssz - 16);
	arm_thread_state64_set_pc_fptr(
		st,
		ptrauth_sign_unauthenticated((void *)(uintptr_t)code,
		                             ptrauth_key_function_pointer, 0));
	if (chk_kr(task_threads(task, &ths, &tc), "target threads", err, ecap))
		goto out;
	cv = tc ? thread_convert_thread_state(ths[0], 2, ARM_THREAD_STATE64,
	                                      (thread_state_t)&st,
	                                      ARM_THREAD_STATE64_COUNT,
	                                      (thread_state_t)&rst, &sc) :
	          KERN_FAILURE;
	for (ti = 0; ti < tc; ti++)
		rel(mach_task_self(), ths[ti]);
	mach_vm_deallocate(mach_task_self(), (uintptr_t)ths,
	                   tc * sizeof(thread_t));
	if (chk_kr(cv, "convert thread state", err, ecap) ||
	    chk_kr(thread_create_running(task, ARM_THREAD_STATE64,
	                                 (thread_state_t)&rst, sc, &th),
	           "start bootstrap", err, ecap))
		goto out;
	launched = 1;
	{
		union {
			mach_msg_header_t h;
			char b[sizeof(mach_msg_header_t) + MAX_TRAILER_SIZE];
		} rm;
		kern_return_t mr =
			mach_msg(&rm.h, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0,
			         sizeof(rm), rx, inject_timeout_ms(), 0);
		if (mr == KERN_SUCCESS && rm.h.msgh_id == 0x4d344b34) {
			done_rem = 0;
			if (rd_rem(task, data, &rq, offsetof(Req, reply), err,
			           ecap))
				goto out;
			if (rq.started && rq.error) {
				safe = 1;
				SE("pthread failed: %u", rq.error);
				goto out;
			}
			if (!rq.done) {
				SE("worker exited before completion");
				goto out;
			}
			if ((safe = worker_done(task, rq.workerPort, 20)))
				rel(task, rq.workerPort);
		} else if (mr == KERN_SUCCESS &&
		           rm.h.msgh_id == MACH_NOTIFY_SEND_ONCE) {
			done_rem = 0;
			SE("worker exited before completion");
			goto out;
		} else {
			SE("load timed out");
			goto out;
		}
	}
	if (rq.workerError && SE("worker failed at stage %u", rq.workerError))
		goto out;
	if (!rq.handle) {
		if (!rq.mode &&
		    !rd_rem(task, data + offsetof(Req, reply), rq.reply,
		            sizeof(rq.reply), err, ecap) &&
		    (rq.reply[sizeof(rq.reply) - 1] = 0, rq.reply[0]))
			SE("dlopen failed: %s: %s", strs[0], rq.reply);
		else
			SE("runtime unavailable: %s", strs[0]);
		goto out;
	}
	if (rep && rcap) {
		if (rd_rem(task, data + offsetof(Req, reply), rq.reply,
		           sizeof(rq.reply), err, ecap))
			goto out;
		rq.reply[sizeof(rq.reply) - 1] = 0;
		snprintf(rep, rcap, "%s", rq.reply);
	}
	unconf = 0;
	if (!prov) {
		pthread_mutex_lock(&tlock);
		for (i = 0; i < ntasks; i++)
			if (tlist[i].pid == pid) {
				tlist[i].ready = 1;
				tlist[i].delta = delta;
				break;
			}
		pthread_mutex_unlock(&tlock);
	}
out:
	free(pay);
	if (MACH_PORT_VALID(done_rem)) {
		mach_port_type_t dty = 0;
		if (!launched || (!mach_port_type(task, done_rem, &dty) &&
		                  (dty & MACH_PORT_TYPE_SEND_ONCE)))
			rel(task, done_rem);
	}
	if (MACH_PORT_VALID(rx))
		mach_port_mod_refs(mach_task_self(), rx,
		                   MACH_PORT_RIGHT_RECEIVE, -1);
	m = (struct mem){ task, th, code, data, 0, csz, alloc_sz, 0, offd };
	pend = launched && !safe;
	if (m.b && !pend &&
	    (!rq.started || (thread_terminate(m.b) && !tdead(m.b))))
		pend = 1;
	if (pend) {
		r = 1;
		if (unconf && (r = reclaim_task(&m, 0, 5000)) &&
		    (pid_for_task(m.t, &act) || act <= 0 ||
		     !mkd_process_birth(act, 0)))
			r = 0;
		if (r && (r = defer_reclaim(&m)))
			fprintf(stderr, "mkd-inject: cleanup failed: %s\n",
			        strerror(r));
		rel(mach_task_self(), m.b);
	} else {
		rel(mach_task_self(), m.b);
		rel(m.t, m.o);
		if (m.s)
			mach_vm_deallocate(m.t, m.s, m.sn);
		if (m.c)
			mach_vm_deallocate(m.t, m.c, m.cn);
		if (m.d)
			mach_vm_deallocate(m.t, m.d, m.dn);
	}
	rc = unconf ? -1 : 0;
done:
	boost_end(task, &bg);
	if (!prov)
		(rc ? mkd_inject_forget(pid) : (void)0),
			rel(mach_task_self(), task);
	return rc;
}
int
mkd_inject_run(pid_t pid, const char *path, const char *cmd, const char *arg,
                const char *t1, const char *t2, const char *entry,
                int existing, char *rep, size_t rcap, char *err, size_t ecap)
{
	return run_int(pid, path, cmd, arg, t1, t2, entry, existing, 0, 0, 0,
	               rep, rcap, err, ecap);
}
int
mkd_inject_run_with_right(pid_t pid, const char *path, const char *cmd,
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
