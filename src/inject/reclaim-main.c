#include <errno.h>
#include <limits.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <syslog.h>
#include <unistd.h>

#include "reclaim.h"

int
main(int argc, char **argv)
{
	uint64_t v[10] = { 0 };
	char *end;
	pid_t child;
	unsigned i;
	int result;

	if ((argc != 8 && argc != 9 && argc != 12) || (strcmp(argv[1], "--detach") && strcmp(argv[1], "--foreground")))
		return 2;
	for (i = 0; i < (unsigned)argc - 2; i++) {
		if (*argv[i + 2] < '0' || *argv[i + 2] > '9')
			return 2;
		errno = 0;
		v[i] = strtoull(argv[i + 2], &end, 10);
		if (errno || *end || (i < 6 && !v[i]))
			return 2;
	}
	if (v[0] > INT_MAX || v[2] > UINT64_MAX - v[3] || v[4] > UINT64_MAX - v[5] ||
	    v[6] > UINT32_MAX || (v[7] && (!v[8] || !v[9])) || (!v[7] && (v[8] || v[9])) || v[8] > UINT64_MAX - v[9])
		return 2;
	if (!strcmp(argv[1], "--detach")) {
		if ((child = fork()) < 0)
			return 1;
		if (child)
			return 0;
		if (setsid() < 0)
			return 1;
	}
	if ((result = mak4_inject_reclaim((pid_t)v[0], v[1], v[2], v[3], v[4], v[5], (mach_port_t)v[6], v[7], v[8], v[9])))
		syslog(LOG_ERR, "mak4-reclaim: pid %d resource reclamation failed", (int)v[0]);
	return result;
}
