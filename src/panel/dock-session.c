#include <Block.h>
#include <CommonCrypto/CommonDigest.h>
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
#include "dock-session.h"
#include "../asset-path.h"
#include "../dock/call.h"
#include "../digest.h"

extern char **environ;

struct mak4_dock_session {
	char *root, *state;
	char copy[PATH_MAX], port[128], oldport[128];
	CFMessagePortRef target;
	pid_t dock;
	dispatch_queue_t queue;
	unsigned int references;
	volatile sig_atomic_t stopped;
	int stage, reuse;
	void (^finished)(int);
};

static void advance(struct mak4_dock_session *, int);

static void release(struct mak4_dock_session *s) {
	if (__atomic_sub_fetch(&s->references, 1, __ATOMIC_ACQ_REL)) return;
	if (s->target) CFRelease(s->target);
	if (s->finished) Block_release(s->finished);
	if (s->queue) dispatch_release(s->queue);
	free(s->root); free(s->state); free(s);
}

static int prepare(struct mak4_dock_session *s) {
	char src[PATH_MAX], tmp[PATH_MAX], rec[PATH_MAX], sum[CC_MD5_DIGEST_LENGTH * 2 + 1];
	FILE *f;
	int oldpid, ready;

	if (snprintf(src, sizeof(src), "%s/build/dock-background.dylib", s->root) >= (int)sizeof(src) ||
	    mak4_file_digest(src, MAK4_MD5, sum) < 0 ||
	    snprintf(s->copy, sizeof(s->copy), "%s/dock-background-%s.dylib", s->state, sum) >= (int)sizeof(s->copy))
		return 0;
	snprintf(s->port, sizeof(s->port), "org.mak4.dock-background-%s", sum);
	if (access(s->copy, F_OK) != 0) {
		snprintf(tmp, sizeof(tmp), "%s/.dock-background.%d.%d", s->state, getpid(), s->dock);
		unlink(tmp);
		if (copyfile(src, tmp, NULL, COPYFILE_DATA | COPYFILE_EXCL)) return 0;
		ready = !link(tmp, s->copy) || errno == EEXIST;
		unlink(tmp);
		if (!ready) return 0;
	}
	s->stage = 1;
	snprintf(rec, sizeof(rec), "%s/dock-background.loaded", s->state);
	if ((f = fopen(rec, "r"))) {
		if (fscanf(f, "%d %127s", &oldpid, s->oldport) == 2 && oldpid == s->dock &&
		    !strncmp(s->oldport, "org.mak4.dock-background-", 25)) {
			if (strcmp(s->oldport, s->port)) s->stage = 0;
			else s->reuse = 1;
		}
		fclose(f);
	}
	return 1;
}

static void complete(struct mak4_dock_session *s, int ok) {
	char path[PATH_MAX], tmp[PATH_MAX];
	FILE *f;
	if (s->stopped) return;
	if (ok) {
		snprintf(path, sizeof(path), "%s/dock-background.loaded", s->state);
		snprintf(tmp, sizeof(tmp), "%s/dock-background.%d", s->state, getpid());
		if ((f = fopen(tmp, "w"))) {
			fprintf(f, "%d %s\n", s->dock, s->port);
			if (fclose(f) || rename(tmp, path)) ok = 0;
			unlink(tmp);
		} else ok = 0;
	}
	__atomic_add_fetch(&s->references, 1, __ATOMIC_RELAXED);
	dispatch_async(dispatch_get_main_queue(), ^{
		if (!s->stopped && s->finished) s->finished(ok);
		release(s);
	});
}

static int request(struct mak4_dock_session *s, const char *verb, const char *arg) {
	char *argv[2] = {(char *)verb, (char *)arg};
	int st;
	if (!s->target && !(s->target = mak4_dock_port(s->port))) return 3;
	st = mak4_dock_send(s->target, arg ? 2 : 1, argv, NULL);
	if (st == 3) { CFRelease(s->target); s->target = NULL; }
	return st;
}

static void inject(struct mak4_dock_session *s) {
	char exe[PATH_MAX], pid[32], *argv[4] = {exe, pid, s->copy, NULL};
	dispatch_source_t ex;
	pid_t child;

	snprintf(exe, sizeof(exe), "%s/build/mak4-inject", s->root);
	snprintf(pid, sizeof(pid), "%d", s->dock);
	if (posix_spawn(&child, exe, NULL, NULL, argv, environ)) { complete(s, 0); return; }
	__atomic_add_fetch(&s->references, 1, __ATOMIC_RELAXED);
	ex = dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC,
	    (uintptr_t)child, DISPATCH_PROC_EXIT, s->queue);
	if (!ex) {
		int st = 0;
		pid_t reaped;
		fprintf(stderr,
		    "Panel: cannot watch mak4-inject %d; waiting\n",
		    (int)child);
		do {
			reaped = waitpid(child, &st, 0);
		} while (reaped < 0 && errno == EINTR);
		if (!s->stopped) {
			if (reaped == child && WIFEXITED(st) &&
			    !WEXITSTATUS(st))
				advance(s, 2);
			else
				complete(s, 0);
		}
		release(s);
		return;
	}
	dispatch_source_set_event_handler(ex, ^{
		int st;
		pid_t reaped;
		do { reaped = waitpid(child, &st, WNOHANG); } while (reaped < 0 && errno == EINTR);
		dispatch_source_cancel(ex);
		if (s->stopped) return;
		if (reaped == child && WIFEXITED(st) && !WEXITSTATUS(st)) advance(s, 2);
		else complete(s, 0);
	});
	dispatch_source_set_cancel_handler(ex, ^{ dispatch_release(ex); release(s); });
	dispatch_resume(ex);
}

static void advance(struct mak4_dock_session *s, int stage) {
	char assets[PATH_MAX], *verb = "release";
	CFMessagePortRef old;
	int st;

	if (!mak4_asset_dir(s->root, "panel", assets, sizeof(assets)))
		snprintf(assets, sizeof(assets), "%s/assets/panel", s->root);
	if (stage == 0) {
		st = (old = mak4_dock_port(s->oldport)) ? mak4_dock_send(old, 1, &verb, NULL) : 3;
		if (old) CFRelease(old);
		if (st && st != 3) { complete(s, 0); return; }
		stage = 1;
	}
	if (stage == 1 && (!s->reuse || request(s, "ping", NULL))) { s->reuse = 0; inject(s); return; }
	if (s->stopped) return;
	s->stage = 2;
	if (request(s, "fade-on", assets)) { complete(s, 0); return; }
	s->stage = 3;
	if (s->stopped) return;
	if (request(s, "frames-retire", assets)) {
		request(s, "fade-off", assets);
		complete(s, 0);
		return;
	}
	s->stage = 4;
	complete(s, 1);
}

struct mak4_dock_session *mak4_dock_session_start(const char *root, const char *state, pid_t pid, void (^finished)(int)) {
	struct mak4_dock_session *s = NULL;
	dispatch_queue_attr_t attr;

	if (!root || !state) {
		fprintf(stderr, "Panel: invalid dock-session paths\n");
		goto fail;
	}
	attr = dispatch_queue_attr_make_with_qos_class(
	    DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0);
	if (!(s = calloc(1, sizeof(*s))) || !(s->root = strdup(root)) || !(s->state = strdup(state)) ||
	    !(s->queue = dispatch_queue_create("org.mak4.dock-session", attr))) {
		fprintf(stderr, "Panel: cannot allocate dock session\n");
		if (s) { free(s->root); free(s->state); free(s); }
		goto fail;
	}
	s->dock = pid; s->references = 2;
	s->finished = finished ? Block_copy(finished) : NULL;
	dispatch_async(s->queue, ^{
		if (!s->stopped) { if (prepare(s)) advance(s, s->stage); else complete(s, 0); }
		release(s);
	});
	return s;
fail:
	if (finished) {
		void (^cb)(int) = Block_copy(finished);
		dispatch_async(dispatch_get_main_queue(), ^{
			cb(0);
			Block_release(cb);
		});
	}
	return NULL;
}

void mak4_dock_session_stop(struct mak4_dock_session *s) {
	if (!s || s->stopped) return;
	s->stopped = 1;
	release(s);
}

void mak4_dock_session_handoff(struct mak4_dock_session *s, const char *service) {
	char *name;
	if (!s || s->stopped || s->stage != 4 || !service) return;
	if (!(name = strdup(service))) {
		fprintf(stderr, "Panel: cannot copy dock handoff service name\n");
		return;
	}
	__atomic_add_fetch(&s->references, 1, __ATOMIC_RELAXED);
	dispatch_async(s->queue, ^{
		if (!s->stopped && request(s, "server-handoff", name))
			fprintf(stderr, "Panel: Dock server handoff to %s failed\n", name);
		free(name); release(s);
	});
}
