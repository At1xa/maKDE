/* WindowServer vnode request channel and menubar runtime lifecycle. */
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <limits.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../inject/calls.h"
#include "../inject/unload.h"
#include "server-channel.h"
#include "server-sky.h"

extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *);

static char reqp[PATH_MAX], lastid[128];
static int pend, prewarmed;
static dispatch_source_t rsrc;
static pthread_mutex_t req_lk = PTHREAD_MUTEX_INITIALIZER;

int menubar_run(const char *cmd, const char *path, const char *rep);

static int
read_line(FILE *f, char *buf, size_t cap)
{
	return fgets(buf, (int)cap, f) && strchr(buf, '\n');
}

static void
serve_req(void *ctx)
{
	dispatch_source_t src = (dispatch_source_t)ctx;
	char id[128], cmd[1024], rep[PATH_MAX], ack[PATH_MAX + 4], *rc, *rr;
	FILE *f;

	if (!src || dispatch_source_testcancel(src) ||
	    __atomic_load_n(&rsrc, __ATOMIC_ACQUIRE) != src)
		return;
	pthread_mutex_lock(&req_lk);
	if (dispatch_source_testcancel(src) ||
	    __atomic_load_n(&rsrc, __ATOMIC_ACQUIRE) != src ||
	    !(f = fopen(reqp, "r"))) {
		pthread_mutex_unlock(&req_lk);
		return;
	}
	if (!read_line(f, id, sizeof(id)) || !read_line(f, cmd, sizeof(cmd)) ||
	    !read_line(f, rep, sizeof(rep))) {
		fclose(f);
		pthread_mutex_unlock(&req_lk);
		return;
	}
	fclose(f);
	*strchr(id, '\n') = '\0';
	*strchr(cmd, '\n') = '\0';
	*strchr(rep, '\n') = '\0';
	if (!strcmp(id, lastid)) {
		pthread_mutex_unlock(&req_lk);
		return;
	}
	rc = strdup(cmd);
	rr = strdup(rep);
	if (!rc || !rr) {
		free(rc);
		free(rr);
		pthread_mutex_unlock(&req_lk);
		return;
	}
	strlcpy(lastid, id, sizeof(lastid));
	pthread_mutex_unlock(&req_lk);
	snprintf(ack, sizeof(ack), "%s.ack", rep);
	if ((f = fopen(ack, "w")))
		fclose(f);
	dispatch_group_enter(mkd_calls());
	dispatch_async(dispatch_get_main_queue(), ^{
	  menubar_run(rc, NULL, rr);
	  free(rc);
	  free(rr);
	  dispatch_group_leave(mkd_calls());
	});
}

__attribute__((constructor)) static void
chan_listen(void)
{
	Dl_info di;
	char p[PATH_MAX], *s;
	FILE *f;
	int fd, do_prewarm = 0;
	dispatch_queue_t q;
	dispatch_source_t src;

	if (!dladdr((void *)chan_listen, &di) || !di.dli_fname)
		return;
	strlcpy(p, di.dli_fname, sizeof(p));
	if (!(s = strrchr(p, '.')))
		return;
	*s = '\0';
	pthread_mutex_lock(&req_lk);
	snprintf(reqp, sizeof(reqp), "%s.request", p);
	if ((f = fopen(reqp, "r"))) {
		if (read_line(f, lastid, sizeof(lastid)))
			*strchr(lastid, '\n') = '\0';
		fclose(f);
	}
	pthread_mutex_unlock(&req_lk);
	if (!(s = strrchr(p, '/')))
		return;
	*s = '\0';
	if ((fd = open(p, O_EVTONLY | O_CLOEXEC)) < 0)
		return;
	if (!(q = dispatch_queue_create("org.makde.menubar", 0))) {
		close(fd);
		return;
	}
	if (!(src = dispatch_source_create(DISPATCH_SOURCE_TYPE_VNODE, fd,
	                                   DISPATCH_VNODE_WRITE, q))) {
		close(fd);
		dispatch_release(q);
		return;
	}
	dispatch_set_context(src, src);
	dispatch_source_set_event_handler_f(src, serve_req);
	dispatch_source_set_cancel_handler(src, ^{
	  close(fd);
	  dispatch_release(src);
	  dispatch_release(q);
	  dispatch_group_leave(mkd_calls());
	});
	__atomic_store_n(&rsrc, src, __ATOMIC_RELEASE);
	dispatch_group_enter(mkd_calls());
	dispatch_resume(src);
	if (!__atomic_exchange_n(&prewarmed, 1, __ATOMIC_ACQ_REL))
		do_prewarm = 1;
	if (do_prewarm) {
		dispatch_group_enter(mkd_calls());
		dispatch_async(
			dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
			^{
			  mkd_sky_prewarm();
			  dispatch_group_leave(mkd_calls());
			});
	}
}

int
mkd_server_rearm(void)
{
	__block int cl;
	void (^b)(void) = ^{
	  int p = __atomic_load_n(&pend, __ATOMIC_ACQUIRE);
	  if ((p && mkd_unload_rearm(&pend)) ||
	      (!p && !__atomic_load_n(&rsrc, __ATOMIC_ACQUIRE)))
		  chan_listen();
	  cl = __atomic_load_n(&pend, __ATOMIC_ACQUIRE);
	};
	if (pthread_main_np())
		b();
	else
		dispatch_sync(dispatch_get_main_queue(), b);
	return cl;
}

int
mkd_server_schedule_retire(void)
{
	if (!__atomic_load_n(&pend, __ATOMIC_ACQUIRE)) {
		dispatch_source_t src =
			__atomic_exchange_n(&rsrc, NULL, __ATOMIC_ACQ_REL);
		if (src)
			dispatch_source_cancel(src);
	}
	return mkd_unload_later((void *)chan_listen, 0, mkd_calls(),
	                        mkd_kawase_retire_check, &pend);
}

int
menubar_run(const char *cmd, const char *path, const char *rep)
{
	char part[PATH_MAX];
	FILE *out;
	void *pool;
	int rc;

	(void)path;
	if (snprintf(part, sizeof(part), "%s.part", rep) >=
	            (int)sizeof(part) ||
	    !(out = fopen(part, "w")))
		return 1;
	pool = objc_autoreleasePoolPush();
	rc = mkd_kawase_execute(cmd, out);
	objc_autoreleasePoolPop(pool);
	fclose(out);
	rename(part, rep);
	return rc;
}

const char *
mkd_menubar_rearm(const char *cmd, const char *arg)
{
	(void)cmd;
	(void)arg;
	return mkd_server_rearm() ?
	               "ERROR: WindowServer runtime is retiring\n" :
	               "PASS\n";
}
