#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "api.h"
#define USE()                                                               \
        (fputs("usage: mak4-inject PID DYLIB...\n"                          \
               "       mak4-inject --launch NAME OLDPID DYLIB...\n"         \
               "       mak4-inject --call [--existing] PID DYLIB ENTRY CMD" \
               " [ARG]\n",                                                  \
               stderr),                                                     \
         2)
#define BADPID() (fputs("mak4-inject: invalid target PID\n", stderr), 2)
#define ERR(s) (fprintf(stderr, "mak4-inject: %s\n", (s)), 1)
static int
parse_pid(const char *s, pid_t *out)
{
	char *e = 0;
	long p;
	if (!s || *s < '0' || *s > '9')
		return -1;
	p = strtol(s, &e, 10);
	if (*e || p <= 0 || p > INT32_MAX || p == getpid())
		return -1;
	*out = (pid_t)p;
	return 0;
}
static int
load_all(pid_t pid, char **ds, int n)
{
	char err[512];
	int i;
	for (i = 0; i < n; i++)
		if (mak4_inject_run(pid, ds[i], "", "", "", "",
		                    "mak4_buttons_call", 0, 0, 0, err, 512))
			return ERR(err);
	return 0;
}
int
main(int ac, char **av)
{
	char err[512], rep[4096];
	const char *er = 0, *d, *en, *cm;
	pid_t pid;
	int ex, ix;
	if (ac < 3)
		return USE();
	if (!strcmp(av[1], "--launch")) {
		if (ac < 5)
			return USE();
		pid = mak4_launch_wait(av[2], (pid_t)atoi(av[3]), 10000, &er);
		if (pid < 0)
			return ERR(er);
		return load_all(pid, av + 4, ac - 4) ?
		               1 :
		               (printf("%d\n", pid), 0);
	}
	if (!strcmp(av[1], "--call")) {
		ex = ac > 2 && !strcmp(av[2], "--existing");
		ix = 2 + ex;
		if (ac - ix < 4 || ac - ix > 5)
			return USE();
		if (parse_pid(av[ix], &pid))
			return BADPID();
		d = av[ix + 1];
		en = av[ix + 2];
		cm = av[ix + 3];
		if (!*d || !*en || !*cm)
			return USE();
		if (mak4_inject_run(pid, d, cm, ac - ix == 5 ? av[ix + 4] : "",
		                    "", "", en, ex, rep, 4096, err, 512))
			return ERR(err);
		return rep[0] ? fputs(rep, stdout), 0 : 0;
	}
	return parse_pid(av[1], &pid) ? BADPID() :
	                                load_all(pid, av + 2, ac - 2);
}
