#include <CoreFoundation/CoreFoundation.h>
#include <limits.h>
#include <mach/mach.h>
#include <stdio.h>
#include <stdlib.h>

int
main(void)
{
	char path[PATH_MAX];
	FILE *file;

	if (task_set_exc_guard_behavior(mach_task_self(),
	    TASK_EXC_GUARD_MP_DELIVER | TASK_EXC_GUARD_MP_FATAL) !=
	    KERN_SUCCESS)
		return 1;
	snprintf(path, sizeof(path), "%s.ready",
	    getenv("MAK4_INJECT_TEST_MARKER"));
	if (!(file = fopen(path, "w")) || fclose(file))
		return 1;
	CFRunLoopRun();
	return 0;
}
