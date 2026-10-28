#include <errno.h>
#include <limits.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <syslog.h>
#include <unistd.h>

#include "reclaim.h"

int
main(int argc, char **argv)
{
	uint64_t values[10] = {0};
	char *end;
	pid_t child;
	unsigned i;
	int result;
	mach_port_t offered = MACH_PORT_NULL;

	if ((argc != 8 && argc != 9 && argc != 12) ||
	    (strcmp(argv[1], "--detach") &&
	    strcmp(argv[1], "--foreground")))
		return 2;
	for (i = 0; i < (unsigned)argc - 2; i++) {
		if (*argv[i + 2] < '0' || *argv[i + 2] > '9')
			return 2;
		errno = 0;
		values[i] = strtoull(argv[i + 2], &end, 10);
		if (errno || *end || (i < 6 && !values[i]))
			return 2;
	}
	if (values[0] > INT_MAX || values[2] > UINT64_MAX - values[3] ||
	    values[4] > UINT64_MAX - values[5])
		return 2;
	if (values[6] > UINT32_MAX ||
	    (values[7] && (!values[8] || !values[9])) ||
	    (!values[7] && (values[8] || values[9])) ||
	    values[8] > UINT64_MAX - values[9])
		return 2;
	offered = (mach_port_t)values[6];
	if (!strcmp(argv[1], "--detach")) {
		child = fork();
		if (child < 0)
			return 1;
		if (child)
			return 0;
		if (setsid() < 0)
			return 1;
	}
	result = mak4_inject_reclaim((pid_t)values[0], values[1], values[2],
	    values[3], values[4], values[5], offered, values[7], values[8],
	    values[9]);
	if (result)
		syslog(LOG_ERR, "mak4-reclaim: pid %d "
		    "resource reclamation failed",
		    (int)values[0]);
	return result;
}
