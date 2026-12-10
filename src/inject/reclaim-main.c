#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>
#include "api.h"
int
main(int ac, char **av)
{
	uint64_t v[10] = { 0 };
	char *e;
	pid_t ch;
	unsigned i;
	int r, det;
	if ((ac != 8 && ac != 9 && ac != 12) ||
	    ((det = !strcmp(av[1], "--detach")),
	     !det && strcmp(av[1], "--foreground")))
		return 2;
	for (i = 0; i < (unsigned)ac - 2; i++) {
		if (*av[i + 2] < '0' || *av[i + 2] > '9')
			return 2;
		if (errno = 0, v[i] = strtoull(av[i + 2], &e, 10),
		    errno || *e || (i < 6 && !v[i]))
			return 2;
	}
	if (v[0] > INT_MAX || v[2] > UINT64_MAX - v[3] ||
	    v[4] > UINT64_MAX - v[5] || v[6] > UINT32_MAX ||
	    (v[7] ? !v[8] || !v[9] : v[8] || v[9]) || v[8] > UINT64_MAX - v[9])
		return 2;
	if (det && ((ch = fork()) < 0 || (!ch && setsid() < 0)))
		return 1;
	if (det && ch)
		return 0;
	r = mak4_inject_reclaim((pid_t)v[0], v[1], v[2], v[3], v[4], v[5],
	                        (uint32_t)v[6], v[7], v[8], v[9]);
	if (r)
		syslog(LOG_ERR, "mak4-reclaim: pid %d failed", (int)v[0]);
	return r;
}
