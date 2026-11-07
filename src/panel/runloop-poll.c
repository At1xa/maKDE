#include <CoreFoundation/CoreFoundation.h>
#include <time.h>

#include "runloop-poll.h"

void
mak4_runloop_poll(void)
{
	struct timespec pause = {0, 1000000};

	/* A nested run can consume an enclosing run's timeout. */
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, true);
	nanosleep(&pause, NULL);
}
