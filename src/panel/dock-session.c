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

static void
release(struct mak4_dock_session *session)
{
	if (__atomic_sub_fetch(&session->references, 1, __ATOMIC_ACQ_REL))
		return;
	if (session->target)
		CFRelease(session->target);
	Block_release(session->finished);
	dispatch_release(session->queue);
	free(session->root);
	free(session->state);
	free(session);
}

static int
prepare(struct mak4_dock_session *session)
{
	char source[PATH_MAX], temporary[PATH_MAX], record[PATH_MAX];
	char sum[CC_MD5_DIGEST_LENGTH * 2 + 1];
	FILE *file;
	int oldpid, ready;

	if (snprintf(source, sizeof(source), "%s/build/dock-background.dylib",
	    session->root) >= (int)sizeof(source))
		return 0;
	if (mak4_file_digest(source, MAK4_MD5, sum) < 0)
		return 0;
	if (snprintf(session->copy, sizeof(session->copy),
	    "%s/dock-background-%s.dylib", session->state, sum) >=
	    (int)sizeof(session->copy))
		return 0;
	snprintf(session->port, sizeof(session->port),
	    "org.mak4.dock-background-%s", sum);
	if (access(session->copy, F_OK) != 0) {
		snprintf(temporary, sizeof(temporary),
		    "%s/.dock-background.%d.%d", session->state, getpid(),
		    session->dock);
		unlink(temporary);
		if (copyfile(source, temporary, NULL,
		    COPYFILE_DATA | COPYFILE_EXCL))
			return 0;
		ready = !link(temporary, session->copy) || errno == EEXIST;
		unlink(temporary);
		if (!ready)
			return 0;
	}
	session->stage = 1;
	snprintf(record, sizeof(record), "%s/dock-background.loaded",
	    session->state);
	if ((file = fopen(record, "r"))) {
		if (fscanf(file, "%d %127s", &oldpid,
		    session->oldport) == 2 && oldpid == session->dock &&
		    !strncmp(session->oldport,
		    "org.mak4.dock-background-", 25)) {
			if (strcmp(session->oldport, session->port))
				session->stage = 0;
			else
				session->reuse = 1;
		}
		fclose(file);
	}
	return 1;
}

static void
complete(struct mak4_dock_session *session, int success)
{
	char path[PATH_MAX], temporary[PATH_MAX];
	FILE *file;

	if (session->stopped)
		return;
	if (success) {
		snprintf(path, sizeof(path), "%s/dock-background.loaded",
		    session->state);
		snprintf(temporary, sizeof(temporary), "%s/dock-background.%d",
		    session->state, getpid());
		if ((file = fopen(temporary, "w"))) {
			fprintf(file, "%d %s\n", session->dock, session->port);
			if (fclose(file) || rename(temporary, path))
				success = 0;
			unlink(temporary);
		} else {
			success = 0;
		}
	}
	__atomic_add_fetch(&session->references, 1, __ATOMIC_RELAXED);
	dispatch_async(dispatch_get_main_queue(), ^{
		if (!session->stopped)
			session->finished(success);
		release(session);
	});
}

/* Returns the runtime's status, or 3 when its port is not open. */
static int
request(struct mak4_dock_session *session, const char *verb,
    const char *argument)
{
	char *argv[2];
	int status;

	if (!session->target &&
	    !(session->target = mak4_dock_port(session->port)))
		return 3;
	argv[0] = (char *)verb;
	argv[1] = (char *)argument;
	status = mak4_dock_send(session->target, argument ? 2 : 1, argv, NULL);
	if (status == 3) {
		CFRelease(session->target);
		session->target = NULL;
	}
	return status;
}

static void
inject(struct mak4_dock_session *session)
{
	char executable[PATH_MAX], pid[32], *argv[4];
	dispatch_source_t exit;
	pid_t child;

	snprintf(executable, sizeof(executable), "%s/build/mak4-inject",
	    session->root);
	snprintf(pid, sizeof(pid), "%d", session->dock);
	argv[0] = executable;
	argv[1] = pid;
	argv[2] = session->copy;
	argv[3] = NULL;
	if (posix_spawn(&child, executable, NULL, NULL, argv, environ)) {
		complete(session, 0);
		return;
	}
	__atomic_add_fetch(&session->references, 1, __ATOMIC_RELAXED);
	exit = dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC,
	    (uintptr_t)child, DISPATCH_PROC_EXIT, session->queue);
	if (!exit)
		abort();
	dispatch_source_set_event_handler(exit, ^{
		int status;
		pid_t reaped;

		do {
			reaped = waitpid(child, &status, WNOHANG);
		} while (reaped < 0 && errno == EINTR);
		dispatch_source_cancel(exit);
		if (session->stopped)
			return;
		if (reaped == child && WIFEXITED(status) &&
		    !WEXITSTATUS(status))
			advance(session, 2);
		else
			complete(session, 0);
	});
	dispatch_source_set_cancel_handler(exit, ^{
		dispatch_release(exit);
		release(session);
	});
	dispatch_resume(exit);
}

/* Runs on the session queue; only injection leaves it for a child. */
static void
advance(struct mak4_dock_session *session, int stage)
{
	char assets[PATH_MAX];
	CFMessagePortRef old;
	char *verb = "release";
	int status;

	snprintf(assets, sizeof(assets), "%s/assets/panel", session->root);
	if (stage == 0) {
		status = (old = mak4_dock_port(session->oldport)) ?
		    mak4_dock_send(old, 1, &verb, NULL) : 3;
		if (old)
			CFRelease(old);
		if (status && status != 3) {
			complete(session, 0);
			return;
		}
		stage = 1;
	}
	if (stage == 1) {
		/* A saved record may name a dead endpoint. */
		if (!session->reuse || request(session, "ping", NULL)) {
			session->reuse = 0;
			inject(session);
			return;
		}
	}
	if (session->stopped)
		return;
	session->stage = 2;
	if (request(session, "fade-on", assets)) {
		complete(session, 0);
		return;
	}
	session->stage = 3;
	if (session->stopped)
		return;
	if (request(session, "frames-retire", assets)) {
		complete(session, 0);
		return;
	}
	session->stage = 4;
	complete(session, 1);
}


struct mak4_dock_session *
mak4_dock_session_start(const char *root, const char *state, pid_t pid,
    void (^finished)(int))
{
	struct mak4_dock_session *session;
	dispatch_queue_attr_t attr;

	if (!(session = calloc(1, sizeof(*session))) ||
	    !(session->root = strdup(root)) ||
	    !(session->state = strdup(state)))
		abort();
	attr = dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL,
	    QOS_CLASS_USER_INITIATED, 0);
	session->queue = dispatch_queue_create("org.mak4.dock-session", attr);
	if (!session->queue)
		abort();
	session->dock = pid;
	session->references = 2;
	session->finished = Block_copy(finished);
	dispatch_async(session->queue, ^{
		if (!session->stopped) {
			if (prepare(session))
				advance(session, session->stage);
			else
				complete(session, 0);
		}
		release(session);
	});
	return session;
}

void
mak4_dock_session_stop(struct mak4_dock_session *session)
{
	if (!session || session->stopped)
		return;
	session->stopped = 1;
	/*
	 * Requests and mak4-inject end on their own timeouts and the exit source reaps them.
	 * Killing mak4-inject mid-load would leak its memory in the Dock.
	 */
	release(session);
}

void
mak4_dock_session_handoff(struct mak4_dock_session *session,
    const char *service)
{
	char *name;

	if (!session || session->stopped || session->stage != 4)
		return;
	if (!(name = strdup(service)))
		abort();
	__atomic_add_fetch(&session->references, 1, __ATOMIC_RELAXED);
	dispatch_async(session->queue, ^{
		if (request(session, "server-handoff", name))
			fprintf(stderr, "Panel: Dock server handoff to %s "
			    "failed\n", name);
		free(name);
		release(session);
	});
}
