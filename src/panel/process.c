#include <sys/proc.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <mach/mach.h>
#include <poll.h>
#include <servers/bootstrap.h>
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

static int identity(pid_t pid, char *out, size_t size) {
	struct proc_bsdinfo info;
	struct tm tm;
	time_t start;
	char *r, *w;
	if (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) != sizeof(info)) {
		if (errno == ESRCH) return 0;
		fprintf(stderr, "panel-process: cannot inspect %d: %s\n", (int)pid, strerror(errno));
		return -1;
	}
	if (info.pbi_status == SZOMB || info.pbi_uid != getuid()) return 0;
	start = (time_t)info.pbi_start_tvsec;
	if (!localtime_r(&start, &tm) || !strftime_l(out, size, "%a %b %e %H:%M:%S %Y", &tm, LC_C_LOCALE)) return -1;
	for (r = w = out; *r; r++) if (*r != ' ' || w == out || w[-1] != ' ') *w++ = *r;
	*w = '\0';
	return 1;
}

static int record(const char *path, pid_t *pid, char *start, size_t size) {
	char line[256], *end;
	long n;
	FILE *f;
	size_t len;
	if (!(f = fopen(path, "r"))) {
		if (errno == ENOENT) return 0;
		fprintf(stderr, "panel-process: cannot read %s\n", path);
		return -1;
	}
	len = fread(line, 1, sizeof(line) - 1, f);
	fclose(f);
	line[len] = '\0';
	if (len && line[len - 1] == '\n') line[--len] = '\0';
	errno = 0;
	n = strtol(line, &end, 10);
	if (end == line || *line < '0' || *line > '9' || *end != ' ' || !end[1] ||
	    strchr(end + 1, '\n') || errno || n < 1 || n > 2147483647 || strlen(end + 1) >= size)
		return 0;
	*pid = (pid_t)n;
	strcpy(start, end + 1);
	return 1;
}

static int running(pid_t pid, const char *start) {
	char now[64];
	int r = identity(pid, now, sizeof(now));
	return r <= 0 ? r : !strcmp(now, start);
}

int mak4_panel_alive(const char *path) {
	char start[256];
	pid_t pid;
	int r = record(path, &pid, start, sizeof(start));
	return r <= 0 ? r : running(pid, start);
}

int mak4_panel_stop(const char *path, int drain_ms) {
	static const int sigs[] = {SIGTERM, SIGKILL};
	char start[256];
	pid_t pid;
	int i, r;
	if ((r = record(path, &pid, start, sizeof(start))) < 0) return -1;
	for (i = 0; r && i < (drain_ms > 0 ? 1 : 2); i++) {
		if ((r = running(pid, start)) <= 0) break;
		if (kill(-pid, sigs[i]) < 0 && kill(pid, sigs[i]) < 0 && errno != ESRCH) {
			fprintf(stderr, "panel-process: cannot signal %d: %s\n", (int)pid, strerror(errno));
			return -1;
		}
		if (mak4_exit_wait(pid, drain_ms > 0 ? drain_ms : 1000) < 0) return -1;
		r = running(pid, start);
	}
	if (r) {
		fprintf(stderr, "panel-process: %d did not stop; retaining its PID record\n", (int)pid);
		return -1;
	}
	if (unlink(path) < 0 && errno != ENOENT) {
		fprintf(stderr, "panel-process: cannot remove %s\n", path);
		return -1;
	}
	return 0;
}

int
mak4_mach_service_alive(const char *name)
{
	mach_port_t port = MACH_PORT_NULL;

	if (!name || !*name)
		return 0;
	if (bootstrap_look_up(bootstrap_port, name, &port) != KERN_SUCCESS)
		return 0;
	if (port != MACH_PORT_NULL)
		mach_port_deallocate(mach_task_self(), port);
	return 1;
}

static const char *
path_base(const char *p)
{
	const char *slash = strrchr(p, '/');
	return slash ? slash + 1 : p;
}

static int
proc_has_arg(pid_t pid, const char *want)
{
	int mib[3] = { CTL_KERN, KERN_PROCARGS2, pid };
	size_t len = 0, pos, end;
	int32_t argc, a;
	char *buf;

	if (sysctl(mib, 3, NULL, &len, NULL, 0) != 0 || len <= sizeof(argc))
		return 0;
	if (!(buf = malloc(len)))
		return 0;
	if (sysctl(mib, 3, buf, &len, NULL, 0) != 0 || len <= sizeof(argc)) {
		free(buf);
		return 0;
	}
	memcpy(&argc, buf, sizeof(argc));
	if (argc <= 0) {
		free(buf);
		return 0;
	}
	pos = sizeof(argc);
	while (pos < len && buf[pos] != '\0')
		pos++;
	while (pos < len && buf[pos] == '\0')
		pos++;
	for (a = 0; a < argc && pos < len; a++) {
		end = pos;
		while (end < len && buf[end] != '\0')
			end++;
		if (end >= len)
			break;
		if (strcmp(buf + pos, want) == 0) {
			free(buf);
			return 1;
		}
		pos = end + 1;
	}
	free(buf);
	return 0;
}

static int
stop_pid(pid_t pid, int drain_ms)
{
	static const int sigs[] = { SIGTERM, SIGKILL };
	char start[64];
	int i, r;

	if ((r = identity(pid, start, sizeof(start))) <= 0)
		return r;
	for (i = 0; r && i < (drain_ms > 0 ? 1 : 2); i++) {
		if ((r = running(pid, start)) <= 0)
			break;
		if (kill(-pid, sigs[i]) < 0 && kill(pid, sigs[i]) < 0 &&
		    errno != ESRCH) {
			fprintf(stderr,
			        "panel-process: cannot signal %d: %s\n",
			        (int)pid, strerror(errno));
			return -1;
		}
		if (mak4_exit_wait(pid, drain_ms > 0 ? drain_ms : 1000) < 0)
			return -1;
		r = running(pid, start);
	}
	if (r) {
		fprintf(stderr, "panel-process: %d did not stop\n", (int)pid);
		return -1;
	}
	return 0;
}

int
mak4_panel_stop_matching(const char *exe_name, const char *arg_match,
                         int drain_ms)
{
	uid_t uid = getuid();
	pid_t self = getpid(), *pids = NULL, *targets = NULL;
	size_t cap;
	int n, count, i, j, ntargets = 0, rc = 0;

	if (!exe_name || !*exe_name)
		return 0;
	if ((n = proc_listallpids(NULL, 0)) <= 0)
		return 0;
	cap = (size_t)n + 64;
	if (!(pids = calloc(cap, sizeof(*pids))))
		return -1;
	count = proc_listallpids(pids, (int)(cap * sizeof(*pids)));
	if (count <= 0) {
		free(pids);
		return 0;
	}
	if ((size_t)count > cap)
		count = (int)cap;
	if (!(targets = calloc((size_t)count, sizeof(*targets)))) {
		free(pids);
		return -1;
	}
	for (i = 0; i < count; i++) {
		struct proc_bsdinfo info;
		char path[PROC_PIDPATHINFO_MAXSIZE];
		pid_t pid = pids[i], target;
		int seen = 0;

		if (pid <= 1 || pid == self)
			continue;
		if (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info,
		                 sizeof(info)) != sizeof(info))
			continue;
		if (info.pbi_status == SZOMB || info.pbi_uid != uid)
			continue;
		if (proc_pidpath(pid, path, sizeof(path)) <= 0)
			continue;
		if (strcmp(path_base(path), exe_name) != 0)
			continue;
		if (strncmp(path, "/tmp/", 5) == 0 ||
		    strncmp(path, "/private/tmp/", 13) == 0 ||
		    strstr(path, "/T/mak4-") != NULL)
			continue;
		if (arg_match && !proc_has_arg(pid, arg_match))
			continue;
		target = pid;
		if (info.pbi_ppid > 1) {
			struct proc_bsdinfo pinfo;
			char ppath[PROC_PIDPATHINFO_MAXSIZE];

			if (proc_pidinfo((pid_t)info.pbi_ppid,
			                 PROC_PIDTBSDINFO, 0, &pinfo,
			                 sizeof(pinfo)) == sizeof(pinfo) &&
			    pinfo.pbi_status != SZOMB &&
			    pinfo.pbi_uid == uid &&
			    proc_pidpath((pid_t)info.pbi_ppid, ppath,
			                 sizeof(ppath)) > 0 &&
			    strcmp(path_base(ppath), "panel-session") == 0)
				target = (pid_t)info.pbi_ppid;
		}
		for (j = 0; j < ntargets; j++) {
			if (targets[j] == target) {
				seen = 1;
				break;
			}
		}
		if (!seen)
			targets[ntargets++] = target;
	}
	for (i = 0; i < ntargets; i++) {
		if (stop_pid(targets[i], drain_ms) < 0)
			rc = -1;
	}
	free(targets);
	free(pids);
	return rc;
}

static long long now_ms(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int acknowledge(int *serving) {
	ssize_t n;
	if (*serving < 0) return 0;
	while ((n = write(*serving, "S", 1)) < 0 && errno == EINTR) ;
	close(*serving);
	*serving = -1;
	return n == 1 ? 0 : -1;
}

static const char *await(int fd, int timeout_ms, int *serving) {
	struct pollfd p = {fd, POLLIN, 0};
	long long deadline = now_ms() + timeout_ms, left;
	int acked = 0, n;
	char c;
	for (;;) {
		if ((left = deadline - now_ms()) <= 0) return "startup timed out";
		if ((n = poll(&p, 1, (int)left)) < 0 && errno != EINTR) return "cannot wait for readiness";
		if (n <= 0) continue;
		while ((n = (int)read(fd, &c, 1)) < 0 && errno == EINTR) ;
		if (n == 1 && c == 'R') return acknowledge(serving) ? "cannot acknowledge transport" : NULL;
		if (n != 1 || c != 'S' || acked) return "exited before ready";
		acked = 1;
		if (acknowledge(serving)) return "cannot acknowledge transport";
	}
}

static int write_record(const char *path, pid_t pid) {
	char start[64];
	FILE *f;
	if (identity(pid, start, sizeof(start)) != 1 || !(f = fopen(path, "w"))) return -1;
	fprintf(f, "%d %s\n", (int)pid, start);
	return fclose(f) ? -1 : 0;
}

static void reap(pid_t pid, int timeout_ms) {
	if (waitpid(pid, NULL, WNOHANG) != 0) return;
	kill(pid, SIGTERM);
	if (mak4_exit_wait(pid, timeout_ms) != 1 && kill(-pid, SIGKILL) < 0) kill(pid, SIGKILL);
	while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) ;
}

pid_t mak4_panel_spawn(const char *path, const char *log, char *const argv[], int timeout_ms, int serving) {
	posix_spawn_file_actions_t actions;
	posix_spawnattr_t attrs;
	char **env = NULL;
	const char *err = NULL;
	pid_t pid = -1;
	size_t n, i, j;
	int fd[2] = {-1, -1};

	if (mak4_panel_alive(path) != 0) {
		fprintf(stderr, "panel-process: %s is already running\n", path);
		goto out;
	}
	if (pipe(fd) < 0 || fcntl(fd[0], F_SETFD, FD_CLOEXEC) < 0 || fcntl(fd[1], F_SETFD, FD_CLOEXEC) < 0) {
		perror("panel-process: readiness pipe");
		goto out;
	}
	for (n = 0; environ[n]; n++) ;
	if (!(env = calloc(n + 2, sizeof(*env)))) { perror("panel-process"); goto out; }
	env[0] = "MAK4_PANEL_READY_FD=3";
	for (i = 0, j = 1; i < n; i++)
		if (strncmp(environ[i], "MAK4_PANEL_READY_FD=", 20) && strncmp(environ[i], "MAK4_PANEL_SERVING_FD=", 22))
			env[j++] = environ[i];
	posix_spawn_file_actions_init(&actions);
	posix_spawn_file_actions_adddup2(&actions, fd[1], 3);
	posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
	posix_spawn_file_actions_addopen(&actions, 1, log, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	posix_spawn_file_actions_adddup2(&actions, 1, 2);
	posix_spawnattr_init(&attrs);
	posix_spawnattr_setflags(&attrs, POSIX_SPAWN_CLOEXEC_DEFAULT);
	if ((errno = posix_spawnp(&pid, argv[0], &actions, &attrs, argv, env))) {
		fprintf(stderr, "panel-process: cannot launch %s: %s\n", argv[0], strerror(errno));
		pid = -1;
	}
	posix_spawn_file_actions_destroy(&actions);
	posix_spawnattr_destroy(&attrs);
	free(env);
	close(fd[1]); fd[1] = -1;
	if (pid > 0 && (err = await(fd[0], timeout_ms, &serving)) == NULL && write_record(path, pid) < 0)
		err = "cannot record process";
	if (pid > 0 && err) {
		fprintf(stderr, "panel-process: %s; see %s\n", err, log);
		reap(pid, timeout_ms);
		pid = -1;
	}
out:
	if (fd[0] >= 0) close(fd[0]);
	if (fd[1] >= 0) close(fd[1]);
	if (serving >= 0) close(serving);
	return pid;
}
