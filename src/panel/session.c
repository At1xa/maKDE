/*
 * The supervisor of a panel process, recorded as its PID. With --guard or
 * --guard=MODULE (the host only) it also restores the desktop. It keeps the
 * host out of the starting shell's session and guarantees the desktop is never
 * left with neither the panel nor the native menu bar and Dock: a host that
 * ends without being stopped (killed, crashed, taken down with whatever
 * started it) has mak4 put the native menu bar and Dock back. A stop
 * (SIGTERM, as panel off and reload send) reaches the host and restores
 * nothing here; panel off does that itself. A host that fails while starting
 * is left to the panel on that started it, which stops this supervisor:
 * it ends once the host it stopped has been reaped.
 */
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

#define STARTUP 10 /* seconds */

/* Seconds a host may take to start; tests shorten it. */
static long
startup(void)
{
	const char *value = getenv("MAK4_PANEL_STARTUP");

	return value && *value ? strtol(value, NULL, 10) : STARTUP;
}

static int
valid_module(const char *name)
{
	size_t i;

	if (!name || !*name || *name == '-' || !strcmp(name, ".") ||
	    !strcmp(name, ".."))
		return 0;
	for (i = 0; name[i]; i++)
		if (name[i] == '/' || (unsigned char)name[i] <= ' ' || i >= 63)
			return 0;
	return 1;
}

static volatile sig_atomic_t stopping;
static pid_t host;

static void
stop(int signal)
{
	stopping = 1;
	if (host > 0)
		kill(host, signal);
}

/* mak4 MODULE off, detached, after this supervisor is gone. */
static void
restore(const char *program, const char *guard_module)
{
	char path[PATH_MAX], mak4[PATH_MAX + 8];
	const char *chosen = getenv("MAK4_PANEL_RESTORE");
	pid_t pid;

	/* A test names its own restore program. */
	if (chosen && *chosen)
		snprintf(mak4, sizeof(mak4), "%s", chosen);
	else if (!realpath(program, path))
		return;
	else
		snprintf(mak4, sizeof(mak4), "%s/mak4", dirname(path));
	if ((pid = fork()) != 0)
		return;
	setsid();
	if (fork() != 0)
		_exit(0);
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
		guard_module = "panel";
		argv++;
		argc--;
	} else if (argc > 1 && !strncmp(argv[1], "--guard=", 8)) {
		guard_module = argv[1] + 8;
		if (!valid_module(guard_module)) {
			fputs("panel session: invalid guard module\n", stderr);
			return 2;
		}
		argv++;
		argc--;
	}
	if (argc < 2)
		return 2;
	if (signal(SIGHUP, SIG_IGN) == SIG_ERR) {
		perror("panel session signal");
		return 1;
	}
	if (setsid() < 0) {
		fprintf(stderr, "panel session: %s\n", strerror(errno));
		return 1;
	}
	/* A stop before the host exists is held until it can reach it. */
	sigemptyset(&block);
	sigaddset(&block, SIGTERM);
	sigaddset(&block, SIGINT);
	sigprocmask(SIG_BLOCK, &block, &old);
	action.sa_handler = stop;
	sigaction(SIGTERM, &action, NULL);
	sigaction(SIGINT, &action, NULL);
	started = time(NULL);
	if ((host = fork()) < 0) {
		perror("panel session fork");
		return 1;
	}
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
		if (errno != EINTR)
			return 1;
	if (guard_module && !stopping && time(NULL) - started >= startup()) {
		fprintf(stderr, "panel host ended unexpectedly (%s %d); "
		    "restoring the native menu bar and Dock\n",
		    WIFSIGNALED(status) ? "signal" : "status",
		    WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status));
		restore(argv[1], guard_module);
	}
	if (WIFSIGNALED(status))
		return 128 + WTERMSIG(status);
	return WEXITSTATUS(status);
}
