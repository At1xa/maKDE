#define TEST_MACH
#include "helpers.h"
#include <pwd.h>
#include <sys/event.h>

static char test_fake_home[PATH_MAX];
static struct passwd *test_getpwuid(uid_t uid);

#define getpwuid test_getpwuid
#define main mkd_root_main
#include "../src/root.c"
#undef main
#undef getpwuid

#include <poll.h>

static struct passwd *
test_getpwuid(uid_t uid)
{
	static struct passwd fake_pw;

	if (test_fake_home[0]) {
		memset(&fake_pw, 0, sizeof(fake_pw));
		fake_pw.pw_uid = uid;
		fake_pw.pw_dir = test_fake_home;
		return &fake_pw;
	}
	return getpwuid(uid);
}

enum {
	MOCK_EOF,
	MOCK_NOTSUP,
	MOCK_FAILURE,
	MOCK_NO_ACCESS,
	MOCK_ZERO_PORT,
	MOCK_PING_EOF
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

	CHECK(mkd_task_for_pid_at(sock, target, &t1) == KERN_SUCCESS);
	CHECK(MACH_PORT_VALID(t1));
	CHECK(pid_for_task(t1, &got) == KERN_SUCCESS && got == target);
	CHECK(mach_port_get_refs(mach_task_self(), t1, MACH_PORT_RIGHT_SEND,
	                         &r1) == KERN_SUCCESS);
	CHECK(mkd_task_for_pid_at(sock, target, &t2) == KERN_SUCCESS);
	CHECK(t2 == t1);
	CHECK(mach_port_get_refs(mach_task_self(), t1, MACH_PORT_RIGHT_SEND,
	                         &r2) == KERN_SUCCESS &&
	      r2 == r1 + 1);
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
		if (poll(&pfd, 1, 100) <= 0 || (c = accept(s, NULL, NULL)) < 0)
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

struct mock_srv_ctx {
	int srv_fd;
	int nmodes;
	const int *modes;
};

static void *
mock_socket_thread(void *arg)
{
	struct mock_srv_ctx *m = arg;
	struct mkd_task_req req;
	struct mkd_task_rep rep;
	int i;

	for (i = 0; i < m->nmodes; i++) {
		int mode = m->modes[i];
		int c = accept(m->srv_fd, NULL, NULL);

		if (c < 0)
			break;
		if (mode != MOCK_EOF && mode != MOCK_PING_EOF) {
			CHECK(fullio(c, &req, sizeof(req), 0) == 0);
			CHECK(req.magic == MKD_ROOT_TASK_MAGIC);
			rep.kr = mode == MOCK_NOTSUP    ? KERN_NOT_SUPPORTED :
			         mode == MOCK_FAILURE   ? KERN_FAILURE :
			         mode == MOCK_NO_ACCESS ? KERN_NO_ACCESS :
			                                  KERN_SUCCESS;
			rep.port = 0;
			(void)fullio(c, &rep, sizeof(rep), 1);
		}
		close(c);
	}
	return NULL;
}

static void
run_mock_socket_suite(const char *sock_path, pid_t target)
{
	static const int modes[6] = {
		MOCK_EOF,       MOCK_NOTSUP,    MOCK_FAILURE,
		MOCK_NO_ACCESS, MOCK_ZERO_PORT, MOCK_PING_EOF,
	};
	static const kern_return_t want_kr[5] = {
		KERN_SUCCESS,   KERN_SUCCESS, KERN_FAILURE,
		KERN_NO_ACCESS, KERN_FAILURE,
	};
	static const int want_task[5] = { 1, 1, 0, 0, 0 };
	struct sockaddr_un sa;
	struct mock_srv_ctx ctx;
	pthread_t th;
	int s, i;

	s = unix_sock(sock_path, &sa);
	CHECK(s >= 0);
	unlink(sock_path);
	CHECK(bind(s, (struct sockaddr *)&sa, sizeof(sa)) == 0);
	CHECK(listen(s, 8) == 0);
	ctx.srv_fd = s;
	ctx.nmodes = 6;
	ctx.modes = modes;
	CHECK(pthread_create(&th, NULL, mock_socket_thread, &ctx) == 0);

	for (i = 0; i < 5; i++) {
		task_t task = MACH_PORT_NULL;
		pid_t got = 0;

		CHECK(mkd_task_for_pid_at(sock_path, target, &task) ==
		      want_kr[i]);
		if (want_task[i]) {
			CHECK(MACH_PORT_VALID(task));
			CHECK(pid_for_task(task, &got) == KERN_SUCCESS &&
			      got == target);
			CHECK(mach_port_deallocate(mach_task_self(), task) ==
			      KERN_SUCCESS);
		} else {
			CHECK(task == MACH_PORT_NULL);
		}
	}
	/* 6th connection: EOF on ping fails capability probe (older mkd-root).
	 */
	CHECK(ping_task_broker(sock_path) != 0);

	CHECK(pthread_join(th, NULL) == 0);
	close(s);
	unlink(sock_path);
}

static void
test_socket_paths(const char *binary)
{
	char sock[PATH_MAX], want[PATH_MAX];

	(void)binary;
	CHECK(setenv("MKD_ROOT_SOCKET", "/tmp/custom-mkd.sock", 1) == 0);
	CHECK(mkd_root_socket_path(sock, sizeof(sock)) == 0);
	CHECK(!strcmp(sock, "/tmp/custom-mkd.sock"));
	CHECK(unsetenv("MKD_ROOT_SOCKET") == 0);

	snprintf(want, sizeof(want), "/var/run/makde/%d.sock", (int)getuid());
	CHECK(setenv("MKD_ROOT", "/tmp/test-mkd-root", 1) == 0);
	CHECK(mkd_root_socket_path(sock, sizeof(sock)) == 0);
	CHECK(!strcmp(sock, want));
	CHECK(unsetenv("MKD_ROOT") == 0);

	CHECK(mkd_root_socket_path(sock, sizeof(sock)) == 0);
	CHECK(!strcmp(sock, want));
}

static void
test_allowlist(const char *tmp, const char *binary)
{
	static const char *const allowed_cmds[] = {
		"build/mkd-inject",     "build/mkd-reclaim",
		"build/window-buttons", "build/menubar-status",
		"build/panel-items",
	};
	char *allow_root, *ws_bin, *other_bin, *link_path, *trav_path;
	char *out_mk, *out_mc, *out_ws, *dev_tmp, *dev_mk, *dev_mc;
	char *dev_ws, *dev_inj, *rt_ok, *rt_rdy, *rt_ws, *rt_upper, *rt_short;
	char *sym_file;
	size_t i;

	owner = getuid();
	/* Point getpwuid() at an isolated temp home; NEVER touch real ~/. */
	CHECK(snprintf(test_fake_home, sizeof(test_fake_home), "%s/fake-home",
	               tmp) < (int)sizeof(test_fake_home));
	test_mkdir_p(test_fake_home);
	CHECK(chmod(test_fake_home, 0755) == 0);

	allow_root = test_aprintf("%s/allow-root", tmp);
	ws_bin = test_aprintf("%s/build/mkd-windowserver", allow_root);
	other_bin = test_aprintf("%s/other-bin", tmp);
	test_write_exec(ws_bin, "#!/usr/bin/env luajit\n");
	test_write_exec(other_bin, "#!/usr/bin/env luajit\n");

	root = allow_root;
	CHECK(permitted(ws_bin));
	CHECK(!mkd_root_task_permitted(allow_root, ws_bin));
	CHECK(!mkd_root_task_permitted(allow_root, other_bin));
	CHECK(!mkd_root_task_permitted(allow_root, "/no/such/binary"));

	/* Traversal out of allow_root via ../ is rejected. */
	trav_path = test_aprintf("%s/build/../../other-bin", allow_root);
	CHECK(!permitted(trav_path) &&
	      !mkd_root_task_permitted(allow_root, trav_path));
	free(trav_path);

	for (i = 0; i < TEST_LEN(allowed_cmds); i++) {
		link_path = test_aprintf("%s/%s", allow_root, allowed_cmds[i]);
		test_symlink_tool(binary, link_path);
		CHECK(mkd_root_task_permitted(allow_root, link_path));
		CHECK(mkd_root_task_permitted(allow_root, binary));
		CHECK(!permitted(link_path));
		unlink(link_path);
		free(link_path);
	}

	/* Dev checkout outside fake_home is rejected. */
	out_mk = test_aprintf("%s/outside-dev/Makefile", tmp);
	out_mc = test_aprintf("%s/outside-dev/src/mkd.c", tmp);
	out_ws = test_aprintf("%s/outside-dev/build/mkd-windowserver", tmp);
	test_write_text(out_mk, "all:\n");
	test_write_text(out_mc, "int main(void) { return 0; }\n");
	test_write_exec(out_ws, "#!/usr/bin/env luajit\n");
	CHECK(!permitted(out_ws));
	free(out_mk);
	free(out_mc);
	free(out_ws);

	/* Dev checkout inside isolated fake_home + symlink-escape & perm
	 * matrix. */
	dev_tmp = test_aprintf("%s/dev-repo", test_fake_home);
	dev_mk = test_aprintf("%s/Makefile", dev_tmp);
	dev_mc = test_aprintf("%s/src/mkd.c", dev_tmp);
	dev_ws = test_aprintf("%s/build/mkd-windowserver", dev_tmp);
	dev_inj = test_aprintf("%s/build/mkd-inject", dev_tmp);
	test_write_text(dev_mk, "all:\n");
	test_write_text(dev_mc, "int main(void) { return 0; }\n");
	test_write_exec(dev_ws, "#!/usr/bin/env luajit\n");
	test_write_exec(dev_inj, "#!/usr/bin/env luajit\n");

	CHECK(permitted(dev_ws));
	CHECK(!mkd_root_task_permitted(allow_root, dev_ws));
	CHECK(mkd_root_task_permitted(allow_root, dev_inj));
	CHECK(!permitted(dev_inj));

	/* Symlink escape: dev binary pointing outside fake_home rejected. */
	CHECK(unlink(dev_ws) == 0 && symlink(other_bin, dev_ws) == 0);
	CHECK(!permitted(dev_ws));
	CHECK(unlink(dev_ws) == 0);
	test_write_exec(dev_ws, "#!/usr/bin/env luajit\n");

	/* Symlinked Makefile or src/mkd.c rejected by owned_safe(S_IFREG). */
	sym_file = test_aprintf("%s/real-mk", tmp);
	test_write_text(sym_file, "all:\n");
	CHECK(unlink(dev_mk) == 0 && symlink(sym_file, dev_mk) == 0);
	CHECK(!permitted(dev_ws));
	CHECK(!mkd_root_task_permitted(allow_root, dev_inj));
	CHECK(unlink(dev_mk) == 0);
	test_write_text(dev_mk, "all:\n");

	CHECK(unlink(dev_mc) == 0 && symlink(sym_file, dev_mc) == 0);
	CHECK(!permitted(dev_ws));
	CHECK(!mkd_root_task_permitted(allow_root, dev_inj));
	CHECK(unlink(dev_mc) == 0);
	test_write_text(dev_mc, "int main(void) { return 0; }\n");

	/* Group-writable checkout dir rejected by owned_safe (!0022). */
	CHECK(chmod(dev_tmp, 0775) == 0);
	CHECK(!permitted(dev_ws));
	CHECK(chmod(dev_tmp, 0755) == 0 && permitted(dev_ws));

	/* Runtime cache allowlist + symlink escape + hash validation matrix.
	 */
	rt_ok = test_aprintf(
		"%s/Library/Caches/makde/runtime-0123456789abcdef",
		test_fake_home);
	rt_rdy = test_aprintf("%s/.ready", rt_ok);
	rt_ws = test_aprintf("%s/build/mkd-windowserver", rt_ok);
	test_write_text(rt_rdy, "ok\n");
	test_write_exec(rt_ws, "#!/usr/bin/env luajit\n");
	CHECK(permitted(rt_ws));

	/* Symlinked .ready rejected. */
	CHECK(unlink(rt_rdy) == 0 && symlink(sym_file, rt_rdy) == 0);
	CHECK(!permitted(rt_ws));
	CHECK(unlink(rt_rdy) == 0);
	test_write_text(rt_rdy, "ok\n");

	/* Symlinked runtime binary escaping outside cache rejected. */
	CHECK(unlink(rt_ws) == 0 && symlink(other_bin, rt_ws) == 0);
	CHECK(!permitted(rt_ws));

	/* Invalid runtime hash formats (uppercase / short) rejected. */
	rt_upper = test_aprintf("%s/Library/Caches/makde/"
	                        "runtime-0123456789ABCDEF/build/"
	                        "mkd-windowserver",
	                        test_fake_home);
	test_write_textf(test_fake_home,
	                 "Library/Caches/makde/runtime-0123456789ABCDEF/"
	                 ".ready",
	                 "ok\n");
	test_write_exec(rt_upper, "#!/usr/bin/env luajit\n");
	CHECK(!permitted(rt_upper));

	rt_short = test_aprintf("%s/Library/Caches/makde/"
	                        "runtime-0123456789abcde/build/"
	                        "mkd-windowserver",
	                        test_fake_home);
	test_write_textf(test_fake_home,
	                 "Library/Caches/makde/runtime-0123456789abcde/.ready",
	                 "ok\n");
	test_write_exec(rt_short, "#!/usr/bin/env luajit\n");
	CHECK(!permitted(rt_short));

	test_fake_home[0] = '\0';
	free(sym_file);
	free(rt_ok);
	free(rt_rdy);
	free(rt_ws);
	free(rt_upper);
	free(rt_short);
	free(dev_tmp);
	free(dev_mk);
	free(dev_mc);
	free(dev_ws);
	free(dev_inj);
	free(allow_root);
	free(ws_bin);
	free(other_bin);
}

static void
wait_pid_exit_kqueue(pid_t pid)
{
	struct kevent ev, out;
	struct timespec ts = { 2, 0 };
	int kq = kqueue(), rc;

	CHECK(kq >= 0);
	EV_SET(&ev, (uintptr_t)pid, EVFILT_PROC, EV_ADD | EV_ONESHOT,
	       NOTE_EXIT, 0, NULL);
	rc = kevent(kq, &ev, 1, NULL, 0, NULL);
	CHECK(kill(pid, SIGTERM) == 0 || errno == ESRCH);
	if (rc == 0) {
		do {
			rc = kevent(kq, NULL, 0, &out, 1, &ts);
		} while (rc < 0 && errno == EINTR);
		CHECK(rc == 1 && (out.fflags & NOTE_EXIT));
	} else {
		CHECK(errno == ESRCH);
	}
	close(kq);
	CHECK(kill(pid, 0) < 0 && errno == ESRCH);
}

static void
test_real_daemon(const char *daemon_bin, const char *tmp,
                 const char *broker_root)
{
	char *sock, *pidf, *text;
	char uid_arg[32];
	pid_t p1 = 0, p2 = 0, child;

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

	wait_pid_exit_kqueue(p2);
	daemon_pid = 0;
	free(sock);
	free(pidf);
}

int
main(int argc, char **argv)
{
	char tmp[PATH_MAX], binary[PATH_MAX];
	char *broker_root, *empty_root, *client_link;
	char *ok_sock, *deny_sock, *missing_sock, *mock_sock;
	task_t self_t = MACH_PORT_NULL, bad_t = MACH_PORT_NULL;
	mach_port_urefs_t r0 = 0, r1 = 0, r2 = 0;
	pid_t child;

	if (argc == 3 && !strcmp(argv[1], "--hold"))
		return run_hold(atoi(argv[2]));
	if (argc == 4 && !strcmp(argv[1], "--client"))
		return run_client(argv[2], (pid_t)strtol(argv[3], NULL, 10));

	CHECK(realpath(argv[0], binary) != NULL);
	test_mkdtemp(tmp, sizeof(tmp), "mkd-task-port");

	CHECK(mkd_task_for_pid(0, &bad_t) == KERN_INVALID_ARGUMENT);
	CHECK(mkd_task_for_pid(-5, &bad_t) == KERN_INVALID_ARGUMENT);
	CHECK(mkd_task_for_pid(getpid(), NULL) == KERN_INVALID_ARGUMENT);
	CHECK(mach_port_get_refs(mach_task_self(), mach_task_self(),
	                         MACH_PORT_RIGHT_SEND, &r0) == KERN_SUCCESS);
	CHECK(mkd_task_for_pid(getpid(), &self_t) == KERN_SUCCESS);
	CHECK(self_t == mach_task_self());
	CHECK(mach_port_get_refs(mach_task_self(), self_t,
	                         MACH_PORT_RIGHT_SEND, &r1) == KERN_SUCCESS &&
	      r1 == r0 + 1);
	CHECK(mach_port_deallocate(mach_task_self(), self_t) == KERN_SUCCESS);
	CHECK(mach_port_get_refs(mach_task_self(), mach_task_self(),
	                         MACH_PORT_RIGHT_SEND, &r2) == KERN_SUCCESS &&
	      r2 == r0);

	test_socket_paths(binary);
	test_allowlist(tmp, binary);

	hold_pid = spawn_hold(binary);

	missing_sock = test_aprintf("%s/missing.sock", tmp);
	CHECK(mkd_task_for_pid_at(missing_sock, hold_pid, &bad_t) ==
	      KERN_SUCCESS);
	CHECK(MACH_PORT_VALID(bad_t));
	CHECK(mach_port_deallocate(mach_task_self(), bad_t) == KERN_SUCCESS);
	bad_t = MACH_PORT_NULL;

	mock_sock = test_aprintf("%s/mock.sock", tmp);
	run_mock_socket_suite(mock_sock, hold_pid);

	broker_root = test_aprintf("%s/broker-root", tmp);
	empty_root = test_aprintf("%s/empty-root", tmp);
	test_mkdir_p(empty_root);
	client_link = test_aprintf("%s/build/mkd-inject", broker_root);
	test_symlink_tool(binary, client_link);

	deny_sock = test_aprintf("%s/deny.sock", tmp);
	broker_pid = spawn_broker(deny_sock, empty_root);
	CHECK(mkd_task_for_pid_at(deny_sock, hold_pid, &bad_t) ==
	      KERN_NO_ACCESS);
	CHECK(bad_t == MACH_PORT_NULL);
	stop_child(&broker_pid);

	ok_sock = test_aprintf("%s/broker.sock", tmp);
	broker_pid = spawn_broker(ok_sock, broker_root);
	CHECK(run(ok_sock, 0, NULL) == 0);
	CHECK(ping_task_broker(ok_sock) == 0);
	CHECK(mkd_task_for_pid_at(ok_sock, 1, &bad_t) ==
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
	puts("PASS: mkd-root task-port broker, symlink-escape allowlist, "
	     "pthread mock suite, kqueue exit wait and single-instance "
	     "cleanup");
	return 0;
}
