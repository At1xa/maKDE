#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <CommonCrypto/CommonDigest.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <mach/mach.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../digest.h"
#include "task-port.h"
static int
fullio(int fd, void *buf, size_t n, int out)
{
	char *p = buf;
	ssize_t r;
	while (n) {
		r = out ? write(fd, p, n) : read(fd, p, n);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			return -1;
		p += r, n -= (size_t)r;
	}
	return 0;
}
int
mak4_root_socket_path(char *out, size_t sz)
{
	char rb[PATH_MAX], exe[PATH_MAX], par[PATH_MAX], h[65], *sl, *bs;
	const char *ev, *rt;
	uint32_t cap = sizeof(exe);
	if (!out || !sz)
		return -1;
	if ((ev = getenv("MAK4_ROOT_SOCKET")) && *ev)
		return snprintf(out, sz, "%s", ev) < (int)sz ? 0 : -1;
	if ((ev = getenv("MAK4_ROOT")) && *ev)
		rt = ev;
	else if (_NSGetExecutablePath(exe, &cap) || !realpath(exe, rb) ||
	         !(sl = strrchr(rb, '/')))
		return -1;
	else {
		*(sl == rb ? sl + 1 : sl) = 0, bs = strrchr(rb, '/');
		rt = rb;
		if (bs && !strcmp(bs + 1, "build")) {
			*(bs == rb ? rb + 1 : bs) = 0;
			if (realpath(rb, par))
				rt = par;
		}
	}
	mak4_sha256_bytes(rt, strlen(rt), h), h[32] = 0;
	return snprintf(out, sz, "/var/run/mak4/%d-%s.sock", (int)getuid(),
	                h) < (int)sz ?
	               0 :
	               -1;
}
kern_return_t
mak4_task_for_pid_at(const char *sp, pid_t pid, task_t *out)
{
	struct sockaddr_un sa = { 0 };
	struct timeval tv = { 2, 0 };
	struct mak4_task_req rq = { MAK4_ROOT_TASK_MAGIC, (int32_t)pid };
	struct mak4_task_rep rp;
	int s = -1, one = 1;
	if (pid <= 0 || !out)
		return KERN_INVALID_ARGUMENT;
	if (pid == getpid() || !geteuid() || !sp || !*sp ||
	    strlen(sp) >= sizeof(sa.sun_path) ||
	    (s = socket(AF_UNIX, SOCK_STREAM, 0)) < 0)
		goto direct;
	setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, 4);
	setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	sa.sun_family = AF_UNIX, strcpy(sa.sun_path, sp);
	while (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0)
		if (errno != EINTR)
			goto direct;
	if (fullio(s, &rq, sizeof(rq), 1) || fullio(s, &rp, sizeof(rp), 0))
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
mak4_task_for_pid(pid_t pid, task_t *out)
{
	char sp[PATH_MAX];
	if (pid <= 0 || !out)
		return KERN_INVALID_ARGUMENT;
	if (pid == getpid() || !geteuid())
		return task_for_pid(mach_task_self(), pid, out);
	return mak4_task_for_pid_at(
		mak4_root_socket_path(sp, sizeof(sp)) ? 0 : sp, pid, out);
}
