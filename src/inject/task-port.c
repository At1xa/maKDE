/* Routes same-user task_for_pid requests through mak4-root when running. */
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/un.h>

#include <CommonCrypto/CommonDigest.h>
#include <errno.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <mach/mach.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "task-port.h"

static int
derive_root(char *out, size_t size)
{
	char exe[PATH_MAX], real[PATH_MAX], parent[PATH_MAX], *slash, *base;
	uint32_t cap = (uint32_t)sizeof(exe);

	if (_NSGetExecutablePath(exe, &cap) != 0 || !realpath(exe, real))
		return -1;
	if (!(slash = strrchr(real, '/')))
		return -1;
	if (slash == real)
		slash[1] = '\0';
	else
		*slash = '\0';
	base = strrchr(real, '/');
	if (base && !strcmp(base + 1, "build")) {
		if (base == real)
			real[1] = '\0';
		else
			*base = '\0';
		if (realpath(real, parent))
			return snprintf(out, size, "%s", parent) < (int)size ?
			    0 : -1;
	}
	return snprintf(out, size, "%s", real) < (int)size ? 0 : -1;
}

static int
fullio(int fd, void *buf, size_t n, int out)
{
	char *p = buf;
	ssize_t r;

	while (n > 0) {
		r = out ? write(fd, p, n) : read(fd, p, n);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			return -1;
		p += r;
		n -= (size_t)r;
	}
	return 0;
}

int
mak4_root_socket_path(char *out, size_t size)
{
	unsigned char md[CC_SHA256_DIGEST_LENGTH];
	char root_buf[PATH_MAX], hash[33];
	const char *env, *root;
	int i;

	if (!out || size == 0)
		return -1;
	env = getenv("MAK4_ROOT_SOCKET");
	if (env && *env)
		return snprintf(out, size, "%s", env) < (int)size ? 0 : -1;
	env = getenv("MAK4_ROOT");
	if (env && *env) {
		root = env;
	} else {
		if (derive_root(root_buf, sizeof(root_buf)) < 0)
			return -1;
		root = root_buf;
	}
	CC_SHA256(root, (CC_LONG)strlen(root), md);
	for (i = 0; i < 16; i++)
		snprintf(hash + 2 * i, 3, "%02x", md[i]);
	return snprintf(out, size, "/var/run/mak4/%d-%s.sock", (int)getuid(),
	    hash) < (int)size ? 0 : -1;
}

kern_return_t
mak4_task_for_pid_at(const char *sock_path, pid_t pid, task_t *out)
{
	struct sockaddr_un sa;
	struct timeval tv = { 2, 0 };
	struct mak4_task_req req;
	struct mak4_task_rep rep;
	int s, one = 1;

	if (pid <= 0 || !out)
		return KERN_INVALID_ARGUMENT;
	if (pid == getpid() || geteuid() == 0)
		return task_for_pid(mach_task_self(), pid, out);
	if (!sock_path || !*sock_path ||
	    strlen(sock_path) >= sizeof(sa.sun_path))
		return task_for_pid(mach_task_self(), pid, out);
	if ((s = socket(AF_UNIX, SOCK_STREAM, 0)) < 0)
		return task_for_pid(mach_task_self(), pid, out);
	setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
	setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	memset(&sa, 0, sizeof(sa));
	sa.sun_family = AF_UNIX;
	strcpy(sa.sun_path, sock_path);
	while (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		if (errno == EINTR)
			continue;
		close(s);
		return task_for_pid(mach_task_self(), pid, out);
	}
	req.magic = MAK4_ROOT_TASK_MAGIC;
	req.pid = (int32_t)pid;
	if (fullio(s, &req, sizeof(req), 1) < 0 ||
	    fullio(s, &rep, sizeof(rep), 0) < 0) {
		close(s);
		return task_for_pid(mach_task_self(), pid, out);
	}
	close(s);
	if (rep.kr == KERN_NOT_SUPPORTED)
		return task_for_pid(mach_task_self(), pid, out);
	if (rep.kr == KERN_SUCCESS) {
		if (!MACH_PORT_VALID(rep.port))
			return KERN_FAILURE;
		*out = (task_t)rep.port;
		return KERN_SUCCESS;
	}
	return (kern_return_t)rep.kr;
}

kern_return_t
mak4_task_for_pid(pid_t pid, task_t *out)
{
	char sock[PATH_MAX];

	if (pid <= 0 || !out)
		return KERN_INVALID_ARGUMENT;
	if (pid == getpid() || geteuid() == 0)
		return task_for_pid(mach_task_self(), pid, out);
	return mak4_task_for_pid_at(
	    mak4_root_socket_path(sock, sizeof(sock)) == 0 ? sock : NULL,
	    pid, out);
}
