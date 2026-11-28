#include <sys/types.h>
#include <sys/event.h>
#include <sys/time.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include "exit-wait.h"

int mak4_exit_wait(pid_t pid, int ms) {
	struct kevent change, event;
	struct timespec limit, *timeout = NULL;
	int q, n;
	if ((q = kqueue()) < 0) return -1;
	EV_SET(&change, pid, EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0, NULL);
	if (ms >= 0) { limit.tv_sec = ms / 1000; limit.tv_nsec = (long)(ms % 1000) * 1000000; timeout = &limit; }
	if (kevent(q, &change, 1, NULL, 0, NULL) < 0) { n = errno == ESRCH ? 1 : -1; close(q); return n; }
	while ((n = kevent(q, NULL, 0, &event, 1, timeout)) < 0 && errno == EINTR) ;
	close(q);
	return n < 0 ? -1 : n > 0;
}
