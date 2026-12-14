#include "helpers.h"
#include <signal.h>
#include "../src/panel/process.h"

static char path[] = "/tmp/mak4-panel-process.XXXXXX";
static char log_path[64], gate[64];
static pid_t child, listener, owner_pid;

static void
cleanup(void)
{
	if (getpid() != owner_pid)
		return;
	if (child > 0) { kill(child, SIGKILL); waitpid(child, NULL, 0); }
	if (listener > 0) { kill(listener, SIGKILL); waitpid(listener, NULL, 0); }
	unlink(path); unlink(log_path); unlink(gate);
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

static pid_t spawn(char **argv, int timeout, int serving) {
	return mak4_panel_spawn(path, log_path, argv, timeout, serving);
}

int
main(void)
{
	const char *helper = "./build/panel-session", *fixture = "./build/panel-process-fixture";
	const char *literal = "spaces \"quotes\" $() ; `literal`";
	static const char *modes[] = {"exit", "wrong", "silent",
	    "serving-exit", "serving-duplicate", "serving-silent"};
	char text[256], buf[8192], *sp, inherit[16], c;
	int pipefd[2], serving[2], fd, status;
	size_t i;

	owner_pid = getpid();
	fd = mkstemp(path);
	CHECK(fd >= 0 && close(fd) == 0 && atexit(cleanup) == 0);
	snprintf(log_path, sizeof(log_path), "%s.log", path);
	snprintf(gate, sizeof(gate), "%s.gate", path);

	/* A record of this process. */
	CHECK(pipe(pipefd) == 0 && (child = fork()) >= 0);
	if (child == 0) {
		signal(SIGTERM, SIG_IGN);
		close(pipefd[0]);
		write(pipefd[1], "x", 1);
		for (;;) pause();
	}
	close(pipefd[1]);
	CHECK(read(pipefd[0], &c, 1) == 1);
	close(pipefd[0]);
	test_write_text(path, "malformed\n");
	CHECK(!mak4_panel_alive(path) && mak4_panel_stop(path, 0) == 0 &&
	    access(path, F_OK) < 0 && !mak4_panel_alive(path));
	test_write_text(path, "0 invalid\n");
	CHECK(!mak4_panel_alive(path));
	snprintf(text, sizeof(text), "%d wrong start time\n", (int)child);
	test_write_text(path, text);
	CHECK(!mak4_panel_alive(path) && mak4_panel_stop(path, 0) == 0 && kill(child, 0) == 0);
	puts("PASS: malformed records, absent files and mismatched birth "
	    "time do not signal the process");

	/* Spawn readiness, session, HUP, arguments and descriptors. */
	fd = open(path, O_RDONLY | O_CREAT, 0600);
	CHECK(fd >= 0);
	status = fcntl(fd, F_DUPFD, 64);
	CHECK(status >= 64 && close(fd) == 0);
	fd = status;
	snprintf(inherit, sizeof(inherit), "%d", fd);
	unlink(path);
	kill(child, SIGKILL);
	waitpid(child, NULL, 0);
	child = spawn((char *[]){(char *)helper, "/usr/bin/env", "MAK4_PROCESS_TEST=1",
	    (char *)fixture, "delayed", (char *)literal, inherit, NULL}, 10000, -1);
	CHECK(child > 0 && mak4_panel_alive(path) == 1 && kill(child, SIGHUP) == 0);
	usleep(10000);
	CHECK(mak4_panel_alive(path) == 1);
	test_read_buf(path, buf, sizeof(buf));
	sp = strchr(buf, ' ');
	CHECK(sp && atoi(buf) == child && !strstr(sp, "  "));
	test_read_buf(log_path, buf, sizeof(buf));
	snprintf(text, sizeof(text), " session=%d stdin=-1", (int)child);
	CHECK(strstr(buf, text));
	snprintf(text, sizeof(text), "arg=%s", literal);
	CHECK(strstr(buf, text) && strstr(buf, "inherited=-1"));
	CHECK(spawn((char *[]){(char *)helper, (char *)fixture, "ready", NULL}, 10000, -1) < 0);
	close(fd);
	CHECK(mak4_panel_stop(path, 0) == 0 && waitpid(child, NULL, 0) == child);
	child = 0;
	puts("PASS: readiness, detached session, ignored HUP, literal "
	    "arguments and descriptor isolation");

	/* A TERM-resistant record is killed, a drain keeps it. */
	child = spawn((char *[]){(char *)fixture, "stubborn", NULL}, 10000, -1);
	CHECK(child > 0 && mak4_panel_stop(path, 20) < 0);
	CHECK(mak4_panel_alive(path) == 1 && kill(child, 0) == 0);
	CHECK(mak4_panel_stop(path, 0) == 0 && waitpid(child, &status, 0) == child);
	child = 0;
	CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL && !mak4_panel_alive(path));
	puts("PASS: drain timeout keeps the child and its record; stop "
	    "kills a TERM-resistant child before removing the record");

	/* The transport acknowledgement precedes the PID record. */
	CHECK(pipe(serving) == 0 && (listener = fork()) >= 0);
	if (listener == 0) {
		close(serving[1]);
		if (read(serving[0], &c, 1) != 1 || c != 'S' || access(path, F_OK) == 0)
			_exit(1);
		if ((fd = open(gate, O_WRONLY | O_CREAT, 0600)) < 0) _exit(1);
		_exit(0);
	}
	child = spawn((char *[]){(char *)helper, (char *)fixture, "serving", gate, NULL},
	    1000, serving[1]);
	close(serving[0]);
	CHECK(child > 0 && waitpid(listener, &status, 0) == listener && status == 0);
	listener = 0;
	CHECK(mak4_panel_alive(path) == 1 && mak4_panel_stop(path, 0) == 0 &&
	    waitpid(child, NULL, 0) == child);
	child = 0;
	unlink(gate);
	puts("PASS: transport acknowledgement permits setup before final "
	    "readiness and PID publication");

	child = spawn((char *[]){(char *)helper, (char *)fixture, "holds", NULL}, 1000, -1);
	CHECK(child > 0 && mak4_panel_alive(path) == 1);
	CHECK(mak4_panel_stop(path, 0) == 0 && waitpid(child, NULL, 0) == child);
	child = 0;
	CHECK(pipe(serving) == 0 && close(serving[0]) == 0);
	CHECK(spawn((char *[]){(char *)helper, (char *)fixture, "ready", NULL},
	    1000, serving[1]) < 0);
	CHECK(!mak4_panel_alive(path));
	CHECK(spawn((char *[]){(char *)helper, (char *)fixture, "closed", NULL},
	    1000, -1) < 0);
	CHECK(!mak4_panel_alive(path));
	CHECK(mkdir(path, 0700) == 0 && mak4_panel_alive(path) < 0);
	CHECK(mak4_panel_stop(path, 0) < 0 && rmdir(path) == 0);
	puts("PASS: nested holds, closed readiness pipes, disconnected listeners and unreadable records");

	for (i = 0; i < TEST_LEN(modes); i++) {
		pid_t pid;
		ssize_t n;

		CHECK(pipe(serving) == 0 &&
		    spawn((char *[]){(char *)helper, (char *)fixture, (char *)modes[i], NULL},
		        100, serving[1]) < 0);
		n = read(serving[0], &c, 1);
		CHECK(strncmp(modes[i], "serving", 7) ? n == 0 : n == 1 && c == 'S');
		CHECK(read(serving[0], &c, 1) == 0);
		close(serving[0]);
		pid = logged_pid();
		CHECK(pid > 0 && kill(pid, 0) < 0 && !mak4_panel_alive(path));
	}
	CHECK(spawn((char *[]){(char *)fixture, "wrong-stubborn", NULL}, 100, -1) < 0);
	{
		pid_t pid = logged_pid();
		CHECK(pid > 0 && kill(pid, 0) < 0 && !mak4_panel_alive(path));
	}
	CHECK(spawn((char *[]){(char *)helper, "/nonexistent/mak4", NULL}, 1000, -1) < 0);
	CHECK(spawn((char *[]){"/nonexistent/mak4", NULL}, 1000, -1) < 0);
	CHECK(!mak4_panel_alive(path));
	puts("PASS: early exit, invalid acknowledgement, timeout and exec "
	    "failures leave no child or PID record");
	CHECK(mak4_mach_service_alive("org.mak4.nonexistent.test.service") ==
	      0);
	CHECK(mak4_panel_stop_matching("mak4-nonexistent-exe-test", NULL, 0) ==
	      0);
	puts("PASS: mach service probe and matching stop ignore nonexistent "
	     "targets");
	cleanup();
	return 0;
}
