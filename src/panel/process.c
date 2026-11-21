/*
 * Start, check and stop a recorded panel process. mak4_panel_alive returns 1
 * while the recorded process runs, 0 when it does not and -1 on error.
 * mak4_panel_stop sends TERM, and unless drain_ms is positive KILL a second
 * later; it removes the record once the process is gone and returns 0, or -1
 * keeping the record. mak4_panel_spawn launches argv in its own log, waits up
 * to timeout_ms for readiness on descriptor 3, forwarding one transport
 * acknowledgement to serving (closed on return; -1 for none), records it and
 * returns its PID, or -1 leaving no child or record.
 */
#include <sys/proc.h>
#include <sys/types.h>
#include <sys/wait.h>

#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <xlocale.h>

#include "exit-wait.h"
#include "process.h"

extern char **environ;

/* 1 with the start time in out, 0 when pid is gone or not ours, -1 on error. */
static int
identity(pid_t pid, char *out, size_t size)
{
	struct proc_bsdinfo info;
	time_t start;
	char *r, *w;

	if (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) !=
	    sizeof(info)) {
		if (errno == ESRCH)
			return 0;
		fprintf(stderr, "panel-process: cannot inspect %d: %s\n",
		    (int)pid, strerror(errno));
		return -1;
	}
	if (info.pbi_status == SZOMB || info.pbi_uid != getuid())
		return 0;
	start = (time_t)info.pbi_start_tvsec;
	if (!strftime_l(out, size, "%a %b %e %H:%M:%S %Y", localtime(&start),
	    LC_C_LOCALE))
		return -1;
	for (r = w = out; *r; r++)
		if (*r != ' ' || w == out || w[-1] != ' ')
			*w++ = *r;
	*w = '\0';
	return 1;
}

/* 1 with pid and start, 0 when absent or malformed, -1 on error. */
static int
record(const char *path, pid_t *pid, char *start, size_t size)
{
	char line[256], *end;
	long n;
	FILE *f;
	size_t len;

	if (!(f = fopen(path, "r"))) {
		if (errno == ENOENT)
			return 0;
		fprintf(stderr, "panel-process: cannot read %s\n", path);
		return -1;
	}
	len = fread(line, 1, sizeof(line) - 1, f);
	fclose(f);
	line[len] = '\0';
	if (len && line[len - 1] == '\n')
		line[--len] = '\0';
	errno = 0;
	n = strtol(line, &end, 10);
	if (end == line || *line < '0' || *line > '9' || *end != ' ' ||
	    !end[1] || strchr(end + 1, '\n') || errno || n < 1 ||
	    n > 2147483647 || strlen(end + 1) >= size)
		return 0;
	*pid = (pid_t)n;
	strcpy(start, end + 1);
	return 1;
}

static int
running(pid_t pid, const char *start)
{
	char now[64];
	int r;

	if ((r = identity(pid, now, sizeof(now))) <= 0)
		return r;
	return !strcmp(now, start);
}

int
mak4_panel_alive(const char *path)
{
	char start[256];
	pid_t pid;
	int r;

	if ((r = record(path, &pid, start, sizeof(start))) <= 0)
		return r;
	return running(pid, start);
}

int
mak4_panel_stop(const char *path, int drain_ms)
{
	static const int sigs[] = {SIGTERM, SIGKILL};
	char start[256];
	pid_t pid;
	int i, r;

	if ((r = record(path, &pid, start, sizeof(start))) < 0)
		return -1;
	for (i = 0; r && i < (drain_ms > 0 ? 1 : 2); i++) {
		if ((r = running(pid, start)) <= 0)
			break;
		/* A supervised child leads its process group (session.c). */
		if (kill(-pid, sigs[i]) < 0 && kill(pid, sigs[i]) < 0 &&
		    errno != ESRCH) {
			fprintf(stderr, "panel-process: cannot signal %d: %s\n",
			    (int)pid, strerror(errno));
			return -1;
		}
		if (mak4_exit_wait(pid, drain_ms > 0 ? drain_ms : 1000) < 0)
			return -1;
		r = running(pid, start);
	}
	if (r) {
		fprintf(stderr, "panel-process: %d did not stop; "
		    "retaining its PID record\n", (int)pid);
		return -1;
	}
	if (unlink(path) < 0 && errno != ENOENT) {
		fprintf(stderr, "panel-process: cannot remove %s\n", path);
		return -1;
	}
	return 0;
}

static long long
now_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int
acknowledge(int *serving)
{
	ssize_t n;

	if (*serving < 0)
		return 0;
	while ((n = write(*serving, "S", 1)) < 0 && errno == EINTR)
		;
	close(*serving);
	*serving = -1;
	return n == 1 ? 0 : -1;
}

static const char *
await(int fd, int timeout_ms, int *serving)
{
	struct pollfd p = {fd, POLLIN, 0};
	long long deadline = now_ms() + timeout_ms, left;
	int acked = 0, n;
	char c;

	for (;;) {
		if ((left = deadline - now_ms()) <= 0)
			return "startup timed out";
		if ((n = poll(&p, 1, (int)left)) < 0 && errno != EINTR)
			return "cannot wait for readiness";
		if (n <= 0)
			continue;
		while ((n = (int)read(fd, &c, 1)) < 0 && errno == EINTR)
			;
		if (n == 1 && c == 'R')
			return acknowledge(serving) ? "cannot acknowledge transport" : NULL;
		if (n != 1 || c != 'S' || acked)
			return "exited before ready";
		acked = 1;
		if (acknowledge(serving))
			return "cannot acknowledge transport";
	}
}

static int
write_record(const char *path, pid_t pid)
{
	char start[64];
	FILE *f;

	if (identity(pid, start, sizeof(start)) != 1 || !(f = fopen(path, "w")))
		return -1;
	fprintf(f, "%d %s\n", (int)pid, start);
	return fclose(f) ? -1 : 0;
}

static void
reap(pid_t pid, int timeout_ms)
{
	if (waitpid(pid, NULL, WNOHANG) != 0)
		return;
	/* The supervisor stops and reaps its host, then exits. */
	kill(pid, SIGTERM);
	if (mak4_exit_wait(pid, timeout_ms) != 1)
		if (kill(-pid, SIGKILL) < 0)
			kill(pid, SIGKILL);
	while (waitpid(pid, NULL, 0) < 0 && errno == EINTR)
		;
}

pid_t
mak4_panel_spawn(const char *path, const char *log, char *const argv[],
    int timeout_ms, int serving)
{
	posix_spawn_file_actions_t actions;
	posix_spawnattr_t attrs;
	char **env;
	const char *err = NULL;
	pid_t pid = -1;
	size_t n, i, j;
	int fd[2];

	if (mak4_panel_alive(path) != 0) {
		fprintf(stderr, "panel-process: %s is already running\n", path);
		if (serving >= 0)
			close(serving);
		return -1;
	}
	if (pipe(fd) < 0 || fcntl(fd[0], F_SETFD, FD_CLOEXEC) < 0 ||
	    fcntl(fd[1], F_SETFD, FD_CLOEXEC) < 0) {
		perror("panel-process: readiness pipe");
		if (serving >= 0)
			close(serving);
		return -1;
	}
	for (n = 0; environ[n]; n++)
		;
	if (!(env = calloc(n + 2, sizeof(*env)))) {
		perror("panel-process");
		return -1;
	}
	env[0] = "MAK4_PANEL_READY_FD=3";
	for (i = 0, j = 1; i < n; i++)
		if (strncmp(environ[i], "MAK4_PANEL_READY_FD=", 20) &&
		    strncmp(environ[i], "MAK4_PANEL_SERVING_FD=", 22))
			env[j++] = environ[i];
	posix_spawn_file_actions_init(&actions);
	posix_spawn_file_actions_adddup2(&actions, fd[1], 3);
	posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
	posix_spawn_file_actions_addopen(&actions, 1, log,
	    O_WRONLY | O_CREAT | O_TRUNC, 0600);
	posix_spawn_file_actions_adddup2(&actions, 1, 2);
	posix_spawnattr_init(&attrs);
	/* Darwin closes every descriptor not named in the spawn actions. */
	posix_spawnattr_setflags(&attrs, POSIX_SPAWN_CLOEXEC_DEFAULT);
	if ((errno = posix_spawnp(&pid, argv[0], &actions, &attrs, argv,
	    env))) {
		fprintf(stderr, "panel-process: cannot launch %s: %s\n",
		    argv[0], strerror(errno));
		pid = -1;
	}
	posix_spawn_file_actions_destroy(&actions);
	posix_spawnattr_destroy(&attrs);
	free(env);
	close(fd[1]);
	if (pid > 0 && (err = await(fd[0], timeout_ms, &serving)) == NULL &&
	    write_record(path, pid) < 0)
		err = "cannot record process";
	close(fd[0]);
	if (serving >= 0)
		close(serving);
	if (pid > 0 && err) {
		fprintf(stderr, "panel-process: %s; see %s\n", err, log);
		reap(pid, timeout_ms);
		pid = -1;
	}
	return pid;
}
