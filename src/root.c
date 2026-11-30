/*
 * mak4-root: one administrator password keeps mak4's root entry points
 * available until restart. Unlike a sudo ticket it runs nothing but mak4's
 * own commands, and only for the user who started it.
 *
 *   mak4-root serve SOCKET UID ROOT   (as root; returns once SOCKET listens)
 *   mak4-root run SOCKET [COMMAND [ARG...]]
 */
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>

#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <libproc.h>
#include <limits.h>
#include <mach/mach.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "inject/task-port.h"

#define MAXMSG 65536
#define NFDS   3

static const char *allowed[] = {
    "build/mak4-windowserver",
    "build/appicon-core",
    "build/foldericon-core",
};

static const char *task_allowed[] = {
    "build/mak4-inject",
    "build/mak4-reclaim",
    "build/window-buttons",
    "build/menubar-bar",
    "build/menubar-status",
    "build/panel-items",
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
unix_sock(const char *path, struct sockaddr_un *sa)
{
	memset(sa, 0, sizeof(*sa));
	sa->sun_family = AF_UNIX;
	if (strlen(path) >= sizeof(sa->sun_path))
		return -1;
	strcpy(sa->sun_path, path);
	return socket(AF_UNIX, SOCK_STREAM, 0);
}

static void
set_nosigpipe(int fd)
{
	int one = 1;

	setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
}

static void
set_timeouts(int fd, long sec)
{
	struct timeval tv;

	tv.tv_sec = sec;
	tv.tv_usec = 0;
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
}

static void
init_fd_msg(struct msghdr *msg, struct iovec *iov, void *ctl, size_t ctl_len,
    uint32_t *len)
{
	memset(msg, 0, sizeof(*msg));
	memset(ctl, 0, ctl_len);
	iov->iov_base = len;
	iov->iov_len = sizeof(*len);
	msg->msg_iov = iov;
	msg->msg_iovlen = 1;
	msg->msg_control = ctl;
	msg->msg_controllen = (socklen_t)ctl_len;
}

static int
path_in_list(const char *root_dir, const char *const *list, size_t n,
    const char *cmd)
{
	char want[PATH_MAX], path[PATH_MAX], real[PATH_MAX];
	size_t i;

	if (!root_dir || !*root_dir || !cmd || !*cmd || !realpath(cmd, real))
		return 0;
	for (i = 0; i < n; i++) {
		if (snprintf(path, sizeof(path), "%s/%s", root_dir,
		    list[i]) >= (int)sizeof(path))
			continue;
		if (realpath(path, want) && !strcmp(want, real))
			return 1;
	}
	return 0;
}

static int
permitted(const char *cmd)
{
	return path_in_list(root, allowed, sizeof(allowed) / sizeof(*allowed),
	    cmd);
}

static int
mak4_root_task_permitted(const char *root_dir, const char *cmd)
{
	return path_in_list(root_dir, task_allowed,
	    sizeof(task_allowed) / sizeof(*task_allowed), cmd);
}

static kern_return_t
port_table(task_t task, ipc_info_name_array_t *names,
    mach_msg_type_number_t *count)
{
	ipc_info_space_t info;
	ipc_info_tree_name_array_t tree;
	mach_msg_type_number_t trees;
	kern_return_t kr;

	kr = mach_port_space_info(task, &info, names, count, &tree, &trees);
	if (kr == KERN_SUCCESS && trees)
		vm_deallocate(mach_task_self(), (vm_address_t)tree,
		    trees * sizeof(*tree));
	return kr;
}

static kern_return_t
existing_right(task_t client_task, task_t target_task, mach_port_t *remote)
{
	ipc_info_name_array_t names;
	mach_msg_type_number_t count, i;
	mach_msg_type_name_t disp;
	mach_port_t extracted;
	natural_t object = 0;
	kern_return_t kr;

	*remote = MACH_PORT_NULL;
	kr = port_table(mach_task_self(), &names, &count);
	if (kr != KERN_SUCCESS)
		return kr;
	for (i = 0; i < count; i++)
		if (names[i].iin_name == target_task &&
		    (names[i].iin_type & MACH_PORT_TYPE_SEND)) {
			object = names[i].iin_object;
			break;
		}
	vm_deallocate(mach_task_self(), (vm_address_t)names,
	    count * sizeof(*names));
	if (!object)
		return KERN_INVALID_NAME;
	kr = port_table(client_task, &names, &count);
	if (kr != KERN_SUCCESS)
		return kr;
	kr = KERN_INVALID_NAME;
	for (i = 0; i < count; i++) {
		if (!(names[i].iin_type & MACH_PORT_TYPE_SEND) ||
		    names[i].iin_object != object ||
		    mach_port_extract_right(client_task, names[i].iin_name,
		    MACH_MSG_TYPE_COPY_SEND, &extracted,
		    &disp) != KERN_SUCCESS)
			continue;
		if (extracted == target_task &&
		    disp == MACH_MSG_TYPE_PORT_SEND) {
			kr = mach_port_mod_refs(client_task, names[i].iin_name,
			    MACH_PORT_RIGHT_SEND, 1);
			if (kr == KERN_SUCCESS)
				*remote = names[i].iin_name;
		}
		mach_port_deallocate(mach_task_self(), extracted);
		if (kr == KERN_SUCCESS)
			break;
	}
	vm_deallocate(mach_task_self(), (vm_address_t)names,
	    count * sizeof(*names));
	return kr;
}

static kern_return_t
insert_task_right(task_t client_task, task_t target_task, mach_port_t *remote)
{
	mach_port_t name = MACH_PORT_NULL;
	kern_return_t kr = KERN_FAILURE;
	unsigned i;

	*remote = MACH_PORT_NULL;
	for (i = 0; i < 128; i++) {
		kr = mach_port_allocate(client_task, MACH_PORT_RIGHT_DEAD_NAME,
		    &name);
		if (kr != KERN_SUCCESS)
			return kr;
		mach_port_deallocate(client_task, name);
		kr = mach_port_insert_right(client_task, name, target_task,
		    MACH_MSG_TYPE_COPY_SEND);
		if (kr == KERN_RIGHT_EXISTS)
			return existing_right(client_task, target_task,
			    remote);
		if (kr == KERN_SUCCESS) {
			*remote = name;
			return KERN_SUCCESS;
		}
		if (kr != KERN_NAME_EXISTS)
			return kr;
	}
	return kr;
}

static void
reply_task(int c, kern_return_t kr, mach_port_t remote)
{
	struct mak4_task_rep rep;

	/* Never let the client fall back to DevTools after a broker denial. */
	rep.kr = (int32_t)(kr == KERN_NOT_SUPPORTED ? KERN_FAILURE : kr);
	rep.port = (kr == KERN_SUCCESS && MACH_PORT_VALID(remote)) ?
	    (uint32_t)remote : 0;
	fullio(c, &rep, sizeof(rep), 1);
}

static void
handle_task(int c)
{
	char cpath[PROC_PIDPATHINFO_MAXSIZE];
	struct proc_bsdinfo info;
	task_t client_task = MACH_PORT_NULL, target_task = MACH_PORT_NULL;
	mach_port_t remote = MACH_PORT_NULL;
	socklen_t plen = sizeof(pid_t);
	pid_t client_pid = 0;
	int32_t target_pid = 0;
	kern_return_t kr;

	if (fullio(c, &target_pid, sizeof(target_pid), 0) < 0)
		return;
	if (target_pid == 0) {
		reply_task(c, KERN_SUCCESS, MACH_PORT_NULL);
		return;
	}
	if (getsockopt(c, SOL_LOCAL, LOCAL_PEERPID, &client_pid, &plen) < 0 ||
	    client_pid <= 0 ||
	    proc_pidpath(client_pid, cpath, sizeof(cpath)) <= 0 ||
	    !mak4_root_task_permitted(root, cpath)) {
		reply_task(c, KERN_NO_ACCESS, MACH_PORT_NULL);
		return;
	}
	if (target_pid < 0 ||
	    proc_pidinfo((pid_t)target_pid, PROC_PIDTBSDINFO, 0, &info,
	    sizeof(info)) != sizeof(info) ||
	    info.pbi_uid != owner) {
		reply_task(c, KERN_INVALID_ARGUMENT, MACH_PORT_NULL);
		return;
	}
	kr = task_for_pid(mach_task_self(), client_pid, &client_task);
	if (kr == KERN_SUCCESS)
		kr = task_for_pid(mach_task_self(), (pid_t)target_pid,
		    &target_task);
	if (kr == KERN_SUCCESS)
		kr = insert_task_right(client_task, target_task, &remote);
	if (MACH_PORT_VALID(target_task))
		mach_port_deallocate(mach_task_self(), target_task);
	if (MACH_PORT_VALID(client_task))
		mach_port_deallocate(mach_task_self(), client_task);
	reply_task(c, kr, remote);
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
	ssize_t n;
	uint32_t len;
	int32_t code = 1;
	int64_t peak = 0;
	int fds[NFDS], argc = 0, status, i;
	uid_t uid;
	gid_t gid;
	pid_t pid;

	set_nosigpipe(c);
	if (getpeereid(c, &uid, &gid) < 0 || uid != owner)
		_exit(1);
	init_fd_msg(&msg, &iov, ctl, sizeof(ctl), &len);
	while ((n = recvmsg(c, &msg, MSG_WAITALL)) < 0 && errno == EINTR)
		;
	if (n != sizeof(len))
		_exit(1);
	if (len == MAK4_ROOT_TASK_MAGIC) {
		handle_task(c);
		_exit(0);
	}
	if (len > MAXMSG)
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
pidfile_path(const char *sock, char *out, size_t size)
{
	size_t n = strlen(sock);

	if (n >= 5 && !strcmp(sock + n - 5, ".sock"))
		n -= 5;
	return snprintf(out, size, "%.*s.pid", (int)n, sock) < (int)size ?
	    0 : -1;
}

static void
stop_previous(const char *pidpath)
{
	FILE *fp;
	char exe[PROC_PIDPATHINFO_MAXSIZE];
	long v;
	pid_t old;
	size_t len;
	int i;

	if (!(fp = fopen(pidpath, "r")))
		return;
	if (fscanf(fp, "%ld", &v) != 1 || v <= 1 || v > INT32_MAX) {
		fclose(fp);
		return;
	}
	fclose(fp);
	old = (pid_t)v;
	if (old == getpid() || proc_pidpath(old, exe, sizeof(exe)) <= 0)
		return;
	len = strlen(exe);
	if (len < 10 || strcmp(exe + len - 10, "/mak4-root"))
		return;
	if (kill(old, SIGTERM) < 0 && errno != ESRCH)
		return;
	for (i = 0; i < 20; i++) {
		if (kill(old, 0) < 0 && errno == ESRCH)
			break;
		usleep(25000);
	}
}

static void
write_pidfile(const char *pidpath, pid_t pid)
{
	FILE *fp;

	if (!(fp = fopen(pidpath, "w")))
		return;
	fprintf(fp, "%d\n", (int)pid);
	fclose(fp);
}

static int
serve(const char *path)
{
	struct sockaddr_un sa;
	struct pollfd pfd;
	char dir[PATH_MAX], pidpath[PATH_MAX];
	int s, c, null;
	pid_t pid;

	snprintf(dir, sizeof(dir), "%s", path);
	if ((mkdir(dirname(dir), 0755) < 0 && errno != EEXIST) ||
	    (s = unix_sock(path, &sa)) < 0)
		return 1;
	if (pidfile_path(path, pidpath, sizeof(pidpath)) == 0)
		stop_previous(pidpath);
	else
		pidpath[0] = '\0';
	unlink(path);
	if (bind(s, (struct sockaddr *)&sa, sizeof(sa)) < 0 ||
	    chown(path, owner, (gid_t)-1) < 0 || chmod(path, 0600) < 0 ||
	    listen(s, 16) < 0) {
		perror("mak4-root");
		close(s);
		return 1;
	}
	/* The caller (sudo) returns once the socket listens. */
	if ((pid = fork()) != 0) {
		if (pid > 0 && pidpath[0])
			write_pidfile(pidpath, pid);
		_exit(pid < 0);
	}
	setsid();
	if ((null = open("/dev/null", O_RDWR)) >= 0) {
		dup2(null, 0);
		dup2(null, 1);
		dup2(null, 2);
		if (null > 2)
			close(null);
	}
	pfd.fd = s;
	pfd.events = POLLIN;
	for (;;) {
		while (waitpid(-1, NULL, WNOHANG) > 0)
			;
		if (poll(&pfd, 1, 10000) <= 0 ||
		    (c = accept(s, NULL, NULL)) < 0)
			continue;
		if (fork() == 0) {
			close(s);
			handle(c);
		}
		close(c);
	}
}

static int
ping_task_broker(const char *path)
{
	struct sockaddr_un sa;
	struct mak4_task_req req;
	struct mak4_task_rep rep;
	int s, ok;

	if ((s = unix_sock(path, &sa)) < 0)
		return 1;
	set_nosigpipe(s);
	set_timeouts(s, 2);
	while (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		if (errno == EINTR)
			continue;
		close(s);
		return 1;
	}
	req.magic = MAK4_ROOT_TASK_MAGIC;
	req.pid = 0;
	ok = fullio(s, &req, sizeof(req), 1) == 0 &&
	    fullio(s, &rep, sizeof(rep), 0) == 0 && rep.kr == KERN_SUCCESS;
	close(s);
	return ok ? 0 : 1;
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
	uint32_t len = 0;
	int32_t code;
	int64_t peak;
	int s, fds[NFDS] = {0, 1, 2}, i;
	size_t n;

	if (!getcwd(cwd, sizeof(cwd)))
		strcpy(cwd, "/");
	for (i = -1; i < argc; i++) {
		n = strlen(i < 0 ? cwd : argv[i]) + 1;
		if (len + n > MAXMSG)
			return 2;
		memcpy(buf + len, i < 0 ? cwd : argv[i], n);
		len += n;
	}
	if ((s = unix_sock(path, &sa)) < 0)
		return 1;
	set_nosigpipe(s);
	if (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		close(s);
		return 1;
	}
	init_fd_msg(&msg, &iov, ctl, sizeof(ctl), &len);
	cm = CMSG_FIRSTHDR(&msg);
	cm->cmsg_level = SOL_SOCKET;
	cm->cmsg_type = SCM_RIGHTS;
	cm->cmsg_len = CMSG_LEN(sizeof(fds));
	memcpy(CMSG_DATA(cm), fds, sizeof(fds));
	if (sendmsg(s, &msg, 0) != sizeof(len) || fullio(s, buf, len, 1) < 0 ||
	    fullio(s, &code, sizeof(code), 0) < 0) {
		close(s);
		return 1;
	}
	/* A server started by an older build sends no peak. */
	if (fullio(s, &peak, sizeof(peak), 0) == 0 &&
	    (file = getenv("MAK4_PEAK")) && (fp = fopen(file, "a"))) {
		fprintf(fp, "%lld\n", (long long)peak);
		fclose(fp);
	}
	close(s);
	if (argc == 0 && code == 0)
		return ping_task_broker(path);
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
