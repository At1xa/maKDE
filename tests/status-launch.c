#define TEST_FOUNDATION
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include "helpers.h"
#include "../src/panel/status-launch.h"

static int iconowner;

int
fixture_proc_pidpath(int pid, void *buffer, unsigned size)
{
	const char *path =
		iconowner ? "/fixture/ControlCenter" : "/fixture/App";

	(void)pid;
	CHECK(strlen(path) < size);
	strcpy(buffer, path);
	return (int)strlen(path);
}

static int
exists(const char *root, const char *name)
{
	char *path = test_aprintf("%s/%s", root, name);
	int ok = test_exists(path);

	free(path);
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

static void
on_finished(int value, void *ctx)
{
	struct call_state *st = ctx;

	st->calls++;
	st->success = value;
}

struct stop_state {
	struct mak4_status_launches *current;
};

static void
on_stop_finished(int value, void *ctx)
{
	struct stop_state *st = ctx;

	CHECK(value && st->current);
	mak4_status_launches_stop(st->current);
	st->current = NULL;
}

static int
stopped_ready(void *ctx)
{
	struct stop_state *st = ctx;

	return st->current == NULL;
}

static void
clear_files(const char *root)
{
	static const char *const names[] = { "status.started",
	                                     "status.done",
	                                     "icons.started",
	                                     "icons.done",
	                                     "state/status.pids",
	                                     "fail",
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
	char *path = test_aprintf("%s/gate", root);
	int fd = open(path, O_WRONLY | O_NONBLOCK);

	free(path);
	/* Stopping runs no run loop, so the gate opens before it. */
	CHECK(fd >= 0 && write(fd, "x", 1) == 1 && close(fd) == 0);
}

static void
make_gate(const char *root)
{
	char *path = test_aprintf("%s/gate", root);

	CHECK(mkfifo(path, 0600) == 0);
	free(path);
}

int
main(void)
{
	char root[PATH_MAX], cwd[PATH_MAX];
	char *state, *record, *executable, *tool, *absent;
	struct mak4_status_launches *launches;
	struct call_state st = { 0, -1 };
	struct file_wait fw;
	struct count_wait cw;
	struct stop_state sst;

	test_mkdtemp(root, sizeof(root), "mak4-status-launch");
	CHECK(getcwd(cwd, sizeof(cwd)) != NULL);
	state = test_aprintf("%s/state", root);
	record = test_aprintf("%s/status.pids", state);
	executable = test_aprintf("%s/build/status-launch-child", cwd);
	tool = test_aprintf("%s/build/menubar-status", root);
	absent = test_aprintf("%s/absent", root);

	test_mkdir_p(state);
	test_symlink_tool(executable, tool);

	launches = mak4_status_launches_create();
	make_gate(root);
	CHECK(launches &&
	      mak4_status_launch_c(launches, root, state, getpid(),
	                           on_finished, &st) &&
	      exists(state, "status.pids"));
	fw = (struct file_wait){ root, "status.started" };
	CHECK(test_pump_runloop_until(file_ready, &fw, 5));
	release_gate(root);
	mak4_status_launches_stop(launches);
	CHECK(!st.calls && exists(root, "status.done"));
	clear_files(root);

	launches = mak4_status_launches_create();
	CHECK(mak4_status_launch_c(launches, root, state, getpid(),
	                           on_finished, &st));
	cw = (struct count_wait){ &st, 1 };
	CHECK(test_pump_runloop_until(count_ready, &cw, 5));
	CHECK(st.success == 1 && exists(state, "status.pids"));
	mak4_status_launches_stop(launches);
	clear_files(root);

	test_write_textf(root, "fail", "fail");
	launches = mak4_status_launches_create();
	CHECK(mak4_status_launch_c(launches, root, state, getpid(),
	                           on_finished, &st));
	cw = (struct count_wait){ &st, 2 };
	CHECK(test_pump_runloop_until(count_ready, &cw, 5));
	CHECK(st.success == 0);
	mak4_status_launches_stop(launches);
	clear_files(root);

	iconowner = 1;
	launches = mak4_status_launches_create();
	make_gate(root);
	CHECK(mak4_status_launch_c(launches, root, state, getpid(),
	                           on_finished, &st));
	fw = (struct file_wait){ root, "status.started" };
	CHECK(test_pump_runloop_until(file_ready, &fw, 5));
	release_gate(root);
	mak4_status_launches_stop(launches);
	CHECK(st.calls == 2 && exists(root, "status.done") &&
	      !exists(root, "icons.started"));
	clear_files(root);

	launches = mak4_status_launches_create();
	CHECK(mak4_status_launch_c(launches, root, state, getpid(),
	                           on_finished, &st));
	cw = (struct count_wait){ &st, 3 };
	CHECK(test_pump_runloop_until(count_ready, &cw, 5));
	CHECK(st.success == 1 && exists(root, "status.done"));
	mak4_status_launches_stop(launches);
	clear_files(root);
	iconowner = 0;

	sst.current = mak4_status_launches_create();
	CHECK(mak4_status_launch_c(sst.current, root, state, getpid(),
	                           on_stop_finished, &sst));
	CHECK(mak4_status_launch_c(sst.current, root, state, getpid(),
	                           on_stop_finished, &sst));
	CHECK(test_pump_runloop_until(stopped_ready, &sst, 5));
	clear_files(root);

	launches = mak4_status_launches_create();
	CHECK(!mak4_status_launch_c(launches, root, absent, getpid(),
	                            on_finished, &st));
	mak4_status_launches_stop(launches);
	CHECK(!exists(root, "status.started") && !test_exists(record));

	test_rmtree(root);
	free(state);
	free(record);
	free(executable);
	free(tool);
	free(absent);
	puts("PASS: pending status recorded before launch, shutdown drains "
	     "work and cancels later stages; new sessions and failures "
	     "recover");
	return 0;
}
