/* Supervisor of a panel process; --guard[=MODULE] restores desktop on crash. */
#include <errno.h>
#include <libgen.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define STARTUP 10

static volatile sig_atomic_t stopping;
static pid_t host;

static long
startup(void)
{
	const char *v = getenv("MAK4_PANEL_STARTUP");
	char *end;
	long n;

	if (!v || !*v) return STARTUP;
	errno = 0;
	n = strtol(v, &end, 10);
	return (!errno && end != v && !*end && n >= 0) ? n : STARTUP;
}

static time_t
monotonic_sec(void)
{
	struct timespec ts;
	return clock_gettime(CLOCK_MONOTONIC, &ts) == 0 ? ts.tv_sec : time(NULL);
}

static int
valid_module(const char *name)
{
	size_t i;
	if (!name || !*name || *name == '-' || !strcmp(name, ".") || !strcmp(name, ".."))
		return 0;
	for (i = 0; name[i]; i++)
		if (name[i] == '/' || (unsigned char)name[i] <= ' ' || i >= 63)
			return 0;
	return 1;
}

static void
stop(int signal)
{
	stopping = 1;
	if (host > 0) kill(host, signal);
}

static void
restore(const char *program, const char *guard_module)
{
	char path[PATH_MAX], mak4[PATH_MAX + 8];
	const char *chosen = getenv("MAK4_PANEL_RESTORE");
	pid_t pid;

	if (chosen && *chosen) snprintf(mak4, sizeof(mak4), "%s", chosen);
	else if (!realpath(program, path)) return;
	else snprintf(mak4, sizeof(mak4), "%s/mak4", dirname(path));
	if ((pid = fork()) != 0) return;
	setsid();
	if (fork() != 0) _exit(0);
	execl(mak4, mak4, guard_module, "off", (char *)NULL);
	_exit(127);
}

int
main(int argc, char **argv)
{
	struct sigaction action = {0};
	sigset_t block, old;
	time_t started;
	int status;
	const char *guard_module = NULL;

	if (argc > 1 && !strcmp(argv[1], "--guard")) {
		guard_module = "panel"; argv++; argc--;
	} else if (argc > 1 && !strncmp(argv[1], "--guard=", 8)) {
		guard_module = argv[1] + 8;
		if (!valid_module(guard_module)) {
			fputs("panel session: invalid guard module\n", stderr);
			return 2;
		}
		argv++; argc--;
	}
	if (argc < 2) return 2;
	if (signal(SIGHUP, SIG_IGN) == SIG_ERR) { perror("panel session signal"); return 1; }
	if (setsid() < 0) { fprintf(stderr, "panel session: %s\n", strerror(errno)); return 1; }
	sigemptyset(&block);
	sigaddset(&block, SIGTERM);
	sigaddset(&block, SIGINT);
	sigprocmask(SIG_BLOCK, &block, &old);
	action.sa_handler = stop;
	sigaction(SIGTERM, &action, NULL);
	sigaction(SIGINT, &action, NULL);
	started = monotonic_sec();
	if ((host = fork()) < 0) { perror("panel session fork"); return 1; }
	if (host == 0) {
		signal(SIGTERM, SIG_DFL);
		signal(SIGINT, SIG_DFL);
		sigprocmask(SIG_SETMASK, &old, NULL);
		execvp(argv[1], argv + 1);
		fprintf(stderr, "panel session exec: %s\n", strerror(errno));
		_exit(127);
	}
	sigprocmask(SIG_SETMASK, &old, NULL);
	while (waitpid(host, &status, 0) < 0)
		if (errno != EINTR) return 1;
	if (guard_module && !stopping && monotonic_sec() - started >= startup()) {
		fprintf(stderr, "panel host ended unexpectedly (%s %d); "
		    "restoring the native menu bar and Dock\n",
		    WIFSIGNALED(status) ? "signal" : "status",
		    WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status));
		restore(argv[1], guard_module);
	}
	return WIFSIGNALED(status) ? 128 + WTERMSIG(status) : WEXITSTATUS(status);
}
