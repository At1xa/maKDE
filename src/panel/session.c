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

static volatile sig_atomic_t stopping;
static pid_t host;
#define IF(c, a) ((c) ? (void)(a) : (void)0)
#define RET(c, v) \
        if (c)    \
        return (v)
#define FN(r, n, a, ...)    \
        r n a               \
        {                   \
                __VA_ARGS__ \
        }
#define MONO(t) (clock_gettime(CLOCK_MONOTONIC, &(t)) ? time(0) : (t).tv_sec)

FN(static void, stop, (int sig),
   IF((stopping = 1, host > 0), kill(host, sig));)
int
main(int argc, char **argv)
{
	struct sigaction sa = { 0 };
	struct timespec ts;
	sigset_t blk, old;
	char p[PATH_MAX], m4[PATH_MAX + 8] = "", *end;
	const char *mod = 0, *v;
	time_t st;
	long ssec = 10, n;
	size_t i;
	int stw;
	if (argc > 1 && !strcmp(argv[1], "--guard"))
		mod = "panel", argv++, argc--;
	else if (argc > 1 && !strncmp(argv[1], "--guard=", 8)) {
		mod = argv[1] + 8, argv++, argc--;
		for (i = 0; i < 63 && mod[i] && mod[i] != '/' &&
		            (unsigned char)mod[i] > ' ';
		     i++)
			;
		RET(mod[i] || !i || *mod == '-' || !strcmp(mod, ".") ||
		            !strcmp(mod, ".."),
		    (fputs("panel session: invalid guard module\n", stderr),
		     2));
	}
	RET(argc < 2, 2);
	RET(signal(SIGHUP, SIG_IGN) == SIG_ERR,
	    (perror("panel session signal"), 1));
	RET(getsid(0) != getpid() && setsid() < 0,
	    (fprintf(stderr, "panel session: %s\n", strerror(errno)), 1));
	sigemptyset(&blk), sigaddset(&blk, SIGTERM), sigaddset(&blk, SIGINT);
	sa.sa_handler = stop, sigprocmask(SIG_BLOCK, &blk, &old);
	sigaction(SIGTERM, &sa, 0), sigaction(SIGINT, &sa, 0);
	RET((st = MONO(ts), host = fork()) < 0,
	    (perror("panel session fork"), 1));
	if (!host)
		signal(SIGTERM, SIG_DFL), signal(SIGINT, SIG_DFL),
			sigprocmask(SIG_SETMASK, &old, 0),
			execvp(argv[1], argv + 1),
			fprintf(stderr, "panel session exec: %s\n",
			        strerror(errno)),
			_exit(127);
	sigprocmask(SIG_SETMASK, &old, 0);
	while (waitpid(host, &stw, 0) < 0)
		RET(errno != EINTR, 1);
	IF((v = getenv("MAK4_PANEL_STARTUP")) && *v &&
	           (errno = 0, n = strtol(v, &end, 10),
	            !errno && end != v && !*end && n >= 0),
	   ssec = n);
	if (mod && !stopping && MONO(ts) - st >= ssec) {
		const char *opt = !strcmp(mod, "panel")    ? "-p" :
		                  !strcmp(mod, "menu-bar") ? "-m" :
		                                             mod;
		const char *verb = opt != mod ? "0" : "off";
		int sg = WIFSIGNALED(stw);
		fprintf(stderr,
		        "panel host ended unexpectedly (%s %d); restoring the "
		        "native menu bar and Dock\n",
		        sg ? "signal" : "status",
		        sg ? WTERMSIG(stw) : WEXITSTATUS(stw));
		if ((v = getenv("MAK4_PANEL_RESTORE")) && *v)
			snprintf(m4, sizeof(m4), "%s", v);
		else if (realpath(argv[1], p))
			snprintf(m4, sizeof(m4), "%s/mak4", dirname(p));
		if (m4[0] && !fork())
			setsid(), IF(fork(), _exit(0)),
				execl(m4, m4, opt, verb, (char *)0),
				_exit(127);
	}
	return WIFSIGNALED(stw) ? 128 + WTERMSIG(stw) : WEXITSTATUS(stw);
}
