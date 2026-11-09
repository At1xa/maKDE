/*
 * Wait for a process to exit without running a run loop or reaping it:
 * its owner (NSTask) still reaps it. Returns 1 once pid has exited,
 * 0 on timeout and -1 on error. A negative ms waits without bound.
 */
#include <sys/types.h>
#include <sys/event.h>
#include <sys/time.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>

#include "exit-wait.h"

int
mak4_exit_wait(pid_t pid, int ms)
{
	struct kevent change, event;
	struct timespec limit, *timeout = NULL;
	int queue, count;

	if ((queue = kqueue()) < 0)
		return -1;
	EV_SET(&change, pid, EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT,
	    0, NULL);
	if (ms >= 0) {
		limit.tv_sec = ms / 1000;
		limit.tv_nsec = (long)(ms % 1000) * 1000000;
		timeout = &limit;
	}
	/* Registration fails with ESRCH once pid has exited. */
	if (kevent(queue, &change, 1, NULL, 0, NULL) < 0) {
		count = errno == ESRCH ? 1 : -1;
		close(queue);
		return count;
	}
	/* EINTR restarts with the full timeout; callers bound it. */
	while ((count = kevent(queue, NULL, 0, &event, 1, timeout)) < 0 &&
	    errno == EINTR)
		;
	close(queue);
	if (count < 0)
		return -1;
	return count > 0;
}
