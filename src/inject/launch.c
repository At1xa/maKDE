/*
 * Catches a launching process for a native load, in place of stopping it in a
 * debugger. The process table is polled each millisecond for the new process;
 * then dyld's all_image_infos is read until libSystemInitialized is set, which
 * libSystem's initializer does before the ObjC runtime and the main program
 * run their code.
 */
#include <libproc.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach-o/dyld_images.h>
#include <stddef.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "launch.h"

static long
milliseconds(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static pid_t
find(const char *name, pid_t old)
{
	pid_t pids[4096];
	char found[2 * MAXCOMLEN + 1];
	int n, i;

	n = proc_listallpids(pids, sizeof(pids));
	for (i = 0; i < n; i++) {
		if (pids[i] <= 0 || pids[i] == old)
			continue;
		if (proc_name(pids[i], found, sizeof(found)) > 0 &&
		    !strcmp(found, name))
			return pids[i];
	}
	return 0;
}

/* 1 once libSystem is initialized, 0 before, -1 when unreadable. */
static int
initialized(task_t task)
{
	task_dyld_info_data_t info;
	mach_msg_type_number_t count = TASK_DYLD_INFO_COUNT;
	mach_vm_size_t size = 0;
	unsigned char done = 0;

	if (task_info(task, TASK_DYLD_INFO, (task_info_t)&info, &count))
		return -1;
	if (!info.all_image_info_addr)
		return 0;
	if (info.all_image_info_format != TASK_DYLD_ALL_IMAGE_INFO_64)
		return -1;
	if (mach_vm_read_overwrite(task, info.all_image_info_addr +
	    offsetof(struct dyld_all_image_infos, libSystemInitialized),
	    sizeof(done), (mach_vm_address_t)&done, &size) ||
	    size != sizeof(done))
		return 0;
	return done;
}

pid_t
mak4_launch_wait(const char *name, pid_t old, int timeout, const char **error)
{
	long deadline;
	pid_t pid = 0;
	task_t task = MACH_PORT_NULL;
	int ready = 0;

	deadline = milliseconds() + timeout;
	while (!(pid = find(name, old))) {
		if (milliseconds() > deadline) {
			*error = "the process did not start";
			return -1;
		}
		usleep(1000);
	}
	if (task_for_pid(mach_task_self(), pid, &task)) {
		*error = "task_for_pid failed for the new process";
		return -1;
	}
	while ((ready = initialized(task)) == 0 && milliseconds() <= deadline)
		usleep(200);
	mach_port_deallocate(mach_task_self(), task);
	if (ready != 1) {
		*error = ready < 0 ? "dyld information unreadable" :
		    "libSystem did not initialize in time";
		return -1;
	}
	return pid;
}
