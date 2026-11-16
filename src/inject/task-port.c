#include <limits.h>
#include <mach/mach.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../util.h"
#include "task-port.h"
kern_return_t
mkd_task_for_pid_at(const char *sp, pid_t pid, task_t *out)
{
	struct mkd_task_req rq = { MKD_ROOT_TASK_MAGIC, (int32_t)pid };
	struct mkd_task_rep rp;
	int s = -1;
	if (pid <= 0 || !out)
		return KERN_INVALID_ARGUMENT;
	if (pid == getpid() || !geteuid() || (s = mkd_unix_connect(sp, 2)) < 0)
		goto direct;
	if (mkd_write_all(s, &rq, sizeof(rq)) < 0 ||
	    mkd_read_all(s, &rp, sizeof(rp)) < 0)
		goto direct;
	if (close(s), s = -1, rp.kr == KERN_NOT_SUPPORTED)
		goto direct;
	if (rp.kr)
		return (kern_return_t)rp.kr;
	return MACH_PORT_VALID(rp.port) ? (*out = (task_t)rp.port, 0) :
	                                  KERN_FAILURE;
direct:
	return s >= 0 ? close(s) : 0, task_for_pid(mach_task_self(), pid, out);
}
kern_return_t
mkd_task_for_pid(pid_t pid, task_t *out)
{
	char sp[PATH_MAX];
	if (pid <= 0 || !out)
		return KERN_INVALID_ARGUMENT;
	if (pid == getpid() || !geteuid())
		return task_for_pid(mach_task_self(), pid, out);
	return mkd_task_for_pid_at(mkd_root_socket(sp, sizeof(sp)) ? 0 : sp,
	                           pid, out);
}
