#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "api.h"
#define USE()                                                               \
        (fputs("usage: mkd-inject PID DYLIB...\n"                          \
               "       mkd-inject --launch NAME OLDPID DYLIB...\n"         \
               "       mkd-inject --call [--existing] PID DYLIB ENTRY CMD" \
               " [ARG]\n",                                                  \
               stderr),                                                     \
         2)
#define BADPID() (fputs("mkd-inject: invalid target PID\n", stderr), 2)
#define BADDY() \
        (fputs("mkd-inject: dylib must be an absolute path\n", stderr), 2)
#define ERR(s) (fprintf(stderr, "mkd-inject: %s\n", (s)), 1)
static int
check_dylibs(char **ds, int n)
{
	int i;
	for (i = 0; i < n; i++)
		if (!ds[i] || ds[i][0] != '/')
			return BADDY();
	return 0;
}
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
	for (i = 0; i < n; i++) {
		if (mkd_inject_run(pid, ds[i], "", "", "", "",
		                   "mkd_buttons_call", 0, 0, 0, err, 512)) {
			if (strstr(err, "worker exited before completion")) {
				usleep(5000);
				if (!mkd_inject_run(pid, ds[i], "", "", "", "",
				                    "mkd_buttons_call", 0, 0,
				                    0, err, 512))
					continue;
			}
			return ERR(err);
		}
	}
	return 0;
}
int
main(int ac, char **av)
{
	char err[512], rep[4096];
	const char *er = 0, *d, *en, *cm;
	pid_t pid;
	int ex, ix;
	pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
	if (ac < 3)
		return USE();
	if (!strcmp(av[1], "--launch")) {
		if (ac < 5)
			return USE();
		if (check_dylibs(av + 4, ac - 4))
			return 2;
		pid = mkd_launch_wait(av[2], (pid_t)atoi(av[3]), 10000, &er);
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
		if (*d != '/')
			return BADDY();
		if (mkd_inject_run(pid, d, cm, ac - ix == 5 ? av[ix + 4] : "",
		                   "", "", en, ex, rep, 4096, err, 512))
			return ERR(err);
		return rep[0] ? fputs(rep, stdout), 0 : 0;
	}
	if (parse_pid(av[1], &pid))
		return BADPID();
	if (check_dylibs(av + 2, ac - 2))
		return 2;
	return load_all(pid, av + 2, ac - 2);
}
