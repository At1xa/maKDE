/*
 * mak4-root: one administrator password keeps mak4's root entry points
 * available until they go unused for 30 minutes. Unlike a sudo ticket it
 * runs nothing but mak4's own commands, and only for the user who started it.
 *
 *   mak4-root serve SOCKET UID ROOT   (as root; returns once SOCKET listens)
 *   mak4-root run SOCKET [COMMAND [ARG...]]
 *
 * run hands its stdin, stdout and stderr to the command and exits with its
 * status; the command's peak resident bytes are appended to $MAK4_PEAK if set.
 * Without a command it only checks that the server answers.
 */
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>

#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifndef IDLE
#define IDLE   (30 * 60)
#endif
#define MAXMSG 65536
#define NFDS   3

static const char *allowed[] = {
	"src/menubar/inject.sh",
	"build/appicon-core",
	"build/foldericon-core",
	"build/folderpreview-core",
};

static const char *root;
static uid_t owner;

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
		n -= r;
	}
	return 0;
}

static int
address(const char *path, struct sockaddr_un *sa)
{
	memset(sa, 0, sizeof(*sa));
	sa->sun_family = AF_UNIX;
	if (strlen(path) >= sizeof(sa->sun_path))
		return -1;
	strcpy(sa->sun_path, path);
	return 0;
}

static int
permitted(const char *cmd)
{
	char want[PATH_MAX], path[PATH_MAX], real[PATH_MAX];
	size_t i;

	if (!realpath(cmd, real))
		return 0;
	for (i = 0; i < sizeof(allowed) / sizeof(*allowed); i++) {
		snprintf(path, sizeof(path), "%s/%s", root, allowed[i]);
		if (realpath(path, want) && !strcmp(want, real))
			return 1;
	}
	return 0;
}

/* Request: length and the caller's stdio, then "cwd\0arg0\0arg1\0...". */
static void
handle(int c)
{
	char buf[MAXMSG + 1], *argv[MAXMSG / 2 + 1], *p, *end;
	char ctl[CMSG_SPACE(NFDS * sizeof(int))];
	struct msghdr msg;
	struct iovec iov;
	struct cmsghdr *cm;
	struct rusage ru;
	uint32_t len;
	int32_t code = 1;
	int64_t peak = 0;
	int fds[NFDS], argc = 0, status, i;
	uid_t uid;
	gid_t gid;
	pid_t pid;

	if (getpeereid(c, &uid, &gid) < 0 || uid != owner)
		_exit(1);
	memset(&msg, 0, sizeof(msg));
	iov.iov_base = &len;
	iov.iov_len = sizeof(len);
	msg.msg_iov = &iov;
	msg.msg_iovlen = 1;
	msg.msg_control = ctl;
	msg.msg_controllen = sizeof(ctl);
	if (recvmsg(c, &msg, MSG_WAITALL) != sizeof(len) || len > MAXMSG)
		_exit(1);
	cm = CMSG_FIRSTHDR(&msg);
	if (!cm || cm->cmsg_type != SCM_RIGHTS ||
	    cm->cmsg_len != CMSG_LEN(NFDS * sizeof(int)))
		_exit(1);
	memcpy(fds, CMSG_DATA(cm), sizeof(fds));
	if (fullio(c, buf, len, 0) < 0)
		_exit(1);
	buf[len] = '\0';
	end = buf + len;
	for (p = buf + strlen(buf) + 1; p < end; p += strlen(p) + 1)
		argv[argc++] = p;
	argv[argc] = NULL;
	if (argc == 0) {
		code = 0;
	} else if (!permitted(argv[0])) {
		dprintf(fds[2], "mak4-root: not a mak4 root command: %s\n",
		        argv[0]);
		code = 126;
	} else if ((pid = fork()) == 0) {
		for (i = 0; i < NFDS; i++)
			dup2(fds[i], i);
		if (chdir(buf) < 0)
			chdir("/");
		execv(argv[0], argv);
		dprintf(2, "mak4-root: %s: %s\n", argv[0], strerror(errno));
		_exit(127);
	} else if (pid > 0 && wait4(pid, &status, 0, &ru) == pid) {
		code = WIFEXITED(status) ? WEXITSTATUS(status)
		                         : 128 + WTERMSIG(status);
		peak = ru.ru_maxrss;
	}
	fullio(c, &code, sizeof(code), 1);
	fullio(c, &peak, sizeof(peak), 1);
	_exit(0);
}

static int
serve(const char *path)
{
	struct sockaddr_un sa;
	struct stat bound, now;
	struct pollfd pfd;
	char dir[PATH_MAX];
	time_t last;
	int s, c, active = 0, null;
	pid_t pid;

	snprintf(dir, sizeof(dir), "%s", path);
	if (address(path, &sa) < 0 ||
	    (mkdir(dirname(dir), 0755) < 0 && errno != EEXIST))
		return 1;
	if ((s = socket(AF_UNIX, SOCK_STREAM, 0)) < 0)
		return 1;
	unlink(path);
	if (bind(s, (struct sockaddr *)&sa, sizeof(sa)) < 0 ||
	    chown(path, owner, (gid_t)-1) < 0 || chmod(path, 0600) < 0 ||
	    listen(s, 16) < 0 || stat(path, &bound) < 0) {
		perror("mak4-root");
		return 1;
	}
	/* The caller (sudo) returns once the socket listens. */
	if ((pid = fork()) != 0)
		_exit(pid < 0);
	setsid();
	if ((null = open("/dev/null", O_RDWR)) >= 0) {
		dup2(null, 0);
		dup2(null, 1);
		dup2(null, 2);
	}
	last = time(NULL);
	pfd.fd = s;
	pfd.events = POLLIN;
	for (;;) {
		while (waitpid(-1, NULL, WNOHANG) > 0) {
			active--;
			last = time(NULL);
		}
		if (!active && time(NULL) - last >= IDLE)
			break;
		if (poll(&pfd, 1, 10000) <= 0)
			continue;
		if ((c = accept(s, NULL, NULL)) < 0)
			continue;
		last = time(NULL);
		if ((pid = fork()) == 0) {
			close(s);
			handle(c);
		}
		if (pid > 0)
			active++;
		close(c);
	}
	/* A newer server may own the path now. */
	if (stat(path, &now) == 0 && now.st_ino == bound.st_ino)
		unlink(path);
	return 0;
}

static int
run(const char *path, int argc, char **argv)
{
	struct sockaddr_un sa;
	struct msghdr msg;
	struct iovec iov;
	struct cmsghdr *cm;
	char ctl[CMSG_SPACE(NFDS * sizeof(int))], cwd[PATH_MAX], buf[MAXMSG];
	const char *file;
	FILE *fp;
	uint32_t len;
	int32_t code;
	int64_t peak;
	int s, fds[NFDS] = {0, 1, 2}, i;
	size_t n;

	if (!getcwd(cwd, sizeof(cwd)))
		strcpy(cwd, "/");
	len = 0;
	for (i = -1; i < argc; i++) {
		n = strlen(i < 0 ? cwd : argv[i]) + 1;
		if (len + n > MAXMSG)
			return 2;
		memcpy(buf + len, i < 0 ? cwd : argv[i], n);
		len += n;
	}
	if (address(path, &sa) < 0 ||
	    (s = socket(AF_UNIX, SOCK_STREAM, 0)) < 0 ||
	    connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0)
		return 1;
	memset(&msg, 0, sizeof(msg));
	memset(ctl, 0, sizeof(ctl));
	iov.iov_base = &len;
	iov.iov_len = sizeof(len);
	msg.msg_iov = &iov;
	msg.msg_iovlen = 1;
	msg.msg_control = ctl;
	msg.msg_controllen = sizeof(ctl);
	cm = CMSG_FIRSTHDR(&msg);
	cm->cmsg_level = SOL_SOCKET;
	cm->cmsg_type = SCM_RIGHTS;
	cm->cmsg_len = CMSG_LEN(sizeof(fds));
	memcpy(CMSG_DATA(cm), fds, sizeof(fds));
	if (sendmsg(s, &msg, 0) != sizeof(len) || fullio(s, buf, len, 1) < 0 ||
	    fullio(s, &code, sizeof(code), 0) < 0)
		return 1;
	/* A server started by an older build sends no peak. */
	if (fullio(s, &peak, sizeof(peak), 0) == 0 && (file = getenv("MAK4_PEAK")) &&
	    (fp = fopen(file, "a"))) {
		fprintf(fp, "%lld\n", (long long)peak);
		fclose(fp);
	}
	return code;
}

int
main(int argc, char *argv[])
{
	if (argc >= 5 && !strcmp(argv[1], "serve")) {
		owner = (uid_t)strtoul(argv[3], NULL, 10);
		root = argv[4];
		return serve(argv[2]);
	}
	if (argc >= 3 && !strcmp(argv[1], "run"))
		return run(argv[2], argc - 3, argv + 3);
	fputs("usage: mak4-root serve SOCKET UID ROOT\n"
	      "       mak4-root run SOCKET [COMMAND [ARG...]]\n", stderr);
	return 2;
}
