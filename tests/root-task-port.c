#define TEST_MACH
#include "helpers.h"
#define main mak4_root_main
#include "../src/root.c"
#undef main

#include <poll.h>

enum {
	MOCK_EOF,
	MOCK_NOTSUP,
	MOCK_FAILURE,
	MOCK_NO_ACCESS,
	MOCK_ZERO_PORT
};

static pid_t hold_pid;
static pid_t broker_pid;
static pid_t daemon_pid;

static void
stop_child(pid_t *pid)
{
	if (*pid <= 0)
		return;
	kill(*pid, SIGTERM);
	test_wait_pid(*pid);
	*pid = 0;
}

static int
run_hold(int fd)
{
	char b = 'R';

	CHECK(write(fd, &b, 1) == 1);
	close(fd);
	for (;;)
		pause();
	return 0;
}

static int
run_client(const char *sock, pid_t target)
{
	task_t t1 = MACH_PORT_NULL, t2 = MACH_PORT_NULL;
	mach_port_urefs_t r1 = 0, r2 = 0;
	pid_t got = 0;

	CHECK(mak4_task_for_pid_at(sock, target, &t1) == KERN_SUCCESS);
	CHECK(MACH_PORT_VALID(t1));
	CHECK(pid_for_task(t1, &got) == KERN_SUCCESS && got == target);
	CHECK(mach_port_get_refs(mach_task_self(), t1, MACH_PORT_RIGHT_SEND,
	    &r1) == KERN_SUCCESS);
	CHECK(mak4_task_for_pid_at(sock, target, &t2) == KERN_SUCCESS);
	CHECK(t2 == t1);
	CHECK(mach_port_get_refs(mach_task_self(), t1, MACH_PORT_RIGHT_SEND,
	    &r2) == KERN_SUCCESS && r2 == r1 + 1);
	CHECK(mach_port_deallocate(mach_task_self(), t1) == KERN_SUCCESS);
	CHECK(mach_port_deallocate(mach_task_self(), t2) == KERN_SUCCESS);
	return 0;
}

static pid_t
spawn_hold(const char *bin)
{
	int p[2];
	pid_t pid;
	char fdarg[16], b;

	CHECK(pipe(p) == 0);
	pid = fork();
	CHECK(pid >= 0);
	if (pid == 0) {
		close(p[0]);
		snprintf(fdarg, sizeof(fdarg), "%d", p[1]);
		execl(bin, bin, "--hold", fdarg, (char *)NULL);
		_exit(127);
	}
	close(p[1]);
	CHECK(read(p[0], &b, 1) == 1 && b == 'R');
	close(p[0]);
	return pid;
}

static void
serve_loop(int s, int ready_fd)
{
	struct pollfd pfd;
	char b = 'R';
	int c;

	CHECK(write(ready_fd, &b, 1) == 1);
	close(ready_fd);
	pfd.fd = s;
	pfd.events = POLLIN;
	for (;;) {
		while (waitpid(-1, NULL, WNOHANG) > 0)
			;
		if (poll(&pfd, 1, 100) <= 0 ||
		    (c = accept(s, NULL, NULL)) < 0)
			continue;
		if (fork() == 0) {
			close(s);
			handle(c);
		}
		close(c);
	}
}

static pid_t
spawn_broker(const char *sock_path, const char *root_dir)
{
	struct sockaddr_un sa;
	int p[2], s;
	pid_t pid;
	char b;

	CHECK(pipe(p) == 0);
	pid = fork();
	CHECK(pid >= 0);
	if (pid == 0) {
		close(p[0]);
		root = root_dir;
		owner = getuid();
		s = unix_sock(sock_path, &sa);
		CHECK(s >= 0);
		unlink(sock_path);
		CHECK(bind(s, (struct sockaddr *)&sa, sizeof(sa)) == 0);
		CHECK(chmod(sock_path, 0600) == 0);
		CHECK(listen(s, 16) == 0);
		serve_loop(s, p[1]);
		_exit(0);
	}
	close(p[1]);
	CHECK(read(p[0], &b, 1) == 1 && b == 'R');
	close(p[0]);
	return pid;
}

static void
run_mock_once(const char *sock_path, int mode, pid_t target,
    kern_return_t want_kr, int want_task)
{
	struct sockaddr_un sa;
	struct mak4_task_req req;
	struct mak4_task_rep rep;
	task_t task = MACH_PORT_NULL;
	pid_t pid, got = 0;
	int p[2], s, c;
	char b;

	CHECK(pipe(p) == 0);
	pid = fork();
	CHECK(pid >= 0);
	if (pid == 0) {
		close(p[0]);
		s = unix_sock(sock_path, &sa);
		CHECK(s >= 0);
		unlink(sock_path);
		CHECK(bind(s, (struct sockaddr *)&sa, sizeof(sa)) == 0);
		CHECK(listen(s, 4) == 0);
		b = 'R';
		CHECK(write(p[1], &b, 1) == 1);
		close(p[1]);
		c = accept(s, NULL, NULL);
		CHECK(c >= 0);
		if (mode != MOCK_EOF) {
			CHECK(fullio(c, &req, sizeof(req), 0) == 0);
			CHECK(req.magic == MAK4_ROOT_TASK_MAGIC);
			rep.kr = mode == MOCK_NOTSUP ? KERN_NOT_SUPPORTED :
			    mode == MOCK_FAILURE ? KERN_FAILURE :
			    mode == MOCK_NO_ACCESS ? KERN_NO_ACCESS :
			    KERN_SUCCESS;
			rep.port = 0;
			fullio(c, &rep, sizeof(rep), 1);
		}
		close(c);
		close(s);
		_exit(0);
	}
	close(p[1]);
	CHECK(read(p[0], &b, 1) == 1 && b == 'R');
	close(p[0]);
	CHECK(mak4_task_for_pid_at(sock_path, target, &task) == want_kr);
	if (want_task) {
		CHECK(MACH_PORT_VALID(task));
		CHECK(pid_for_task(task, &got) == KERN_SUCCESS &&
		    got == target);
		CHECK(mach_port_deallocate(mach_task_self(), task) ==
		    KERN_SUCCESS);
	} else {
		CHECK(task == MACH_PORT_NULL);
	}
	CHECK(test_wait_pid(pid) == 0);
}

static void
test_socket_paths(const char *binary)
{
	char sock[PATH_MAX], want[PATH_MAX];

	(void)binary;
	CHECK(setenv("MAK4_ROOT_SOCKET", "/tmp/custom-mak4.sock", 1) == 0);
	CHECK(mak4_root_socket_path(sock, sizeof(sock)) == 0);
	CHECK(!strcmp(sock, "/tmp/custom-mak4.sock"));
	CHECK(unsetenv("MAK4_ROOT_SOCKET") == 0);

	snprintf(want, sizeof(want), "/var/run/mak4/%d.sock", (int)getuid());
	CHECK(setenv("MAK4_ROOT", "/tmp/test-mak4-root", 1) == 0);
	CHECK(mak4_root_socket_path(sock, sizeof(sock)) == 0);
	CHECK(!strcmp(sock, want));
	CHECK(unsetenv("MAK4_ROOT") == 0);

	CHECK(mak4_root_socket_path(sock, sizeof(sock)) == 0);
	CHECK(!strcmp(sock, want));
}

static void
test_allowlist(const char *tmp, const char *binary)
{
	static const char *const allowed_cmds[] = {
		"build/mak4-inject",
		"build/mak4-reclaim",
		"build/window-buttons",
		"build/menubar-bar",
		"build/menubar-status",
		"build/panel-items",
	};
	char *allow_root, *ws_bin, *other_bin, *link_path;
	char *out_mk, *out_mc, *out_ws;
	struct passwd *pw;
	size_t i;

	owner = getuid();
	allow_root = test_aprintf("%s/allow-root", tmp);
	ws_bin = test_aprintf("%s/build/mak4-windowserver", allow_root);
	other_bin = test_aprintf("%s/other-bin", tmp);
	test_write_exec(ws_bin, "#!/usr/bin/env luajit\n");
	test_write_exec(other_bin, "#!/usr/bin/env luajit\n");

	root = allow_root;
	CHECK(permitted(ws_bin));
	CHECK(!mak4_root_task_permitted(allow_root, ws_bin));
	CHECK(!mak4_root_task_permitted(allow_root, other_bin));
	CHECK(!mak4_root_task_permitted(allow_root, "/no/such/binary"));

	for (i = 0; i < TEST_LEN(allowed_cmds); i++) {
		link_path = test_aprintf("%s/%s", allow_root, allowed_cmds[i]);
		test_symlink_tool(binary, link_path);
		CHECK(mak4_root_task_permitted(allow_root, link_path));
		CHECK(mak4_root_task_permitted(allow_root, binary));
		CHECK(!permitted(link_path));
		unlink(link_path);
		free(link_path);
	}

	out_mk = test_aprintf("%s/outside-dev/Makefile", tmp);
	out_mc = test_aprintf("%s/outside-dev/src/mak4.c", tmp);
	out_ws = test_aprintf("%s/outside-dev/build/mak4-windowserver", tmp);
	test_write_text(out_mk, "all:\n");
	test_write_text(out_mc, "int main(void) { return 0; }\n");
	test_write_exec(out_ws, "#!/usr/bin/env luajit\n");
	CHECK(!permitted(out_ws));
	free(out_mk);
	free(out_mc);
	free(out_ws);

	pw = getpwuid(owner);
	if (pw && pw->pw_dir && *pw->pw_dir) {
		char dev_tmp[PATH_MAX];
		char *dev_mk, *dev_mc, *dev_ws, *dev_inj;

		CHECK(snprintf(dev_tmp, sizeof(dev_tmp),
		               "%s/Library/Caches/mak4-dev-test.XXXXXX",
		               pw->pw_dir) < (int)sizeof(dev_tmp));
		test_mkdir_parents(dev_tmp);
		CHECK(mkdtemp(dev_tmp) != NULL);

		dev_mk = test_aprintf("%s/Makefile", dev_tmp);
		dev_mc = test_aprintf("%s/src/mak4.c", dev_tmp);
		dev_ws = test_aprintf("%s/build/mak4-windowserver", dev_tmp);
		dev_inj = test_aprintf("%s/build/mak4-inject", dev_tmp);
		test_write_text(dev_mk, "all:\n");
		test_write_text(dev_mc, "int main(void) { return 0; }\n");
		test_write_exec(dev_ws, "#!/usr/bin/env luajit\n");
		test_write_exec(dev_inj, "#!/usr/bin/env luajit\n");

		CHECK(permitted(dev_ws));
		CHECK(!mak4_root_task_permitted(allow_root, dev_ws));
		CHECK(mak4_root_task_permitted(allow_root, dev_inj));
		CHECK(!permitted(dev_inj));

		unlink(dev_mk);
		CHECK(!permitted(dev_ws));
		CHECK(!mak4_root_task_permitted(allow_root, dev_inj));

		test_write_text(dev_mk, "all:\n");
		unlink(dev_mc);
		CHECK(!permitted(dev_ws));
		CHECK(!mak4_root_task_permitted(allow_root, dev_inj));

		test_rmtree(dev_tmp);
		free(dev_mk);
		free(dev_mc);
		free(dev_ws);
		free(dev_inj);
	}

	free(allow_root);
	free(ws_bin);
	free(other_bin);
}

static void
test_real_daemon(const char *daemon_bin, const char *tmp,
    const char *broker_root)
{
	char *sock, *pidf, *text;
	char uid_arg[32];
	pid_t p1 = 0, p2 = 0, child;
	int i;

	sock = test_aprintf("%s/real.sock", tmp);
	pidf = test_aprintf("%s/real.pid", tmp);
	snprintf(uid_arg, sizeof(uid_arg), "%d", (int)getuid());

	child = fork();
	CHECK(child >= 0);
	if (child == 0) {
		execl(daemon_bin, daemon_bin, "serve", sock, uid_arg,
		    broker_root, (char *)NULL);
		_exit(127);
	}
	CHECK(test_wait_pid(child) == 0);
	text = test_read_alloc(pidf, NULL);
	p1 = (pid_t)strtol(text, NULL, 10);
	free(text);
	CHECK(p1 > 1 && kill(p1, 0) == 0);
	daemon_pid = p1;

	child = fork();
	CHECK(child >= 0);
	if (child == 0) {
		execl(daemon_bin, daemon_bin, "run", sock, (char *)NULL);
		_exit(127);
	}
	CHECK(test_wait_pid(child) == 0);

	child = fork();
	CHECK(child >= 0);
	if (child == 0) {
		execl(daemon_bin, daemon_bin, "serve", sock, uid_arg,
		    broker_root, (char *)NULL);
		_exit(127);
	}
	CHECK(test_wait_pid(child) == 0);
	text = test_read_alloc(pidf, NULL);
	p2 = (pid_t)strtol(text, NULL, 10);
	free(text);
	CHECK(p2 > 1 && p2 != p1 && kill(p2, 0) == 0);
	daemon_pid = p2;
	CHECK(kill(p1, 0) < 0 && errno == ESRCH);

	child = fork();
	CHECK(child >= 0);
	if (child == 0) {
		execl(daemon_bin, daemon_bin, "run", sock, (char *)NULL);
		_exit(127);
	}
	CHECK(test_wait_pid(child) == 0);

	kill(p2, SIGTERM);
	for (i = 0; i < 40; i++) {
		if (kill(p2, 0) < 0 && errno == ESRCH)
			break;
		usleep(25000);
	}
	CHECK(kill(p2, 0) < 0 && errno == ESRCH);
	daemon_pid = 0;
	free(sock);
	free(pidf);
}

int
main(int argc, char **argv)
{
	char tmp[PATH_MAX], binary[PATH_MAX];
	char *broker_root, *empty_root, *client_link;
	char *ok_sock, *deny_sock, *missing_sock, *mock_sock, *eof_sock;
	task_t self_t = MACH_PORT_NULL, bad_t = MACH_PORT_NULL;
	mach_port_urefs_t r0 = 0, r1 = 0, r2 = 0;
	pid_t child;

	if (argc == 3 && !strcmp(argv[1], "--hold"))
		return run_hold(atoi(argv[2]));
	if (argc == 4 && !strcmp(argv[1], "--client"))
		return run_client(argv[2], (pid_t)strtol(argv[3], NULL, 10));

	CHECK(realpath(argv[0], binary) != NULL);
	test_mkdtemp(tmp, sizeof(tmp), "mak4-task-port");

	CHECK(mak4_task_for_pid(0, &bad_t) == KERN_INVALID_ARGUMENT);
	CHECK(mak4_task_for_pid(-5, &bad_t) == KERN_INVALID_ARGUMENT);
	CHECK(mak4_task_for_pid(getpid(), NULL) == KERN_INVALID_ARGUMENT);
	CHECK(mach_port_get_refs(mach_task_self(), mach_task_self(),
	    MACH_PORT_RIGHT_SEND, &r0) == KERN_SUCCESS);
	CHECK(mak4_task_for_pid(getpid(), &self_t) == KERN_SUCCESS);
	CHECK(self_t == mach_task_self());
	CHECK(mach_port_get_refs(mach_task_self(), self_t,
	    MACH_PORT_RIGHT_SEND, &r1) == KERN_SUCCESS && r1 == r0 + 1);
	CHECK(mach_port_deallocate(mach_task_self(), self_t) == KERN_SUCCESS);
	CHECK(mach_port_get_refs(mach_task_self(), mach_task_self(),
	    MACH_PORT_RIGHT_SEND, &r2) == KERN_SUCCESS && r2 == r0);

	test_socket_paths(binary);
	test_allowlist(tmp, binary);

	hold_pid = spawn_hold(binary);

	missing_sock = test_aprintf("%s/missing.sock", tmp);
	CHECK(mak4_task_for_pid_at(missing_sock, hold_pid, &bad_t) ==
	    KERN_SUCCESS);
	CHECK(MACH_PORT_VALID(bad_t));
	CHECK(mach_port_deallocate(mach_task_self(), bad_t) == KERN_SUCCESS);
	bad_t = MACH_PORT_NULL;

	mock_sock = test_aprintf("%s/mock.sock", tmp);
	eof_sock = test_aprintf("%s/eof.sock", tmp);
	run_mock_once(eof_sock, MOCK_EOF, hold_pid, KERN_SUCCESS, 1);
	run_mock_once(mock_sock, MOCK_NOTSUP, hold_pid, KERN_SUCCESS, 1);
	run_mock_once(mock_sock, MOCK_FAILURE, hold_pid, KERN_FAILURE, 0);
	run_mock_once(mock_sock, MOCK_NO_ACCESS, hold_pid, KERN_NO_ACCESS, 0);
	run_mock_once(mock_sock, MOCK_ZERO_PORT, hold_pid, KERN_FAILURE, 0);

	/* Verify EOF on ping fails capability probe (older mak4-root). */
	{
		struct sockaddr_un sa;
		int p[2], s, c;
		char b;

		CHECK(pipe(p) == 0);
		child = fork();
		CHECK(child >= 0);
		if (child == 0) {
			close(p[0]);
			s = unix_sock(eof_sock, &sa);
			CHECK(s >= 0);
			unlink(eof_sock);
			CHECK(bind(s, (struct sockaddr *)&sa,
			    sizeof(sa)) == 0);
			CHECK(listen(s, 4) == 0);
			b = 'R';
			CHECK(write(p[1], &b, 1) == 1);
			close(p[1]);
			c = accept(s, NULL, NULL);
			if (c >= 0)
				close(c);
			close(s);
			_exit(0);
		}
		close(p[1]);
		CHECK(read(p[0], &b, 1) == 1 && b == 'R');
		close(p[0]);
		CHECK(ping_task_broker(eof_sock) != 0);
		CHECK(test_wait_pid(child) == 0);
	}

	broker_root = test_aprintf("%s/broker-root", tmp);
	empty_root = test_aprintf("%s/empty-root", tmp);
	test_mkdir_p(empty_root);
	client_link = test_aprintf("%s/build/mak4-inject", broker_root);
	test_symlink_tool(binary, client_link);

	deny_sock = test_aprintf("%s/deny.sock", tmp);
	broker_pid = spawn_broker(deny_sock, empty_root);
	CHECK(mak4_task_for_pid_at(deny_sock, hold_pid, &bad_t) ==
	    KERN_NO_ACCESS);
	CHECK(bad_t == MACH_PORT_NULL);
	stop_child(&broker_pid);

	ok_sock = test_aprintf("%s/broker.sock", tmp);
	broker_pid = spawn_broker(ok_sock, broker_root);
	CHECK(run(ok_sock, 0, NULL) == 0);
	CHECK(ping_task_broker(ok_sock) == 0);
	CHECK(mak4_task_for_pid_at(ok_sock, 1, &bad_t) ==
	    KERN_INVALID_ARGUMENT);
	CHECK(bad_t == MACH_PORT_NULL);

	child = fork();
	CHECK(child >= 0);
	if (child == 0) {
		execl(client_link, client_link, "--client", ok_sock,
		    test_aprintf("%d", (int)hold_pid), (char *)NULL);
		_exit(127);
	}
	CHECK(test_wait_pid(child) == 0);
	stop_child(&broker_pid);

	if (argc >= 2 && argv[1][0])
		test_real_daemon(argv[1], tmp, broker_root);

	stop_child(&hold_pid);
	test_rmtree(tmp);
	free(broker_root);
	free(empty_root);
	free(client_link);
	free(ok_sock);
	free(deny_sock);
	free(missing_sock);
	free(mock_sock);
	free(eof_sock);
	puts("PASS: mak4-root task-port broker, allowlist, capability ping, "
	    "and single-instance cleanup");
	return 0;
}
