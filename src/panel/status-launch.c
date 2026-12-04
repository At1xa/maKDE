#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../objc.h"
#include "exit-wait.h"
#include "status-launch.h"
#include "status-record.h"

extern char **environ;

struct launch_item {
	struct mak4_status_launches *owner;
	struct launch_item *next;
	dispatch_source_t source;
	pid_t child;
	pid_t target;
	uint64_t birth;
	void (*finished)(int, void *);
	void *ctx;
	void (*cleanup)(void *);
	int reaped;
};

struct mak4_status_launches {
	struct launch_item *items;
	unsigned refs;
	int stopped;
};

static void
release(struct mak4_status_launches *l)
{
	if (--l->refs)
		return;
	free(l);
}

static void
unlink_item(struct mak4_status_launches *l, struct launch_item *it)
{
	struct launch_item **cur;

	for (cur = &l->items; *cur; cur = &(*cur)->next) {
		if (*cur == it) {
			*cur = it->next;
			it->next = NULL;
			return;
		}
	}
}

static void
reap_child(pid_t child, int *status)
{
	*status = 0;
	while (waitpid(child, status, 0) < 0 && errno == EINTR)
		;
}

static void
on_cancel(void *arg)
{
	struct launch_item *it = arg;
	struct mak4_status_launches *l = it->owner;

	dispatch_release(it->source);
	if (it->cleanup)
		it->cleanup(it->ctx);
	free(it);
	release(l);
}

static void
on_exit(void *arg)
{
	struct launch_item *it = arg;
	struct mak4_status_launches *l = it->owner;
	int status, code, ok;

	unlink_item(l, it);
	if (it->reaped)
		return;
	it->reaped = 1;
	reap_child(it->child, &status);
	if (WIFEXITED(status))
		code = WEXITSTATUS(status);
	else if (WIFSIGNALED(status))
		code = 128 + WTERMSIG(status);
	else
		code = 1;
	dispatch_source_cancel(it->source);
	if (!l->stopped) {
		ok = !code && mak4_status_owner_birth(it->target) == it->birth;
		if (code)
			fprintf(stderr, "Panel: pid %d status update failed\n",
			        it->target);
		it->finished(ok, it->ctx);
	}
}

struct mak4_status_launches *
mak4_status_launches_create(void)
{
	struct mak4_status_launches *l = calloc(1, sizeof(*l));

	if (!l)
		return NULL;
	l->refs = 1;
	return l;
}

void
mak4_status_launches_stop(struct mak4_status_launches *l)
{
	struct launch_item *it;
	int status;

	if (!l)
		return;
	l->stopped = 1;
	while ((it = l->items)) {
		l->items = it->next;
		it->next = NULL;
		if (!it->reaped) {
			it->reaped = 1;
			mak4_exit_wait(it->child, -1);
			reap_child(it->child, &status);
		}
		dispatch_source_cancel(it->source);
	}
	release(l);
}

static int
launch_internal(struct mak4_status_launches *l, const char *root,
                const char *state, pid_t pid, void (*finished)(int, void *),
                void *ctx, void (*cleanup)(void *))
{
	char exe[PATH_MAX], record[PATH_MAX], logpath[PATH_MAX], pidstr[32];
	char *argv[6];
	posix_spawn_file_actions_t actions;
	struct launch_item *it;
	uint64_t birth;
	pid_t child = 0;
	int devnull, logfd, err, status;

	if (!l || l->stopped || !finished || !root || !state ||
	    !(birth = mak4_status_owner_birth(pid)))
		return 0;
	if (snprintf(exe, sizeof(exe), "%s/build/menubar-status", root) >=
	            (int)sizeof(exe) ||
	    snprintf(record, sizeof(record), "%s/status.pids", state) >=
	            (int)sizeof(record) ||
	    snprintf(logpath, sizeof(logpath), "%s/status.log", state) >=
	            (int)sizeof(logpath) ||
	    snprintf(pidstr, sizeof(pidstr), "%d", pid) >= (int)sizeof(pidstr))
		return 0;
	if (mak4_status_record_add(record, pid)) {
		fprintf(stderr, "Panel: cannot record status owner %d\n", pid);
		return 0;
	}
	devnull = open("/dev/null", O_RDONLY);
	logfd = open(logpath, O_WRONLY | O_APPEND);
	posix_spawn_file_actions_init(&actions);
	if (devnull >= 0)
		posix_spawn_file_actions_adddup2(&actions, devnull,
		                                 STDIN_FILENO);
	if (logfd >= 0) {
		posix_spawn_file_actions_adddup2(&actions, logfd,
		                                 STDOUT_FILENO);
		posix_spawn_file_actions_adddup2(&actions, logfd,
		                                 STDERR_FILENO);
	}
	argv[0] = exe;
	argv[1] = (char *)root;
	argv[2] = "on";
	argv[3] = "--pid";
	argv[4] = pidstr;
	argv[5] = NULL;
	err = posix_spawn(&child, exe, &actions, NULL, argv, environ);
	posix_spawn_file_actions_destroy(&actions);
	if (devnull >= 0)
		close(devnull);
	if (logfd >= 0)
		close(logfd);
	if (err) {
		fprintf(stderr, "Panel: %s\n", strerror(err));
		return 0;
	}
	if (!(it = calloc(1, sizeof(*it)))) {
		reap_child(child, &status);
		return 0;
	}
	it->source = dispatch_source_create(
		DISPATCH_SOURCE_TYPE_PROC, (uintptr_t)child,
		DISPATCH_PROC_EXIT, dispatch_get_main_queue());
	if (!it->source) {
		free(it);
		reap_child(child, &status);
		return 0;
	}
	it->owner = l;
	it->child = child;
	it->target = pid;
	it->birth = birth;
	it->finished = finished;
	it->ctx = ctx;
	it->cleanup = cleanup;
	it->next = l->items;
	l->items = it;
	l->refs++;
	dispatch_set_context(it->source, it);
	dispatch_source_set_event_handler_f(it->source, on_exit);
	dispatch_source_set_cancel_handler_f(it->source, on_cancel);
	dispatch_resume(it->source);
	return 1;
}

int
mak4_status_launch_c(struct mak4_status_launches *l, const char *root,
                     const char *state, pid_t pid,
                     void (*finished)(int, void *), void *ctx)
{
	return launch_internal(l, root, state, pid, finished, ctx, NULL);
}

static void
block_trampoline(int ok, void *ctx)
{
	void (^fn)(int) = (void (^)(int))ctx;

	fn(ok);
}

static void
block_cleanup(void *ctx)
{
	Block_release(ctx);
}

int
mak4_status_launch(struct mak4_status_launches *l, id root, id state,
                   pid_t pid, void (^finished)(int))
{
	const char *rpath, *spath;
	void (^copy)(int);

	if (!root || !state || !finished)
		return 0;
	rpath = MSG(const char *, root, "UTF8String");
	spath = MSG(const char *, state, "UTF8String");
	if (!rpath || !spath || !(copy = Block_copy(finished)))
		return 0;
	if (!launch_internal(l, rpath, spath, pid, block_trampoline,
	                     (void *)copy, block_cleanup)) {
		Block_release(copy);
		return 0;
	}
	return 1;
}
