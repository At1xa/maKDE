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

static volatile sig_atomic_t stopping, host;

static void
stop(int sig)
{
	int saved = errno;

	stopping = 1;
	if (host > 0)
		kill(host, sig);
	errno = saved;
}

static time_t
now(void)
{
	struct timespec ts;

	return clock_gettime(CLOCK_MONOTONIC, &ts) ? time(NULL) : ts.tv_sec;
}

static long
startup_seconds(void)
{
	const char *value = getenv("MKD_PANEL_STARTUP");
	char *end;
	long seconds;

	if (!value || !*value)
		return 10;
	errno = 0;
	seconds = strtol(value, &end, 10);
	return errno || *end || seconds < 0 ? 10 : seconds;
}

static int
valid_module(const char *name)
{
	size_t i;

	if (!*name || *name == '-' || !strcmp(name, ".") ||
	    !strcmp(name, ".."))
		return 0;
	for (i = 0; name[i]; i++)
		if (i >= 63 || name[i] == '/' || (unsigned char)name[i] <= ' ')
			return 0;
	return 1;
}

static int
pidfile_published(void)
{
	const char *path = getenv("MKD_PANEL_PIDFILE");
	FILE *f;
	char buf[64], *end;
	long pid;

	if (!path || !*path || !(f = fopen(path, "r")))
		return 0;
	if (!fgets(buf, sizeof(buf), f)) {
		fclose(f);
		return 0;
	}
	fclose(f);
	errno = 0;
	pid = strtol(buf, &end, 10);
	return !errno && end != buf && pid == (long)getpid();
}

static void
restore(const char *module, const char *program)
{
	const char *command = getenv("MKD_PANEL_RESTORE");
	const char *option = module, *verb = "off";
	char path[PATH_MAX], fallback[PATH_MAX + 8];

	if (!strcmp(module, "panel")) {
		option = "-p";
		verb = "0";
	} else if (!strcmp(module, "menu-bar")) {
		option = "-m";
		verb = "0";
	}
	if (!command || !*command) {
		if (!realpath(program, path))
			return;
		snprintf(fallback, sizeof(fallback), "%s/mkd", dirname(path));
		command = fallback;
	}
	/* Restoration must outlive the supervised session. */
	if (fork() != 0)
		return;
	if (setsid() < 0 || fork() != 0)
		_exit(0);
	execl(command, command, option, verb, (char *)NULL);
	_exit(127);
}

static int
supervise(char **command)
{
	struct sigaction action = { 0 };
	sigset_t blocked, old;
	const char *ready;
	int status;

	/* Hold stop requests until the child has a PID and its own handlers.
	 */
	sigemptyset(&blocked);
	sigaddset(&blocked, SIGTERM);
	sigaddset(&blocked, SIGINT);
	action.sa_handler = stop;
	sigemptyset(&action.sa_mask);
	if (sigprocmask(SIG_BLOCK, &blocked, &old) < 0 ||
	    sigaction(SIGTERM, &action, NULL) < 0 ||
	    sigaction(SIGINT, &action, NULL) < 0)
		return -1;
	host = fork();
	if (host < 0)
		return -1;
	if (!host) {
		signal(SIGTERM, SIG_DFL);
		signal(SIGINT, SIG_DFL);
		sigprocmask(SIG_SETMASK, &old, NULL);
		execvp(command[0], command);
		perror("panel session exec");
		_exit(127);
	}
	/* Only the host writes readiness. Its close must reach the launcher.
	 */
	ready = getenv("MKD_PANEL_READY_FD");
	if (ready && !strcmp(ready, "3")) {
		close(3);
		unsetenv("MKD_PANEL_READY_FD");
	}
	sigprocmask(SIG_SETMASK, &old, NULL);
	while (waitpid(host, &status, 0) < 0)
		if (errno != EINTR)
			return -1;
	host = 0;
	return status;
}

int
main(int argc, char **argv)
{
	const char *module = NULL;
	time_t start;
	int status, signaled, code;

	if (argc > 1 && !strcmp(argv[1], "--guard"))
		module = "panel";
	else if (argc > 1 && !strncmp(argv[1], "--guard=", 8))
		module = argv[1] + 8;
	if (module) {
		if (!valid_module(module)) {
			fputs("panel session: invalid guard module\n", stderr);
			return 2;
		}
		argv++;
		argc--;
	}
	if (argc < 2)
		return 2;
	if (signal(SIGHUP, SIG_IGN) == SIG_ERR ||
	    (getsid(0) != getpid() && setsid() < 0)) {
		perror("panel session");
		return 1;
	}
	start = now();
	status = supervise(argv + 1);
	if (status < 0) {
		perror("panel session supervisor");
		return 1;
	}
	signaled = WIFSIGNALED(status);
	code = signaled ? WTERMSIG(status) : WEXITSTATUS(status);
	if (module && !stopping &&
	    ((!getenv("MKD_PANEL_STARTUP") && pidfile_published()) ||
	     now() - start >= startup_seconds())) {
		fprintf(stderr,
		        "panel host ended unexpectedly (%s %d); restoring the "
		        "native menu bar and Dock\n",
		        signaled ? "signal" : "status", code);
		restore(module, argv[1]);
	}
	return signaled ? 128 + code : code;
}
