#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <objc/message.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/proc.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../objc.h"
#include "../process.h"
#include "../util.h"
#include "status-launch.h"

struct launch {
	struct mkd_status_launches *session;
	struct launch *next;
	dispatch_source_t source;
	pid_t child, target;
	uint64_t birth;
	void (^finished)(int);
};

struct mkd_status_launches {
	struct launch *pending;
	unsigned refs;
	int stopped;
};

struct mkd_owner_watch {
	dispatch_source_t source;
	pid_t pid;
	uint64_t birth;
	int cancelled;
};

uint64_t
mkd_status_owner_birth(pid_t pid)
{
	return mkd_process_birth(pid, 1);
}

int
mkd_status_startup_begin(struct mkd_status_startup *startup,
                          const char *token)
{
	char *end;
	long pid;
	unsigned long long birth;
	int length;

	*startup = (struct mkd_status_startup){ 0 };
	if (!token || !*token)
		return 1;
	if (*token < '1' || *token > '9')
		return 0;
	errno = 0;
	pid = strtol(token, &end, 10);
	if (errno || pid > INT_MAX || *end != '.' || end[1] < '0' ||
	    end[1] > '9')
		return 0;
	birth = strtoull(end + 1, &end, 10);
	if (errno || *end || !birth)
		return 0;
	if (mkd_status_owner_birth(pid) != birth)
		return 1;
	length = snprintf(startup->notice, sizeof(startup->notice),
	                  "org.makde.panel.status-setup.%s", token);
	if (length < 0 || (size_t)length >= sizeof(startup->notice)) {
		startup->notice[0] = 0;
		return 0;
	}
	startup->controller = pid;
	startup->pending = 1;
	return 1;
}

int
mkd_status_startup_pending(const struct mkd_status_startup *startup)
{
	return startup->pending;
}

int
mkd_status_startup_finish(struct mkd_status_startup *startup)
{
	int pending = startup->pending;

	startup->pending = 0;
	return pending;
}

static dispatch_source_t
exit_source(pid_t pid)
{
	return dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC,
	                              (uintptr_t)pid, DISPATCH_PROC_EXIT,
	                              dispatch_get_main_queue());
}

void
mkd_owner_watch_stop(struct mkd_owner_watch *watch)
{
	if (!watch || watch->cancelled)
		return;
	watch->cancelled = 1;
	dispatch_source_cancel(watch->source);
}

struct mkd_owner_watch *
mkd_owner_watch_update(struct mkd_owner_watch *old, pid_t pid,
                        void (^exited)(const struct mkd_owner_watch *))
{
	struct mkd_owner_watch *watch;
	uint64_t birth;

	if (pid <= 0 || !exited) {
		mkd_owner_watch_stop(old);
		return NULL;
	}
	birth = mkd_status_owner_birth(pid);
	if (!birth) {
		mkd_owner_watch_stop(old);
		return NULL;
	}
	if (old && !old->cancelled && old->pid == pid && old->birth == birth)
		return old;
	mkd_owner_watch_stop(old);
	watch = calloc(1, sizeof(*watch));
	if (!watch)
		return NULL;
	watch->source = exit_source(pid);
	if (!watch->source) {
		free(watch);
		return NULL;
	}
	watch->pid = pid;
	watch->birth = birth;
	dispatch_source_set_event_handler(watch->source, ^{
	  if (!watch->cancelled)
		  exited(watch);
	});
	dispatch_source_set_cancel_handler(watch->source, ^{
	  dispatch_release(watch->source);
	  free(watch);
	});
	dispatch_resume(watch->source);
	return watch;
}

static int
record_owner(const char *path, pid_t pid)
{
	char line[32];
	int fd, length, result;

	fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
	if (fd < 0)
		return -1;
	length = snprintf(line, sizeof(line), "%d\n", pid);
	result = flock(fd, LOCK_EX);
	if (!result)
		result = mkd_write_all(fd, line, length);
	return close(fd) < 0 ? -1 : result;
}

int
mkd_status_record_forget(const char *path, pid_t pid)
{
	struct stat st;
	char *data = NULL, *line, *next, *end, *out;
	size_t size, offset = 0;
	int fd, result = -1;

	fd = open(path, O_RDWR | O_CLOEXEC);
	if (fd < 0)
		return errno == ENOENT ? 0 : -1;
	if (flock(fd, LOCK_EX) < 0 || fstat(fd, &st) < 0 || st.st_size < 0)
		goto done;
	size = (size_t)st.st_size;
	data = malloc(size + 1);
	if (!data)
		goto done;
	while (offset < size) {
		ssize_t n = read(fd, data + offset, size - offset);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			goto done;
		offset += n;
	}
	data[size] = 0;
	out = data;
	for (line = data; line < data + size; line = next) {
		next = memchr(line, '\n', data + size - line);
		next = next ? next + 1 : data + size;
		if (strtol(line, &end, 10) == pid && end > line &&
		    (end == next || (*end == '\n' && end + 1 == next)))
			continue;
		if (out != line)
			memmove(out, line, next - line);
		out += next - line;
	}
	/* Keep the locked inode shared with concurrent appenders. */
	if (out == data + size)
		result = 0;
	else if (lseek(fd, 0, SEEK_SET) == 0 &&
	         !mkd_write_all(fd, data, out - data))
		result = ftruncate(fd, out - data);
done:
	free(data);
	return close(fd) < 0 ? -1 : result;
}

struct mkd_status_launches *
mkd_status_launches_create(void)
{
	struct mkd_status_launches *session = calloc(1, sizeof(*session));

	if (session)
		session->refs = 1;
	return session;
}

static void
release_session(struct mkd_status_launches *session)
{
	if (!--session->refs)
		free(session);
}

static void
on_cancel(void *context)
{
	struct launch *job = context;

	dispatch_release(job->source);
	Block_release(job->finished);
	release_session(job->session);
	free(job);
}

static void
on_exit(void *context)
{
	struct launch *job = context, **link;
	struct mkd_status_launches *session = job->session;
	int code;

	if (session->stopped)
		return;
	/* A completion may stop the session and drain every other job. */
	for (link = &session->pending; *link != job; link = &(*link)->next)
		;
	*link = job->next;
	code = mkd_wait(job->child, NULL);
	dispatch_source_cancel(job->source);
	if (code)
		fprintf(stderr, "Panel: pid %d status update failed\n",
		        job->target);
	job->finished(!code &&
	              mkd_status_owner_birth(job->target) == job->birth);
}

void
mkd_status_launches_stop(struct mkd_status_launches *session)
{
	struct launch *job;

	if (!session)
		return;
	session->stopped = 1;
	while ((job = session->pending)) {
		session->pending = job->next;
		dispatch_source_cancel(job->source);
		if (mkd_exit_wait(job->child, 2000) == 0) {
			kill(job->child, SIGTERM);
			if (mkd_exit_wait(job->child, 500) == 0)
				kill(job->child, SIGKILL);
		}
		mkd_wait(job->child, NULL);
	}
	release_session(session);
}

static pid_t
spawn_status(const char *root, const char *state, pid_t pid)
{
	char exe[PATH_MAX], record[PATH_MAX], log[PATH_MAX], number[32];
	char *argv[] = { exe, (char *)root, "on", "--pid", number, NULL };
	int fd, saved;
	pid_t child;

	if (snprintf(exe, sizeof(exe), "%s/build/menubar-status", root) >=
	            PATH_MAX ||
	    snprintf(record, sizeof(record), "%s/status.pids", state) >=
	            PATH_MAX ||
	    snprintf(log, sizeof(log), "%s/status.log", state) >= PATH_MAX) {
		errno = ENAMETOOLONG;
		return -1;
	}
	if (record_owner(record, pid) < 0)
		return -1;
	snprintf(number, sizeof(number), "%d", pid);
	fd = open(log, O_WRONLY | O_APPEND | O_CLOEXEC);
	if (fd < 0)
		return mkd_spawn_env(argv, NULL, MKD_FD_NULL,
		                      MKD_FD_INHERIT, MKD_FD_INHERIT, NULL);
	child = mkd_spawn_env(argv, NULL, MKD_FD_NULL, fd, fd, NULL);
	saved = errno;
	close(fd);
	errno = saved;
	return child;
}

int
mkd_status_launch(struct mkd_status_launches *session, id root, id state,
                   pid_t pid, void (^finished)(int))
{
	struct launch *job;
	const char *dir = mkd_cstr(root), *records = mkd_cstr(state);
	uint64_t birth;

	if (!session || session->stopped || !finished || !dir || !records ||
	    pid <= 0)
		return 0;
	birth = mkd_status_owner_birth(pid);
	if (!birth || !(job = calloc(1, sizeof(*job))))
		return 0;
	job->finished = Block_copy(finished);
	if (!job->finished) {
		free(job);
		return 0;
	}
	job->child = spawn_status(dir, records, pid);
	if (job->child < 0) {
		fprintf(stderr, "Panel: cannot start status for %d: %s\n", pid,
		        strerror(errno));
		goto fail;
	}
	job->source = exit_source(job->child);
	if (!job->source) {
		mkd_wait(job->child, NULL);
		goto fail;
	}
	job->session = session;
	job->target = pid;
	job->birth = birth;
	job->next = session->pending;
	session->pending = job;
	session->refs++;
	dispatch_set_context(job->source, job);
	dispatch_source_set_event_handler_f(job->source, on_exit);
	dispatch_source_set_cancel_handler_f(job->source, on_cancel);
	dispatch_resume(job->source);
	return 1;

fail:
	Block_release(job->finished);
	free(job);
	return 0;
}
