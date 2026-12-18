#define TEST_FOUNDATION
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include "helpers.h"
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>

#include "../src/objc.h"
#include "../src/panel/owner-watch.h"
#include "../src/panel/process.h"
#include "../src/panel/status-launch.h"
#include "../src/panel/status-record.h"
#include "../src/panel/status-startup.h"

#define main session_main
#include "../src/panel/session.c"
#undef main

/* --- Status launch & owner watch suite --- */

static int
exists(const char *root, const char *name)
{
	char *p = test_aprintf("%s/%s", root, name);
	int ok = test_exists(p);

	free(p);
	return ok;
}

struct file_wait {
	const char *root;
	const char *name;
};

static int
file_ready(void *ctx)
{
	struct file_wait *w = ctx;

	return exists(w->root, w->name);
}

struct call_state {
	unsigned calls;
	int success;
};

struct count_wait {
	struct call_state *st;
	unsigned want;
};

static int
count_ready(void *ctx)
{
	struct count_wait *w = ctx;

	return w->st->calls == w->want;
}

struct stop_state {
	struct mkd_status_launches *current;
};

static int
stopped_ready(void *ctx)
{
	struct stop_state *st = ctx;

	return st->current == NULL;
}

static void
clear_files(const char *root)
{
	static const char *const names[] = { "status.started", "status.done",
	                                     "state/status.pids", "fail",
	                                     "gate" };
	size_t i;

	for (i = 0; i < TEST_LEN(names); i++) {
		char *p = test_aprintf("%s/%s", root, names[i]);

		unlink(p);
		free(p);
	}
}

static void
release_gate(const char *root)
{
	char *p = test_aprintf("%s/gate", root);
	int fd = open(p, O_WRONLY | O_NONBLOCK);

	free(p);
	/* Stopping runs no run loop, so the gate opens before it. */
	CHECK(fd >= 0 && write(fd, "x", 1) == 1 && close(fd) == 0);
}

static void
make_gate(const char *root)
{
	char *p = test_aprintf("%s/gate", root);

	CHECK(mkfifo(p, 0600) == 0);
	free(p);
}

static void
test_watch(void)
{
	struct call_state state = { 0 }, *observed = &state;
	struct count_wait wait = { &state, 1 };
	struct mkd_owner_watch *watch;
	int gate[2], status;
	pid_t wchild;

	CHECK(!pipe(gate));
	wchild = fork();
	CHECK(wchild >= 0);
	if (!wchild) {
		char byte;

		close(gate[1]);
		_exit(read(gate[0], &byte, 1) != 0);
	}
	close(gate[0]);
	watch = mkd_owner_watch_update(
		NULL, wchild, ^(const struct mkd_owner_watch *current) {
		  observed->calls++;
		  observed->success = current != NULL;
		  test_runloop_signal();
		});
	CHECK(watch);
	CHECK(mkd_owner_watch_update(watch, wchild,
	                             ^(const struct mkd_owner_watch *current) {
				       (void)current;
				       CHECK(0);
				     }) == watch);
	close(gate[1]);
	CHECK(test_drain_runloop_until(count_ready, &wait, 5) &&
	      state.success);
	mkd_owner_watch_stop(watch);
	CHECK(waitpid(wchild, &status, 0) == wchild && status == 0);
}

/* Exhaustive token-parser fuzzing for status-startup.h. */
static void
test_startup(void)
{
	static const char *const bad_tokens[] = {
		"0.123",
		"00.1",
		"-1.123",
		"+1.123",
		" 1.123",
		"\t1.123",
		".123",
		"a.123",
		"123",
		"123.",
		"123.0",
		"123.000000",
		"123.-1",
		"123.+2",
		"123. 1",
		"123.a",
		"3.1x",
		"3.1 ",
		"3.1\n",
		"3.1.2",
		"3.+2",
		"3.18446744073709551616",
		"3.999999999999999999999999999",
		"2147483648.1",
		"999999999999999999999.1",
		"1..2",
		"1,2"
	};
	struct mkd_status_startup startup;
	char token[160], want_notice[128], pad[100];
	uint64_t birth = mkd_status_owner_birth(getpid());
	size_t i;

	CHECK(birth);
	CHECK(mkd_status_owner_birth(0) == 0 &&
	      mkd_status_owner_birth(-1) == 0);

	CHECK(mkd_status_startup_begin(&startup, NULL) && !startup.pending &&
	      !startup.controller && !startup.notice[0]);
	CHECK(mkd_status_startup_begin(&startup, "") && !startup.pending &&
	      !startup.controller && !startup.notice[0]);

	for (i = 0; i < TEST_LEN(bad_tokens); i++) {
		startup.pending = 1;
		startup.controller = 99;
		CHECK(!mkd_status_startup_begin(&startup, bad_tokens[i]));
		CHECK(!startup.pending && !startup.controller &&
		      !startup.notice[0]);
	}

	memset(pad, '0', sizeof(pad) - 1);
	pad[sizeof(pad) - 1] = '\0';
	snprintf(token, sizeof(token), "%d.%s%llu", getpid(), pad,
	         (unsigned long long)birth);
	CHECK(!mkd_status_startup_begin(&startup, token) && !startup.pending &&
	      !startup.notice[0]);

	snprintf(token, sizeof(token), "%d.%llu", getpid(),
	         (unsigned long long)birth + 1);
	CHECK(mkd_status_startup_begin(&startup, token) && !startup.pending);
	CHECK(mkd_status_startup_begin(&startup,
	                               "2147483647.18446744073709551615") &&
	      !startup.pending);

	snprintf(token, sizeof(token), "%d.%llu", getpid(),
	         (unsigned long long)birth);
	snprintf(want_notice, sizeof(want_notice),
	         "org.makde.panel.status-setup.%s", token);
	CHECK(mkd_status_startup_begin(&startup, token));
	CHECK(mkd_status_startup_pending(&startup) &&
	      startup.controller == getpid() &&
	      !strcmp(startup.notice, want_notice));
	CHECK(mkd_status_startup_finish(&startup) &&
	      !mkd_status_startup_pending(&startup) &&
	      !mkd_status_startup_finish(&startup));
}

/* Exhaustive edge-case fuzzing for status-record.h. */
static void
test_records(const char *rpath, const char *dir)
{
	static const struct {
		const char *in;
		pid_t pid;
		const char *want;
	} cases[] = {
		{ "", 42, "" },
		{ "42", 42, "" },
		{ "42\n", 42, "" },
		{ "42\n42\n42", 42, "" },
		{ "42\n420\n42 invalid\n42\n3\n42", 42,
		  "420\n42 invalid\n3\n" },
		{ "42 \n42\r\n-42\n\n42\n0\n9999999999999999999999\nabc\n", 42,
		  "42 \n42\r\n-42\n\n0\n9999999999999999999999\nabc\n" },
		{ "1\n2147483647\n2\n", INT_MAX, "1\n2\n" },
		{ " 42\n+42\n042\n420\n", 42, "420\n" },
		{ "7\n8\n9\n", 42, "7\n8\n9\n" }
	};
	char data[256];
	size_t i;

	CHECK(mkd_status_record_forget(rpath, 42) == 0);
	CHECK(mkd_status_record_forget(dir, 42) == -1);

	for (i = 0; i < TEST_LEN(cases); i++) {
		test_write_text(rpath, cases[i].in);
		CHECK(mkd_status_record_forget(rpath, cases[i].pid) == 0);
		test_read_buf(rpath, data, sizeof(data));
		CHECK(!strcmp(data, cases[i].want));
		CHECK(mkd_status_record_forget(rpath, cases[i].pid) == 0);
		test_read_buf(rpath, data, sizeof(data));
		CHECK(!strcmp(data, cases[i].want));
	}
	CHECK(!unlink(rpath));
}

static void
run_status_launch_suite(void)
{
	char root[PATH_MAX], cwd[PATH_MAX];
	char *state, *record, *executable, *tool, *absent;
	struct mkd_status_launches *launches;
	struct call_state st = { 0, -1 };
	struct file_wait fw;
	struct count_wait cw;
	struct stop_state sst, *stop_st = &sst;
	struct call_state *calls = &st;
	void *pool = objc_autoreleasePoolPush();
	id directory, records;
	void (^finished)(int) = ^(int success) {
	  calls->calls++;
	  calls->success = success;
	  test_runloop_signal();
	};
	void (^shutdown)(int) = ^(int success) {
	  CHECK(success && stop_st->current);
	  mkd_status_launches_stop(stop_st->current);
	  stop_st->current = NULL;
	  test_runloop_signal();
	};

	test_mkdtemp(root, sizeof(root), "mkd-status-launch");
	CHECK(getcwd(cwd, sizeof(cwd)) != NULL);
	state = test_aprintf("%s/state", root);
	record = test_aprintf("%s/status.pids", state);
	executable = test_aprintf("%s/build/process-lifecycle-fixture", cwd);
	tool = test_aprintf("%s/build/menubar-status", root);
	absent = test_aprintf("%s/absent", root);

	test_mkdir_p(state);
	test_startup();
	test_records(record, state);
	test_watch();
	directory = STR(root);
	records = STR(state);
	test_symlink_tool(executable, tool);

	launches = mkd_status_launches_create();
	make_gate(root);
	CHECK(launches &&
	      mkd_status_launch(launches, directory, records, getpid(),
	                        finished) &&
	      exists(state, "status.pids"));
	fw = (struct file_wait){ root, "status.started" };
	CHECK(test_pump_runloop_until(file_ready, &fw, 5));
	release_gate(root);
	mkd_status_launches_stop(launches);
	CHECK(!st.calls && exists(root, "status.done"));
	clear_files(root);

	launches = mkd_status_launches_create();
	CHECK(mkd_status_launch(launches, directory, records, getpid(),
	                        finished));
	cw = (struct count_wait){ &st, 1 };
	CHECK(test_drain_runloop_until(count_ready, &cw, 5));
	CHECK(st.success == 1 && exists(state, "status.pids"));
	mkd_status_launches_stop(launches);
	clear_files(root);

	test_write_textf(root, "fail", "fail");
	launches = mkd_status_launches_create();
	CHECK(mkd_status_launch(launches, directory, records, getpid(),
	                        finished));
	cw = (struct count_wait){ &st, 2 };
	CHECK(test_drain_runloop_until(count_ready, &cw, 5));
	CHECK(st.success == 0);
	mkd_status_launches_stop(launches);
	clear_files(root);

	launches = mkd_status_launches_create();
	CHECK(mkd_status_launch(launches, directory, records, getpid(),
	                        finished));
	cw = (struct count_wait){ &st, 3 };
	CHECK(test_drain_runloop_until(count_ready, &cw, 5));
	CHECK(st.success == 1 && exists(root, "status.done"));
	mkd_status_launches_stop(launches);
	clear_files(root);

	sst.current = mkd_status_launches_create();
	CHECK(mkd_status_launch(sst.current, directory, records, getpid(),
	                        shutdown));
	CHECK(mkd_status_launch(sst.current, directory, records, getpid(),
	                        shutdown));
	CHECK(test_drain_runloop_until(stopped_ready, &sst, 5));
	clear_files(root);

	launches = mkd_status_launches_create();
	CHECK(!mkd_status_launch(launches, directory, STR(absent), getpid(),
	                         finished));
	mkd_status_launches_stop(launches);
	CHECK(!exists(root, "status.started") && !test_exists(record));

	test_rmtree(root);
	free(state);
	free(record);
	free(executable);
	free(tool);
	free(absent);
	objc_autoreleasePoolPop(pool);
	puts("PASS: startup/record token fuzzing, pending status launch, "
	     "shutdown drain and failure recovery");
}

/* --- Panel process & session guard suite --- */

static char path[] = "/tmp/mkd-panel-process.XXXXXX";
static char log_path[96], gate_fifo[96], delay_fifo[96], guard_dir[PATH_MAX];
static pid_t child, listener, owner_pid;

static void
cleanup(void)
{
	if (getpid() != owner_pid)
		return;
	if (child > 0) {
		kill(child, SIGKILL);
		waitpid(child, NULL, 0);
	}
	if (listener > 0) {
		kill(listener, SIGKILL);
		waitpid(listener, NULL, 0);
	}
	unlink(path);
	unlink(log_path);
	unlink(gate_fifo);
	unlink(delay_fifo);
	if (guard_dir[0])
		test_rmtree(guard_dir);
}

static pid_t
logged_pid(void)
{
	char buf[8192];
	char *p;

	test_read_buf(log_path, buf, sizeof(buf));
	p = strstr(buf, "pid=");
	return p ? (pid_t)atoi(p + 4) : 0;
}

static pid_t
spawn(char **argv, int timeout, int serving)
{
	return mkd_panel_spawn(path, log_path, argv, timeout, serving);
}

static int
wait_fd_read(int fd, char *buf, size_t cap, int timeout_ms)
{
	struct pollfd pfd = { fd, POLLIN, 0 };
	size_t off = 0;

	while (off + 1 < cap) {
		int r = poll(&pfd, 1, timeout_ms);
		ssize_t n;

		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			break;
		n = read(fd, buf + off, cap - 1 - off);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			break;
		off += (size_t)n;
		if (memchr(buf, '\n', off))
			break;
	}
	while (off > 0 && buf[off - 1] == '\n')
		off--;
	buf[off] = '\0';
	return (int)off;
}

static void
test_recorded_target_boundaries(pid_t live_child)
{
	char long_line[260], over_start[128], raw[64];
	static const char *const bad_lines[] = {
		"",
		"\n",
		"malformed\n",
		"0 invalid\n",
		"1 invalid\n",
		"-1 Mon Jan 1 00:00:00 2026\n",
		"+42 Mon Jan 1 00:00:00 2026\n",
		" 42 Mon Jan 1 00:00:00 2026\n",
		"2147483648 Mon Jan 1 00:00:00 2026\n",
		"99999999999999999999999999 Mon Jan 1 00:00:00 2026\n",
		"42",
		"42 ",
		"42 \n",
		"42 Mon Jan 1 00:00:00 2026\nextra\n",
		"42\tMon Jan 1 00:00:00 2026\n",
	};
	size_t i;

	for (i = 0; i < TEST_LEN(bad_lines); i++) {
		test_write_text(path, bad_lines[i]);
		CHECK(mkd_panel_alive(path) == 0);
	}
	snprintf(raw, sizeof(raw), "%d Mon Jan 1 00:00:00 2026\n",
	         (int)live_child);
	raw[3] = '\0';
	test_write_bytes(path, raw, 24, 0600);
	CHECK(mkd_panel_alive(path) == 0);

	memset(long_line, 'a', sizeof(long_line));
	memcpy(long_line, "42 ", 3);
	test_write_bytes(path, long_line, 256, 0600);
	CHECK(mkd_panel_alive(path) == 0);

	snprintf(over_start, sizeof(over_start), "%d ", (int)live_child);
	memset(over_start + strlen(over_start), 'x', 70);
	over_start[strlen(over_start) + 70] = '\0';
	test_write_text(path, over_start);
	CHECK(mkd_panel_alive(path) == 0);

	snprintf(raw, sizeof(raw), "%d wrong start time\n", (int)live_child);
	test_write_text(path, raw);
	CHECK(mkd_panel_alive(path) == 0 &&
	      mkd_panel_stop_grace(path, 0, 10) == 0 &&
	      access(path, F_OK) < 0 && kill(live_child, 0) == 0);
	puts("PASS: recorded_target boundary parser matrix and mismatched "
	     "birth time");
}

static pid_t
spawn_guarded(const char *helper, const char *fixture, const char *guard_arg,
              const char *host_fifo, const char *restore_out,
              const char *restore_fifo, const char *startup_val,
              const char *pidfile_val, int *death_rfd, pid_t *host_pid_out)
{
	int dpipe[2], hfd;
	pid_t sup;
	char buf[64];

	CHECK(pipe(dpipe) == 0);
	hfd = open(host_fifo, O_RDWR | O_NONBLOCK);
	CHECK(hfd >= 0);
	sup = fork();
	CHECK(sup >= 0);
	if (sup == 0) {
		int nullfd = open("/dev/null", O_RDWR);

		close(dpipe[0]);
		close(hfd);
		if (nullfd >= 0) {
			dup2(nullfd, 0);
			dup2(nullfd, 1);
			dup2(nullfd, 2);
			close(nullfd);
		}
		setenv("MKD_PANEL_RESTORE", fixture, 1);
		setenv("MKD_RESTORE_OUT", restore_out, 1);
		setenv("MKD_RESTORE_FIFO", restore_fifo, 1);
		if (startup_val)
			setenv("MKD_PANEL_STARTUP", startup_val, 1);
		else
			unsetenv("MKD_PANEL_STARTUP");
		if (pidfile_val)
			setenv("MKD_PANEL_PIDFILE", pidfile_val, 1);
		else
			unsetenv("MKD_PANEL_PIDFILE");
		execl(helper, helper, guard_arg, fixture, "guard-host",
		      host_fifo, (char *)NULL);
		_exit(127);
	}
	close(dpipe[1]);
	CHECK(wait_fd_read(hfd, buf, sizeof(buf), 2000) > 0);
	close(hfd);
	*host_pid_out = (pid_t)atoi(buf);
	CHECK(*host_pid_out > 0);
	*death_rfd = dpipe[0];
	return sup;
}

static void
test_panel_guard(const char *helper, const char *fixture)
{
	static const char *const bad_modules[] = {
		"",
		"-",
		"-panel",
		".",
		"..",
		"a/b",
		"a b",
		"a\tb",
		"a\nb",
		("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
		 "aaaaaaaaaa"),
	};
	char ok63[64], host_fifo[PATH_MAX], restore_fifo[PATH_MAX];
	char restore_out[PATH_MAX], pidfile[PATH_MAX], got[128], pbuf[32];
	int rfd, dfd, st;
	pid_t sup, g_host;
	size_t i;

	test_mkdtemp(guard_dir, sizeof(guard_dir), "mkd-guard-c");
	snprintf(host_fifo, sizeof(host_fifo), "%s/host.fifo", guard_dir);
	snprintf(restore_fifo, sizeof(restore_fifo), "%s/restore.fifo",
	         guard_dir);
	snprintf(restore_out, sizeof(restore_out), "%s/restored", guard_dir);
	snprintf(pidfile, sizeof(pidfile), "%s/host.pid", guard_dir);
	CHECK(mkfifo(host_fifo, 0600) == 0 && mkfifo(restore_fifo, 0600) == 0);

	/* Direct --restore-probe CLI check. */
	{
		pid_t pr = fork();

		CHECK(pr >= 0);
		if (pr == 0) {
			unsetenv("MKD_RESTORE_OUT");
			unsetenv("MKD_RESTORE_FIFO");
			execl(fixture, fixture, "--restore-probe", restore_out,
			      "-p", "0", (char *)NULL);
			_exit(127);
		}
		CHECK(test_wait_pid(pr) == 0);
		test_read_buf(restore_out, got, sizeof(got));
		CHECK(!strcmp(got, "-p 0"));
		unlink(restore_out);
	}

	/* In-process valid_module() rejection table + 63-char boundary (0
	 * forks). */
	for (i = 0; i < TEST_LEN(bad_modules); i++)
		CHECK(!valid_module(bad_modules[i]));
	memset(ok63, 'a', 63);
	ok63[63] = '\0';
	CHECK(valid_module(ok63));

	/* 1. Unasked host death under --guard restores "-p 0". */
	rfd = open(restore_fifo, O_RDWR | O_NONBLOCK);
	CHECK(rfd >= 0);
	sup = spawn_guarded(helper, fixture, "--guard", host_fifo, restore_out,
	                    restore_fifo, "0", NULL, &dfd, &g_host);
	CHECK(kill(g_host, SIGKILL) == 0);
	CHECK(wait_fd_read(rfd, got, sizeof(got), 2000) > 0);
	close(rfd);
	close(dfd);
	CHECK(!strcmp(got, "-p 0"));
	CHECK(test_wait_pid(sup) == 128 + SIGKILL);
	test_read_buf(restore_out, got, sizeof(got));
	CHECK(!strcmp(got, "-p 0"));
	unlink(restore_out);

	/* 2. --guard=menu-bar maps to "-m 0"; --guard=custom to "custom off".
	 */
	rfd = open(restore_fifo, O_RDWR | O_NONBLOCK);
	CHECK(rfd >= 0);
	sup = spawn_guarded(helper, fixture, "--guard=menu-bar", host_fifo,
	                    restore_out, restore_fifo, "0", NULL, &dfd,
	                    &g_host);
	CHECK(kill(g_host, SIGKILL) == 0);
	CHECK(wait_fd_read(rfd, got, sizeof(got), 2000) > 0);
	close(rfd);
	close(dfd);
	CHECK(!strcmp(got, "-m 0") && test_wait_pid(sup) == 128 + SIGKILL);
	unlink(restore_out);

	rfd = open(restore_fifo, O_RDWR | O_NONBLOCK);
	CHECK(rfd >= 0);
	sup = spawn_guarded(helper, fixture, "--guard=custom", host_fifo,
	                    restore_out, restore_fifo, "0", NULL, &dfd,
	                    &g_host);
	CHECK(kill(g_host, SIGKILL) == 0);
	CHECK(wait_fd_read(rfd, got, sizeof(got), 2000) > 0);
	close(rfd);
	close(dfd);
	CHECK(!strcmp(got, "custom off") &&
	      test_wait_pid(sup) == 128 + SIGKILL);
	unlink(restore_out);

	/* 3. Stopped supervisor kills host and restores nothing. */
	sup = spawn_guarded(helper, fixture, "--guard", host_fifo, restore_out,
	                    restore_fifo, "0", NULL, &dfd, &g_host);
	CHECK(kill(sup, SIGTERM) == 0);
	st = test_wait_pid(sup);
	CHECK(st == 128 + SIGTERM || st == 0);
	CHECK(wait_fd_read(dfd, got, sizeof(got), 2000) == 0);
	close(dfd);
	CHECK(kill(g_host, 0) < 0 && access(restore_out, F_OK) < 0);

	/* 4. Early crash within startup window after pidfile publish still
	 * restores. */
	rfd = open(restore_fifo, O_RDWR | O_NONBLOCK);
	CHECK(rfd >= 0);
	sup = spawn_guarded(helper, fixture, "--guard", host_fifo, restore_out,
	                    restore_fifo, NULL, pidfile, &dfd, &g_host);
	snprintf(pbuf, sizeof(pbuf), "%d\n", (int)sup);
	test_write_text(pidfile, pbuf);
	CHECK(kill(g_host, SIGKILL) == 0);
	CHECK(wait_fd_read(rfd, got, sizeof(got), 2000) > 0);
	close(rfd);
	close(dfd);
	CHECK(!strcmp(got, "-p 0") && test_wait_pid(sup) == 128 + SIGKILL);
	unlink(restore_out);
	puts("PASS: panel-session guard, valid_module rejection table, "
	     "menu-bar mapping and pidfile crash restore");
}

static void
run_panel_process_suite(void)
{
	const char *helper = "./build/panel-session";
	const char *fixture = "./build/process-lifecycle-fixture";
	const char *literal = "spaces \"quotes\" $() ; `literal`";
	static const struct {
		const char *mode;
		int timeout_ms;
	} modes[] = {
		{ "exit", 1000 },
		{ "wrong", 1000 },
		{ "silent", 60 },
		{ "serving-exit", 1000 },
		{ "serving-duplicate", 1000 },
		{ "serving-silent", 70 },
	};
	char text[256], buf[8192], *sp, inherit[16], c;
	int pipefd[2], serving[2], fd, status;
	size_t i;

	owner_pid = getpid();
	fd = mkstemp(path);
	CHECK(fd >= 0 && close(fd) == 0 && atexit(cleanup) == 0);
	snprintf(log_path, sizeof(log_path), "%s.log", path);
	snprintf(gate_fifo, sizeof(gate_fifo), "%s.gate", path);
	snprintf(delay_fifo, sizeof(delay_fifo), "%s.delay", path);

	/* 1. recorded_target boundary parser matrix against live process. */
	CHECK(pipe(pipefd) == 0 && (child = fork()) >= 0);
	if (child == 0) {
		signal(SIGTERM, SIG_IGN);
		close(pipefd[0]);
		(void)write(pipefd[1], "x", 1);
		for (;;)
			pause();
	}
	close(pipefd[1]);
	CHECK(read(pipefd[0], &c, 1) == 1);
	close(pipefd[0]);
	test_recorded_target_boundaries(child);

	/* 2. Spawn readiness (synchronous barrier FIFO), session, HUP,
	 * arguments and descriptor isolation. */
	fd = open(path, O_RDONLY | O_CREAT, 0600);
	CHECK(fd >= 0);
	status = fcntl(fd, F_DUPFD, 64);
	CHECK(status >= 64 && close(fd) == 0);
	fd = status;
	snprintf(inherit, sizeof(inherit), "%d", fd);
	unlink(path);
	kill(child, SIGKILL);
	waitpid(child, NULL, 0);
	child = 0;

	CHECK(mkfifo(delay_fifo, 0600) == 0 && (listener = fork()) >= 0);
	if (listener == 0) {
		int dfd = open(delay_fifo, O_WRONLY);

		if (dfd < 0 || access(path, F_OK) == 0 ||
		    write(dfd, "G", 1) != 1 || close(dfd) < 0)
			_exit(1);
		_exit(0);
	}
	child = spawn((char *[]){ (char *)helper, "/usr/bin/env",
	                          "MKD_PROCESS_TEST=1", (char *)fixture,
	                          "delayed", (char *)literal, inherit,
	                          delay_fifo, NULL },
	              10000, -1);
	CHECK(child > 0 && waitpid(listener, &status, 0) == listener &&
	      status == 0);
	listener = 0;
	unlink(delay_fifo);
	CHECK(mkd_panel_alive(path) == 1 && kill(child, SIGHUP) == 0);
	CHECK(mkd_panel_alive(path) == 1);
	test_read_buf(path, buf, sizeof(buf));
	sp = strchr(buf, ' ');
	CHECK(sp && atoi(buf) == child && !strstr(sp, "  "));
	test_read_buf(log_path, buf, sizeof(buf));
	snprintf(text, sizeof(text), " session=%d stdin=-1", (int)child);
	CHECK(strstr(buf, text));
	snprintf(text, sizeof(text), "arg=%s", literal);
	CHECK(strstr(buf, text) && strstr(buf, "inherited=-1"));
	CHECK(spawn((char *[]){ (char *)helper, (char *)fixture, "ready",
	                        NULL },
	            10000, -1) < 0);
	close(fd);
	CHECK(mkd_panel_stop_grace(path, 0, 30) == 0 &&
	      waitpid(child, NULL, 0) == child);
	child = 0;
	puts("PASS: readiness, detached session, ignored HUP, literal "
	     "arguments and descriptor isolation");

	/* 3. A TERM-resistant record is killed after grace=10ms; drain keeps
	 * it. */
	child = spawn((char *[]){ (char *)fixture, "stubborn", NULL }, 10000,
	              -1);
	CHECK(child > 0 && mkd_panel_stop_grace(path, 10, 10) < 0);
	CHECK(mkd_panel_alive(path) == 1 && kill(child, 0) == 0);
	CHECK(mkd_panel_stop_grace(path, 0, 10) == 0 &&
	      waitpid(child, &status, 0) == child);
	child = 0;
	CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL &&
	      !mkd_panel_alive(path));
	puts("PASS: drain timeout keeps the child and its record; stop_grace "
	     "kills a TERM-resistant child in 10ms");

	/* 4. Transport acknowledgement precedes PID record (barrier FIFO). */
	CHECK(mkfifo(gate_fifo, 0600) == 0 && pipe(serving) == 0 &&
	      (listener = fork()) >= 0);
	if (listener == 0) {
		int gfd;

		close(serving[1]);
		if (read(serving[0], &c, 1) != 1 || c != 'S' ||
		    access(path, F_OK) == 0)
			_exit(1);
		gfd = open(gate_fifo, O_WRONLY);
		if (gfd < 0 || write(gfd, "G", 1) != 1 || close(gfd) < 0)
			_exit(1);
		_exit(0);
	}
	child = spawn((char *[]){ (char *)helper, (char *)fixture, "serving",
	                          gate_fifo, NULL },
	              1000, serving[1]);
	close(serving[0]);
	CHECK(child > 0 && waitpid(listener, &status, 0) == listener &&
	      status == 0);
	listener = 0;
	CHECK(mkd_panel_alive(path) == 1 &&
	      mkd_panel_stop_grace(path, 0, 30) == 0 &&
	      waitpid(child, NULL, 0) == child);
	child = 0;
	unlink(gate_fifo);
	puts("PASS: transport acknowledgement permits setup before final "
	     "readiness and PID publication");

	/* 5. Nested holds + underflow safety, closed pipes, unreadable
	 * records. */
	child = spawn(
		(char *[]){ (char *)helper, (char *)fixture, "holds", NULL },
		1000, -1);
	CHECK(child > 0 && mkd_panel_alive(path) == 1);
	CHECK(mkd_panel_stop_grace(path, 0, 30) == 0 &&
	      waitpid(child, NULL, 0) == child);
	child = 0;
	CHECK(pipe(serving) == 0 && close(serving[0]) == 0);
	CHECK(spawn((char *[]){ (char *)helper, (char *)fixture, "ready",
	                        NULL },
	            1000, serving[1]) < 0);
	CHECK(!mkd_panel_alive(path));
	CHECK(spawn((char *[]){ (char *)helper, (char *)fixture, "closed",
	                        NULL },
	            1000, -1) < 0);
	CHECK(!mkd_panel_alive(path));
	CHECK(mkdir(path, 0700) == 0 && mkd_panel_alive(path) < 0);
	CHECK(mkd_panel_stop_grace(path, 0, 10) < 0 && rmdir(path) == 0);
	puts("PASS: nested holds, closed readiness pipes, disconnected "
	     "listeners and unreadable records");

	/* 6. Failure modes leave no child or PID record. */
	for (i = 0; i < TEST_LEN(modes); i++) {
		pid_t pid;
		ssize_t n;

		CHECK(pipe(serving) == 0 &&
		      spawn((char *[]){ (char *)helper, (char *)fixture,
		                        (char *)modes[i].mode, NULL },
		            modes[i].timeout_ms, serving[1]) < 0);
		n = read(serving[0], &c, 1);
		CHECK(strncmp(modes[i].mode, "serving", 7) ?
		              n == 0 :
		              (n == 1 && c == 'S'));
		CHECK(read(serving[0], &c, 1) == 0);
		close(serving[0]);
		pid = logged_pid();
		CHECK(pid > 0 && kill(pid, 0) < 0 && !mkd_panel_alive(path));
	}
	CHECK(spawn((char *[]){ (char *)fixture, "wrong-stubborn", NULL }, 60,
	            -1) < 0);
	{
		pid_t pid = logged_pid();

		CHECK(pid > 0 && kill(pid, 0) < 0 && !mkd_panel_alive(path));
	}
	CHECK(spawn((char *[]){ (char *)helper, "/nonexistent/makde", NULL },
	            1000, -1) < 0);
	CHECK(spawn((char *[]){ "/nonexistent/makde", NULL }, 1000, -1) < 0);
	CHECK(!mkd_panel_alive(path));
	puts("PASS: early exit, invalid acknowledgement, timeout and exec "
	     "failures leave no child or PID record");

	CHECK(mkd_mach_service_alive("org.makde.nonexistent.test.service") ==
	      0);
	CHECK(mkd_panel_stop_matching("mkd-nonexistent-exe-test", NULL, 0) ==
	      0);
	puts("PASS: mach service probe and matching stop ignore nonexistent "
	     "targets");

	/* 7. Absorbed panel-guard tests. */
	test_panel_guard(helper, fixture);

	cleanup();
}

int
main(void)
{
	run_status_launch_suite();
	run_panel_process_suite();
	return 0;
}
