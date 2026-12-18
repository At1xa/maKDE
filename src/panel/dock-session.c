#include <Block.h>
#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <copyfile.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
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
#include "dock-session.h"

extern char **environ;

enum {
	DS_STAGE_RELEASE = 0,
	DS_STAGE_INJECT = 1,
	DS_STAGE_RETIRE = 2,
};

struct mkd_dock_session {
	char *root, *state, copy[PATH_MAX], port[128], oldport[128];
	CFMessagePortRef target;
	pid_t dock;
	dispatch_queue_t q;
	unsigned refs;
	volatile sig_atomic_t stopped;
	int reuse;
	void (*on_ready)(int);
	void (^done)(int);
};

static int
child_ok(pid_t r, pid_t child, int st)
{
	return r == child && WIFEXITED(st) && !WEXITSTATUS(st);
}

static void ds_adv(struct mkd_dock_session *s, int stage);

static void
ds_rel(struct mkd_dock_session *s)
{
	if (__atomic_sub_fetch(&s->refs, 1, __ATOMIC_ACQ_REL) != 0)
		return;
	if (s->target)
		CFRelease(s->target);
	if (s->done)
		Block_release(s->done);
	if (s->q)
		dispatch_release(s->q);
	free(s->root);
	free(s->state);
	free(s);
}

static int
ds_write_loaded(struct mkd_dock_session *s)
{
	char path[PATH_MAX], tmp[PATH_MAX];
	FILE *f;
	int ok = 0;

	snprintf(path, PATH_MAX, "%s/dock-background.loaded", s->state);
	snprintf(tmp, PATH_MAX, "%s/dock-background.%d", s->state, getpid());
	if ((f = fopen(tmp, "w"))) {
		fprintf(f, "%d %s\n", s->dock, s->port);
		ok = !fclose(f) && !rename(tmp, path);
	}
	unlink(tmp);
	return ok;
}

static void
ds_done(struct mkd_dock_session *s, int ok)
{
	if (s->stopped)
		return;
	if (ok)
		ok = ds_write_loaded(s);
	if (s->on_ready)
		s->on_ready(ok);
	__atomic_add_fetch(&s->refs, 1, __ATOMIC_RELAXED);
	dispatch_async(dispatch_get_main_queue(), ^{
	  if (!s->stopped && s->done)
		  s->done(ok);
	  ds_rel(s);
	});
}

static int
ds_req(struct mkd_dock_session *s, const char *verb, const char *arg)
{
	char *av[2] = { (char *)verb, (char *)arg };
	int st;

	if (!s->target && !(s->target = mkd_dock_port(s->port)))
		return 3;
	st = mkd_dock_send(s->target, arg ? 2 : 1, av, 0);
	if (st == 3) {
		CFRelease(s->target);
		s->target = NULL;
	}
	return st;
}

static void
ds_adv(struct mkd_dock_session *s, int stage)
{
	char as[PATH_MAX], ex[PATH_MAX], pid[32];
	char *verb = "release";
	char *av[4] = { ex, pid, s->copy, NULL };
	CFMessagePortRef old;
	dispatch_source_t ds;
	pid_t ch, r;
	int st = 0;

	if (stage == DS_STAGE_RELEASE) {
		old = mkd_dock_port(s->oldport);
		st = old ? mkd_dock_send(old, 1, &verb, 0) : 3;
		if (old)
			CFRelease(old);
		if (st && st != 3) {
			ds_done(s, 0);
			return;
		}
		stage = DS_STAGE_INJECT;
	}
	if (stage == DS_STAGE_INJECT && (!s->reuse || ds_req(s, "ping", 0))) {
		s->reuse = 0;
		snprintf(ex, PATH_MAX, "%s/build/mkd-inject", s->root);
		snprintf(pid, sizeof(pid), "%d", s->dock);
		if (posix_spawn(&ch, ex, NULL, NULL, av, environ)) {
			ds_done(s, 0);
			return;
		}
		__atomic_add_fetch(&s->refs, 1, __ATOMIC_RELAXED);
		ds = dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC,
		                            (uintptr_t)ch, DISPATCH_PROC_EXIT,
		                            s->q);
		if (ds) {
			dispatch_source_set_event_handler(ds, ^{
			  int cst = 0;
			  pid_t cr;
			  while ((cr = waitpid(ch, &cst, WNOHANG)) < 0 &&
				 errno == EINTR)
				  ;
			  if (cr == 0)
				  while ((cr = waitpid(ch, &cst, 0)) < 0 &&
					 errno == EINTR)
					  ;
			  dispatch_source_cancel(ds);
			  if (!s->stopped) {
				  if (child_ok(cr, ch, cst))
					  ds_adv(s, DS_STAGE_RETIRE);
				  else
					  ds_done(s, 0);
			  }
			});
			dispatch_source_set_cancel_handler(ds, ^{
			  dispatch_release(ds);
			  ds_rel(s);
			});
			dispatch_resume(ds);
			return;
		}
		while ((r = waitpid(ch, &st, 0)) < 0 && errno == EINTR)
			;
		if (!s->stopped) {
			if (child_ok(r, ch, st))
				ds_adv(s, DS_STAGE_RETIRE);
			else
				ds_done(s, 0);
		}
		ds_rel(s);
		return;
	}
	if (s->stopped)
		return;
	if (!mkd_asset_dir(s->root, "panel", as, PATH_MAX))
		snprintf(as, PATH_MAX, "%s/build/assets/panel", s->root);
	ds_done(s, !ds_req(s, "frames-retire", as));
}

struct mkd_dock_session *
mkd_dock_session_start(const char *root, const char *state, pid_t pid,
                       void (*on_ready)(int), void (^fin)(int))
{
	struct mkd_dock_session *s = NULL;
	dispatch_queue_attr_t attr = dispatch_queue_attr_make_with_qos_class(
		DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0);

	if (!root || !state || !(s = calloc(1, sizeof(*s))) ||
	    !(s->root = strdup(root)) || !(s->state = strdup(state)) ||
	    !(s->q = dispatch_queue_create("org.makde.dock-session", attr))) {
		fprintf(stderr, "Panel: cannot start dock session\n");
		if (s) {
			free(s->root);
			free(s->state);
			free(s);
		}
		if (fin) {
			void (^cb)(int) = Block_copy(fin);
			dispatch_async(dispatch_get_main_queue(), ^{
			  cb(0);
			  Block_release(cb);
			});
		}
		return NULL;
	}
	s->dock = pid;
	s->refs = 2;
	s->on_ready = on_ready;
	s->done = fin ? Block_copy(fin) : NULL;
	dispatch_async(s->q, ^{
	  char src[PATH_MAX], tmp[PATH_MAX], rec[PATH_MAX], sum[33];
	  FILE *f;
	  int op, ok, st = DS_STAGE_INJECT;

	  if (s->stopped) {
		  ds_rel(s);
		  return;
	  }
	  ok = snprintf(src, PATH_MAX, "%s/build/dock-background.dylib",
		        s->root) < PATH_MAX &&
	       mkd_file_digest(src, MKD_MD5, sum) >= 0 &&
	       snprintf(s->copy, PATH_MAX, "%s/dock-background-%s.dylib",
		        s->state, sum) < PATH_MAX;
	  if (ok) {
		  snprintf(s->port, sizeof(s->port),
			   "org.makde.dock-background-%s", sum);
		  if (access(s->copy, F_OK)) {
			  if (mkdir(s->state, 0755) < 0 && errno != EEXIST) {
				  ok = 0;
			  } else {
				  snprintf(tmp, PATH_MAX,
					   "%s/.dock-background.%d.%d",
					   s->state, getpid(), s->dock);
				  unlink(tmp);
				  ok = !copyfile(src, tmp, NULL,
					         COPYFILE_DATA |
					                 COPYFILE_EXCL) &&
				       (!link(tmp, s->copy) ||
					errno == EEXIST);
				  unlink(tmp);
			  }
		  }
	  }
	  if (!ok) {
		  ds_done(s, 0);
		  ds_rel(s);
		  return;
	  }
	  snprintf(rec, PATH_MAX, "%s/dock-background.loaded", s->state);
	  if ((f = fopen(rec, "r"))) {
		  if (fscanf(f, "%d %127s", &op, s->oldport) == 2 &&
		      op == s->dock &&
		      !strncmp(s->oldport, "org.makde.dock-background-",
			       sizeof("org.makde.dock-background-") - 1)) {
			  if (strcmp(s->oldport, s->port))
				  st = DS_STAGE_RELEASE;
			  else
				  s->reuse = 1;
		  }
		  fclose(f);
	  }
	  ds_adv(s, st);
	  ds_rel(s);
	});
	return s;
}

void
mkd_dock_session_stop(struct mkd_dock_session *s)
{
	if (s && !s->stopped) {
		s->stopped = 1;
		ds_rel(s);
	}
}
