#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <mach/mach.h>
#include <poll.h>
#include <servers/bootstrap.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "../util.h"
#include "process.h"

extern char **environ;

#define ERR(f, ...) fprintf(stderr, "panel-process: " f "\n", __VA_ARGS__)

struct target {
	pid_t pid;
	uint64_t birth;
};

static int
inspect(pid_t pid, struct proc_bsdinfo *info)
{
	if (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, info, sizeof(*info)) !=
	    sizeof(*info))
		return errno == ESRCH ? 0 : -1;
	return info->pbi_status != SZOMB && info->pbi_uid == getuid();
}

static uint64_t
birth(const struct proc_bsdinfo *info)
{
	return info->pbi_start_tvsec * UINT64_C(1000000) +
	       info->pbi_start_tvusec;
}

/* Existing PID files use the local, English ps start time. */
static int
start_time(const struct proc_bsdinfo *info, char *out, size_t size)
{
	static const char days[] = "SunMonTueWedThuFriSat";
	static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
	time_t start = (time_t)info->pbi_start_tvsec;
	struct tm tm;
	int n;

	if (!localtime_r(&start, &tm) || (unsigned)tm.tm_wday > 6 ||
	    (unsigned)tm.tm_mon > 11)
		return -1;
	n = snprintf(out, size, "%.3s %.3s %d %02d:%02d:%02d %d",
	             days + tm.tm_wday * 3, months + tm.tm_mon * 3, tm.tm_mday,
	             tm.tm_hour, tm.tm_min, tm.tm_sec, tm.tm_year + 1900);
	return n > 0 && (size_t)n < size ? 0 : -1;
}

static int
recorded_target(const char *path, struct target *target)
{
	struct proc_bsdinfo info;
	char line[256], start[64], *end;
	long pid;
	FILE *file;
	size_t length;
	int failed, result;

	file = fopen(path, "r");
	if (!file)
		return errno == ENOENT ? 0 : -1;
	length = fread(line, 1, sizeof(line), file);
	failed = ferror(file);
	if (fclose(file) || failed)
		return -1;
	if (!length || length == sizeof(line) || memchr(line, 0, length))
		return 0;
	if (line[length - 1] == '\n')
		length--;
	line[length] = 0;
	errno = 0;
	pid = strtol(line, &end, 10);
	if (errno || pid <= 1 || pid > INT_MAX || *line < '0' || *line > '9' ||
	    *end != ' ' || !end[1] || strchr(end + 1, '\n') ||
	    strlen(end + 1) >= sizeof(start))
		return 0;
	result = inspect((pid_t)pid, &info);
	if (result <= 0)
		return result;
	if (start_time(&info, start, sizeof(start)) < 0)
		return -1;
	if (strcmp(start, end + 1))
		return 0;
	target->pid = (pid_t)pid;
	target->birth = birth(&info);
	return 1;
}

static int
alive(const struct target *target)
{
	struct proc_bsdinfo info;
	int result = inspect(target->pid, &info);

	return result == 1 ? birth(&info) == target->birth : result;
}

static int
stop_one(const struct target *target, int drain_ms, int grace_ms)
{
	static const int signals[] = { SIGTERM, SIGKILL };
	pid_t pid = target->pid;
	int wait_ms =
		drain_ms > 0 ? drain_ms : (grace_ms > 0 ? grace_ms : 1000);
	int i, result;

	for (i = 0; i < (drain_ms > 0 ? 1 : 2); i++) {
		result = alive(target);
		if (result <= 0)
			return result;
		if (kill(-pid, signals[i]) < 0 && kill(pid, signals[i]) < 0 &&
		    errno != ESRCH) {
			ERR("cannot signal %d: %s", pid, strerror(errno));
			return -1;
		}
		if (mkd_exit_wait(pid, wait_ms) < 0)
			return -1;
	}
	if (!alive(target))
		return 0;
	ERR("%d did not stop", pid);
	return -1;
}

int
mkd_panel_alive(const char *path)
{
	struct target target;

	return recorded_target(path, &target);
}

pid_t
mkd_panel_pid(const char *path)
{
	struct target target;

	return recorded_target(path, &target) == 1 ? target.pid : 0;
}

int
mkd_panel_stop_grace(const char *path, int drain_ms, int grace_ms)
{
	struct target target;
	int result = recorded_target(path, &target);

	if (result < 0 ||
	    (result && stop_one(&target, drain_ms, grace_ms) < 0)) {
		ERR("retaining PID record %s", path);
		return -1;
	}
	if (unlink(path) < 0 && errno != ENOENT) {
		ERR("cannot remove %s", path);
		return -1;
	}
	return 0;
}

int
mkd_panel_stop(const char *path, int drain_ms)
{
	return mkd_panel_stop_grace(path, drain_ms, 1000);
}

int
mkd_mach_service_alive(const char *name)
{
	mach_port_t port = MACH_PORT_NULL;

	if (!name || !*name || bootstrap_look_up(bootstrap_port, name, &port))
		return 0;
	if (port != MACH_PORT_NULL)
		mach_port_deallocate(mach_task_self(), port);
	return 1;
}

static int
has_arg(pid_t pid, const char *want)
{
	int mib[] = { CTL_KERN, KERN_PROCARGS2, pid };
	int argc, found = 0;
	size_t length = 0;
	char *data, *p, *end;

	if (sysctl(mib, 3, NULL, &length, NULL, 0) || length <= sizeof(argc))
		return 0;
	data = malloc(length);
	if (!data)
		return 0;
	if (sysctl(mib, 3, data, &length, NULL, 0) || length <= sizeof(argc))
		goto done;
	memcpy(&argc, data, sizeof(argc));
	end = data + length;
	/* Skip the executable path and padding. Never match the environment.
	 */
	p = memchr(data + sizeof(argc), 0, length - sizeof(argc));
	if (!p)
		goto done;
	while (p < end && !*p)
		p++;
	while (argc > 0 && p < end) {
		char *next = memchr(p, 0, end - p);

		if (!next)
			break;
		if (!strcmp(p, want)) {
			found = 1;
			break;
		}
		p = next + 1;
		argc--;
	}
done:
	free(data);
	return found;
}

static int
named_process(pid_t pid, const char *name, struct proc_bsdinfo *info)
{
	char path[PROC_PIDPATHINFO_MAXSIZE];
	const char *base;

	if (pid <= 1 || inspect(pid, info) != 1 ||
	    proc_pidpath(pid, path, sizeof(path)) <= 0)
		return 0;
	base = strrchr(path, '/');
	return !strcmp(base ? base + 1 : path, name) &&
	       strncmp(path, "/tmp/", 5) &&
	       strncmp(path, "/private/tmp/", 13) && !strstr(path, "/T/mkd-");
}

int
mkd_panel_stop_matching(const char *exe, const char *arg, int drain_ms)
{
	pid_t self = getpid(), *pids;
	struct target *targets;
	int i, j, capacity, count, used = 0, result = 0;

	if (!exe || !*exe)
		return 0;
	count = proc_listpids(PROC_UID_ONLY, getuid(), NULL, 0);
	if (count <= 0 || count > INT_MAX - 64 * (int)sizeof(*pids))
		return -1;
	capacity = count / sizeof(*pids) + 64;
	pids = calloc(capacity, sizeof(*pids));
	targets = calloc(capacity, sizeof(*targets));
	if (!pids || !targets) {
		free(pids);
		free(targets);
		return -1;
	}
	count = proc_listpids(PROC_UID_ONLY, getuid(), pids,
	                      capacity * sizeof(*pids)) /
	        (int)sizeof(*pids);
	if (count <= 0)
		result = -1;
	for (i = 0; i < count && i < capacity; i++) {
		pid_t pid = pids[i];
		struct proc_bsdinfo info, parent;

		if (pid == self || !named_process(pid, exe, &info) ||
		    (arg && !has_arg(pid, arg)))
			continue;
		if (named_process(info.pbi_ppid, "panel-session", &parent)) {
			pid = info.pbi_ppid;
			info = parent;
		}
		for (j = 0; j < used && targets[j].pid != pid; j++)
			;
		if (j == used && pid != self)
			targets[used++] =
				(struct target){ .pid = pid,
				                 .birth = birth(&info) };
	}
	free(pids);
	for (i = 0; i < used; i++)
		if (stop_one(&targets[i], drain_ms, 1000) < 0)
			result = -1;
	free(targets);
	return result;
}

static char **
child_environment(void)
{
	static const char ready[] = "MKD_PANEL_READY_FD=";
	size_t i, n = 0;
	char **env;

	while (environ[n])
		n++;
	env = calloc(n + 2, sizeof(*env));
	if (!env)
		return NULL;
	env[0] = "MKD_PANEL_READY_FD=3";
	n = 1;
	for (i = 0; environ[i]; i++)
		if (strncmp(environ[i], ready, sizeof(ready) - 1))
			env[n++] = environ[i];
	return env;
}

static pid_t
launch(char *const argv[], const char *log, int ready)
{
	posix_spawn_file_actions_t actions;
	posix_spawnattr_t attr;
	char **env = child_environment();
	pid_t pid = -1;
	int error;

	if (!env)
		return -1;
	error = posix_spawn_file_actions_init(&actions);
	if (error)
		goto done;
	error = posix_spawnattr_init(&attr);
	if (error)
		goto destroy_actions;
	error = posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT |
	                                                POSIX_SPAWN_SETSID);
	if (!error)
		error = posix_spawn_file_actions_adddup2(&actions, ready, 3);
	if (!error)
		error = posix_spawn_file_actions_addopen(
			&actions, 0, "/dev/null", O_RDONLY, 0);
	if (!error)
		error = posix_spawn_file_actions_addopen(
			&actions, 1, log, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (!error)
		error = posix_spawn_file_actions_adddup2(&actions, 1, 2);
	if (!error)
		error = posix_spawnp(&pid, argv[0], &actions, &attr, argv,
		                     env);
	posix_spawnattr_destroy(&attr);
destroy_actions:
	posix_spawn_file_actions_destroy(&actions);
done:
	free(env);
	if (error) {
		errno = error;
		return -1;
	}
	return pid;
}

/* Accept R alone, or optional T/S milestones before R. All stages share one
 * deadline. */
static const char *
await_ready(int fd, int *serving, int timeout_ms)
{
	uint64_t deadline = mkd_now_ms() + (timeout_ms > 0 ? timeout_ms : 0);
	struct pollfd pipe = { fd, POLLIN, 0 };
	int owners = 0, transport = 0, announced = 0;

	for (;;) {
		uint64_t now = mkd_now_ms();
		char message;
		int result;

		if (now >= deadline)
			return "startup timed out";
		result = poll(&pipe, 1, (int)(deadline - now));
		if (result < 0 && errno == EINTR)
			continue;
		if (result < 0)
			return "cannot wait for readiness";
		if (!result)
			return "startup timed out";
		result = (int)read(fd, &message, 1);
		if (result < 0 && errno == EINTR)
			continue;
		if (result != 1)
			return "exited before ready";
		if (message == 'O') {
			if (owners || announced)
				return "invalid readiness acknowledgement";
			if (*serving >= 0 &&
			    (fcntl(*serving, F_SETNOSIGPIPE, 1) < 0 ||
			     mkd_write_all(*serving, "O", 1) < 0))
				return "cannot acknowledge owners";
			owners = 1;
			continue;
		}
		if (message == 'T') {
			if (transport || announced)
				return "invalid readiness acknowledgement";
			if (*serving >= 0 &&
			    (fcntl(*serving, F_SETNOSIGPIPE, 1) < 0 ||
			     mkd_write_all(*serving, "T", 1) < 0))
				return "cannot acknowledge transport";
			transport = 1;
			continue;
		}
		if (message != 'R' && (message != 'S' || announced))
			return "invalid readiness acknowledgement";
		if (*serving >= 0) {
			if (fcntl(*serving, F_SETNOSIGPIPE, 1) < 0 ||
			    mkd_write_all(*serving, "S", 1) < 0)
				return "cannot acknowledge transport";
			close(*serving);
			*serving = -1;
		}
		if (message == 'R')
			return NULL;
		announced = 1;
	}
}

static int
publish_pid(const char *path, pid_t pid)
{
	struct proc_bsdinfo info;
	char start[64], line[96];
	int length;

	if (inspect(pid, &info) != 1 ||
	    start_time(&info, start, sizeof(start)) < 0)
		return -1;
	length = snprintf(line, sizeof(line), "%d %s\n", pid, start);
	if (length < 0 || (size_t)length >= sizeof(line))
		return -1;
	return mkd_write_atomic(path, line, length, 0600);
}

static void
stop_failed_child(pid_t pid, int timeout_ms)
{
	pid_t result;

	do {
		result = waitpid(pid, NULL, WNOHANG);
	} while (result < 0 && errno == EINTR);
	if (result)
		return;
	kill(pid, SIGTERM);
	if (mkd_exit_wait(pid, timeout_ms) != 1 && kill(-pid, SIGKILL) < 0)
		kill(pid, SIGKILL);
	mkd_wait(pid, NULL);
}

pid_t
mkd_panel_spawn(const char *path, const char *log, char *const argv[],
                 int timeout_ms, int serving)
{
	int fd[2], running = mkd_panel_alive(path);
	pid_t pid = -1;
	const char *error;

	if (running) {
		ERR("%s: %s", path,
		    running < 0 ? "cannot inspect process" :
		                  "already running");
		goto done;
	}
	if (pipe(fd) < 0) {
		perror("panel-process: readiness pipe");
		goto done;
	}
	if (fcntl(fd[0], F_SETFD, FD_CLOEXEC) < 0 ||
	    fcntl(fd[1], F_SETFD, FD_CLOEXEC) < 0) {
		perror("panel-process: readiness pipe");
		close(fd[0]);
		close(fd[1]);
		goto done;
	}
	pid = launch(argv, log, fd[1]);
	if (pid < 0)
		ERR("cannot launch %s: %s", argv[0], strerror(errno));
	close(fd[1]);
	if (pid > 0) {
		error = await_ready(fd[0], &serving, timeout_ms);
		if (!error && publish_pid(path, pid) < 0)
			error = "cannot record process";
		if (error) {
			ERR("%s; see %s", error, log);
			stop_failed_child(pid, timeout_ms);
			pid = -1;
		}
	}
	close(fd[0]);
done:
	if (serving >= 0)
		close(serving);
	return pid;
}
