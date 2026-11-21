#include <sys/wait.h>

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/panel/process.h"

#define CHECK(e) do { \
	if (!(e)) { \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
		cleanup(); \
		exit(1); \
	} \
} while (0)

static char path[] = "/tmp/mak4-panel-process.XXXXXX";
static char log_path[64], gate[64];
static pid_t child, listener;

static void
cleanup(void)
{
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
	unlink(gate);
}

static void
put(const char *text)
{
	FILE *f = fopen(path, "w");

	CHECK(f && fputs(text, f) >= 0 && fclose(f) == 0);
}

static char *
slurp(const char *file)
{
	static char buf[8192];
	FILE *f = fopen(file, "r");
	size_t n;

	CHECK(f);
	n = fread(buf, 1, sizeof(buf) - 1, f);
	buf[n] = '\0';
	fclose(f);
	return buf;
}

static pid_t
logged_pid(void)
{
	char *p = strstr(slurp(log_path), "pid=");

	return p ? (pid_t)atoi(p + 4) : 0;
}

static pid_t
spawn(char **argv, int timeout, int serving)
{
	return mak4_panel_spawn(path, log_path, argv, timeout, serving);
}

int
main(void)
{
	const char *helper = "./build/panel-session";
	const char *fixture = "./build/panel-process-fixture";
	const char *literal = "spaces \"quotes\" $() ; `literal`";
	static const char *modes[] = {"exit", "wrong", "silent",
	    "serving-exit", "serving-duplicate", "serving-silent"};
	char text[256], *saved, *sp, inherit[16], c;
	int pipefd[2], serving[2], fd, status;
	size_t i;

	CHECK(mkstemp(path) >= 0);
	snprintf(log_path, sizeof(log_path), "%s.log", path);
	snprintf(gate, sizeof(gate), "%s.gate", path);

	/* A record of this process. */
	CHECK(pipe(pipefd) == 0);
	child = fork();
	CHECK(child >= 0);
	if (child == 0) {
		signal(SIGTERM, SIG_IGN);
		close(pipefd[0]);
		write(pipefd[1], "x", 1);
		for (;;)
			pause();
	}
	close(pipefd[1]);
	CHECK(read(pipefd[0], &c, 1) == 1);
	close(pipefd[0]);
	put("malformed\n");
	CHECK(mak4_panel_alive(path) == 0);
	CHECK(mak4_panel_stop(path, 0) == 0 && access(path, F_OK) < 0);
	CHECK(mak4_panel_alive(path) == 0);
	put("0 invalid\n");
	CHECK(mak4_panel_alive(path) == 0);
	snprintf(text, sizeof(text), "%d wrong start time\n", (int)child);
	put(text);
	CHECK(mak4_panel_alive(path) == 0);
	CHECK(mak4_panel_stop(path, 0) == 0 && kill(child, 0) == 0);
	puts("PASS: malformed records, absent files and mismatched birth "
	    "time do not signal the process");

	/* Spawn readiness, session, HUP, arguments and descriptors. */
	fd = open(path, O_RDONLY | O_CREAT, 0600);
	CHECK(fd >= 0);
	fd = fcntl(fd, F_DUPFD, 64);
	CHECK(fd >= 64);
	snprintf(inherit, sizeof(inherit), "%d", fd);
	unlink(path);
	kill(child, SIGKILL);
	waitpid(child, NULL, 0);
	{
		char *argv[] = {(char *)helper, "/usr/bin/env",
		    "MAK4_PROCESS_TEST=1", (char *)fixture, "delayed",
		    (char *)literal, inherit, NULL};

		child = spawn(argv, 10000, -1);
	}
	CHECK(child > 0 && mak4_panel_alive(path) == 1);
	CHECK(kill(child, SIGHUP) == 0);
	usleep(10000);
	CHECK(mak4_panel_alive(path) == 1);
	saved = slurp(path);
	sp = strchr(saved, ' ');
	CHECK(sp && atoi(saved) == child && !strstr(sp, "  "));
	saved = slurp(log_path);
	snprintf(text, sizeof(text), " session=%d stdin=-1", (int)child);
	CHECK(strstr(saved, text));
	snprintf(text, sizeof(text), "arg=%s", literal);
	CHECK(strstr(saved, text) && strstr(saved, "inherited=-1"));
	{
		char *argv[] = {(char *)helper, (char *)fixture, "ready", NULL};

		CHECK(spawn(argv, 10000, -1) < 0);
	}
	close(fd);
	CHECK(mak4_panel_stop(path, 0) == 0);
	CHECK(waitpid(child, NULL, 0) == child);
	child = 0;
	puts("PASS: readiness, detached session, ignored HUP, literal "
	    "arguments and descriptor isolation");

	/* A TERM-resistant record is killed, a drain keeps it. */
	{
		char *argv[] = {(char *)fixture, "stubborn", NULL};

		child = spawn(argv, 10000, -1);
	}
	CHECK(child > 0);
	CHECK(mak4_panel_stop(path, 20) < 0);
	CHECK(mak4_panel_alive(path) == 1 && kill(child, 0) == 0);
	CHECK(mak4_panel_stop(path, 0) == 0);
	CHECK(waitpid(child, &status, 0) == child);
	child = 0;
	CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
	CHECK(mak4_panel_alive(path) == 0);
	puts("PASS: drain timeout keeps the child and its record; stop "
	    "kills a TERM-resistant child before removing the record");

	/* The transport acknowledgement precedes the PID record. */
	CHECK(pipe(serving) == 0);
	listener = fork();
	CHECK(listener >= 0);
	if (listener == 0) {
		close(serving[1]);
		if (read(serving[0], &c, 1) != 1 || c != 'S' ||
		    access(path, F_OK) == 0)
			_exit(1);
		if ((fd = open(gate, O_WRONLY | O_CREAT, 0600)) < 0)
			_exit(1);
		_exit(0);
	}
	{
		char *argv[] = {(char *)helper, (char *)fixture, "serving",
		    gate, NULL};

		child = spawn(argv, 1000, serving[1]);
	}
	close(serving[0]);
	CHECK(child > 0);
	CHECK(waitpid(listener, &status, 0) == listener && status == 0);
	listener = 0;
	CHECK(mak4_panel_alive(path) == 1 && mak4_panel_stop(path, 0) == 0);
	CHECK(waitpid(child, NULL, 0) == child);
	child = 0;
	unlink(gate);
	puts("PASS: transport acknowledgement permits setup before final "
	    "readiness and PID publication");

	for (i = 0; i < sizeof(modes) / sizeof(*modes); i++) {
		char *argv[] = {(char *)helper, (char *)fixture,
		    (char *)modes[i], NULL};
		pid_t pid;
		ssize_t n;

		CHECK(pipe(serving) == 0);
		CHECK(spawn(argv, 100, serving[1]) < 0);
		n = read(serving[0], &c, 1);
		CHECK(strncmp(modes[i], "serving", 7) ?
		    n == 0 : n == 1 && c == 'S');
		CHECK(read(serving[0], &c, 1) == 0);
		close(serving[0]);
		pid = logged_pid();
		CHECK(pid > 0 && kill(pid, 0) < 0 &&
		    mak4_panel_alive(path) == 0);
	}
	{
		char *argv[] = {(char *)fixture, "wrong-stubborn", NULL};
		char *missing[] = {(char *)helper, "/nonexistent/mak4", NULL};
		char *absent[] = {"/nonexistent/mak4", NULL};
		pid_t pid;

		CHECK(spawn(argv, 100, -1) < 0);
		pid = logged_pid();
		CHECK(pid > 0 && kill(pid, 0) < 0 &&
		    mak4_panel_alive(path) == 0);
		CHECK(spawn(missing, 1000, -1) < 0);
		CHECK(spawn(absent, 1000, -1) < 0);
		CHECK(mak4_panel_alive(path) == 0);
	}
	puts("PASS: early exit, invalid acknowledgement, timeout and exec "
	    "failures leave no child or PID record");
	cleanup();
	return 0;
}
