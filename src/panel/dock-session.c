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

extern char **environ;

struct mak4_dock_session {
	char *root, *state;
	char copy[PATH_MAX], port[128], oldport[128];
	pid_t dock, child;
	dispatch_queue_t queue;
	unsigned int references;
	volatile sig_atomic_t stopped;
	int stage, reuse;
	void (^finished)(int);
};

static void advance(struct mak4_dock_session *);

static void
release(struct mak4_dock_session *session)
{
	if (__atomic_sub_fetch(&session->references, 1, __ATOMIC_ACQ_REL))
		return;
	Block_release(session->finished);
	dispatch_release(session->queue);
	free(session->root);
	free(session->state);
	free(session);
}

static int
prepare(struct mak4_dock_session *session)
{
	CC_MD5_CTX hash;
	unsigned char digest[CC_MD5_DIGEST_LENGTH], bytes[16384];
	char source[PATH_MAX], temporary[PATH_MAX], record[PATH_MAX];
	char sum[CC_MD5_DIGEST_LENGTH * 2 + 1];
	FILE *file;
	int oldpid, ready;
	ssize_t count;
	int fd;
	size_t i;

	if (snprintf(source, sizeof(source), "%s/build/dock-background.dylib",
	    session->root) >= (int)sizeof(source))
		return 0;
	if ((fd = open(source, O_RDONLY | O_CLOEXEC)) < 0)
		return 0;
	CC_MD5_Init(&hash);
	while ((count = read(fd, bytes, sizeof(bytes))) != 0) {
		if (count < 0) {
			if (errno == EINTR)
				continue;
			close(fd);
			return 0;
		}
		CC_MD5_Update(&hash, bytes, (CC_LONG)count);
	}
	close(fd);
	CC_MD5_Final(digest, &hash);
	for (i = 0; i < sizeof(digest); i++)
		snprintf(sum + i * 2, 3, "%02x", digest[i]);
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

static void
advance(struct mak4_dock_session *session)
{
	char executable[PATH_MAX], assets[PATH_MAX], pid[32];
	char *argv[6];
	dispatch_source_t exit;
	pid_t child;
	int error;

	if (session->stopped)
		return;
	if (session->stage == 4) {
		complete(session, 1);
		return;
	}
	snprintf(executable, sizeof(executable), "%s/build/%s", session->root,
	    session->stage == 1 && !session->reuse
	        ? "mak4-inject" : "dock-call");
	snprintf(assets, sizeof(assets), "%s/assets/panel", session->root);
	snprintf(pid, sizeof(pid), "%d", session->dock);
	argv[0] = executable;
	argv[1] = !session->stage ? session->oldport :
	    session->stage == 1 && !session->reuse ? pid : session->port;
	argv[2] = !session->stage ? "release" : session->stage == 1 ?
	    session->reuse ? "ping" : session->copy :
	    session->stage == 2 ? "fade-on" : "frames-retire";
	argv[3] = session->stage > 1 ? assets : NULL;
	argv[4] = NULL;
	error = posix_spawn(&child, executable, NULL, NULL, argv, environ);
	if (error) {
		complete(session, 0);
		return;
	}
	session->child = child;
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
		session->child = 0;
		dispatch_source_cancel(exit);
		if (!session->stopped) {
			if (reaped == child && WIFEXITED(status) &&
			    (!WEXITSTATUS(status) ||
			    (!session->stage && WEXITSTATUS(status) == 3))) {
				++session->stage;
				advance(session);
			} else if (reaped == child && WIFEXITED(status) &&
			    session->stage == 1 && session->reuse) {
				/* A saved record may name a dead endpoint. */
				session->reuse = 0;
				advance(session);
			} else {
				complete(session, 0);
			}
		}
	});
	dispatch_source_set_cancel_handler(exit, ^{
		dispatch_release(exit);
		release(session);
	});
	dispatch_resume(exit);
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
				advance(session);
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
	 * Children exit on their own timeouts and the exit source reaps them.
	 * Killing mak4-inject mid-load would leak its memory in the Dock.
	 */
	release(session);
}

void
mak4_dock_session_handoff(struct mak4_dock_session *session,
    const char *service)
{
	char executable[PATH_MAX], *name, *argv[5];
	dispatch_source_t exit;
	pid_t child;

	if (!session || session->stopped || session->stage != 4)
		return;
	snprintf(executable, sizeof(executable), "%s/build/dock-call",
	    session->root);
	if (!(name = strdup(service)))
		abort();
	argv[0] = executable;
	argv[1] = session->port;
	argv[2] = "server-handoff";
	argv[3] = name;
	argv[4] = NULL;
	if (posix_spawn(&child, executable, NULL, NULL, argv, environ)) {
		fprintf(stderr, "Panel: cannot run dock-call for %s\n", name);
		free(name);
		return;
	}
	__atomic_add_fetch(&session->references, 1, __ATOMIC_RELAXED);
	exit = dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC,
	    (uintptr_t)child, DISPATCH_PROC_EXIT, session->queue);
	if (!exit)
		abort();
	dispatch_source_set_event_handler(exit, ^{
		int status = 0;
		pid_t reaped;

		do {
			reaped = waitpid(child, &status, WNOHANG);
		} while (reaped < 0 && errno == EINTR);
		if (reaped != child || !WIFEXITED(status) ||
		    WEXITSTATUS(status))
			fprintf(stderr, "Panel: Dock server handoff to %s "
			    "failed\n", name);
		dispatch_source_cancel(exit);
	});
	dispatch_source_set_cancel_handler(exit, ^{
		dispatch_release(exit);
		free(name);
		release(session);
	});
	dispatch_resume(exit);
}
