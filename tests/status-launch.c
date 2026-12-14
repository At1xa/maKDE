#define TEST_FOUNDATION
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include "helpers.h"
#include "../src/objc.h"
#include "../src/panel/owner-watch.h"
#include "../src/panel/status-launch.h"
#include "../src/panel/status-record.h"
#include "../src/panel/status-startup.h"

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

struct stop_state {
	struct mak4_status_launches *current;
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

static void
test_watch(void)
{
	struct call_state state = { 0 }, *observed = &state;
	struct count_wait wait = { &state, 1 };
	struct mak4_owner_watch *watch;
	int gate[2], status;
	pid_t child;

	CHECK(!pipe(gate));
	child = fork();
	CHECK(child >= 0);
	if (!child) {
		char byte;

		close(gate[1]);
		_exit(read(gate[0], &byte, 1) != 0);
	}
	close(gate[0]);
	watch = mak4_owner_watch_update(
		NULL, child, ^(const struct mak4_owner_watch *current) {
		  observed->calls++;
		  observed->success = current != NULL;
		});
	CHECK(watch);
	CHECK(mak4_owner_watch_update(
		      watch, child, ^(const struct mak4_owner_watch *current) {
			(void)current;
			CHECK(0);
		      }) == watch);
	close(gate[1]);
	CHECK(test_pump_runloop_until(count_ready, &wait, 5) && state.success);
	mak4_owner_watch_stop(watch);
	CHECK(waitpid(child, &status, 0) == child && status == 0);
}

static void
test_startup(void)
{
	struct mak4_status_startup startup;
	char token[96];
	uint64_t birth = mak4_status_owner_birth(getpid());

	CHECK(birth);
	CHECK(mak4_status_startup_begin(&startup, NULL) && !startup.pending);
	CHECK(!mak4_status_startup_begin(&startup, "0.123"));
	CHECK(!mak4_status_startup_begin(&startup, "3.1x"));
	CHECK(!mak4_status_startup_begin(&startup, "3.+2"));
	CHECK(!mak4_status_startup_begin(&startup, "3.18446744073709551616"));
	snprintf(token, sizeof(token), "%d.%llu", getpid(),
	         (unsigned long long)birth + 1);
	CHECK(mak4_status_startup_begin(&startup, token) && !startup.pending);
	snprintf(token, sizeof(token), "%d.%llu", getpid(),
	         (unsigned long long)birth);
	CHECK(mak4_status_startup_begin(&startup, token));
	CHECK(mak4_status_startup_pending(&startup) &&
	      startup.controller == getpid());
	CHECK(mak4_status_startup_finish(&startup) &&
	      !mak4_status_startup_finish(&startup));
}

static void
test_records(const char *path)
{
	char data[128];

	CHECK(!mak4_status_record_forget(path, 42));
	test_write_text(path, "42\n420\n42 invalid\n42\n3\n42");
	CHECK(!mak4_status_record_forget(path, 42));
	test_read_buf(path, data, sizeof(data));
	CHECK(!strcmp(data, "420\n42 invalid\n3\n"));
	CHECK(!mak4_status_record_forget(path, 42));
	test_read_buf(path, data, sizeof(data));
	CHECK(!strcmp(data, "420\n42 invalid\n3\n"));
	CHECK(!unlink(path));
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
	struct stop_state sst, *stop = &sst;
	struct call_state *calls = &st;
	void *pool = objc_autoreleasePoolPush();
	id directory, records;
	void (^finished)(int) = ^(int success) {
	  calls->calls++;
	  calls->success = success;
	};
	void (^shutdown)(int) = ^(int success) {
	  CHECK(success && stop->current);
	  mak4_status_launches_stop(stop->current);
	  stop->current = NULL;
	};

	test_mkdtemp(root, sizeof(root), "mak4-status-launch");
	CHECK(getcwd(cwd, sizeof(cwd)) != NULL);
	state = test_aprintf("%s/state", root);
	record = test_aprintf("%s/status.pids", state);
	executable = test_aprintf("%s/build/status-launch-child", cwd);
	tool = test_aprintf("%s/build/menubar-status", root);
	absent = test_aprintf("%s/absent", root);

	test_mkdir_p(state);
	test_startup();
	test_records(record);
	test_watch();
	directory = STR(root);
	records = STR(state);
	test_symlink_tool(executable, tool);

	launches = mak4_status_launches_create();
	make_gate(root);
	CHECK(launches &&
	      mak4_status_launch(launches, directory, records, getpid(),
	                         finished) &&
	      exists(state, "status.pids"));
	fw = (struct file_wait){ root, "status.started" };
	CHECK(test_pump_runloop_until(file_ready, &fw, 5));
	release_gate(root);
	mak4_status_launches_stop(launches);
	CHECK(!st.calls && exists(root, "status.done"));
	clear_files(root);

	launches = mak4_status_launches_create();
	CHECK(mak4_status_launch(launches, directory, records, getpid(),
	                         finished));
	cw = (struct count_wait){ &st, 1 };
	CHECK(test_pump_runloop_until(count_ready, &cw, 5));
	CHECK(st.success == 1 && exists(state, "status.pids"));
	mak4_status_launches_stop(launches);
	clear_files(root);

	test_write_textf(root, "fail", "fail");
	launches = mak4_status_launches_create();
	CHECK(mak4_status_launch(launches, directory, records, getpid(),
	                         finished));
	cw = (struct count_wait){ &st, 2 };
	CHECK(test_pump_runloop_until(count_ready, &cw, 5));
	CHECK(st.success == 0);
	mak4_status_launches_stop(launches);
	clear_files(root);

	launches = mak4_status_launches_create();
	CHECK(mak4_status_launch(launches, directory, records, getpid(),
	                         finished));
	cw = (struct count_wait){ &st, 3 };
	CHECK(test_pump_runloop_until(count_ready, &cw, 5));
	CHECK(st.success == 1 && exists(root, "status.done"));
	mak4_status_launches_stop(launches);
	clear_files(root);

	sst.current = mak4_status_launches_create();
	CHECK(mak4_status_launch(sst.current, directory, records, getpid(),
	                         shutdown));
	CHECK(mak4_status_launch(sst.current, directory, records, getpid(),
	                         shutdown));
	CHECK(test_pump_runloop_until(stopped_ready, &sst, 5));
	clear_files(root);

	launches = mak4_status_launches_create();
	CHECK(!mak4_status_launch(launches, directory, STR(absent), getpid(),
	                          finished));
	mak4_status_launches_stop(launches);
	CHECK(!exists(root, "status.started") && !test_exists(record));

	test_rmtree(root);
	free(state);
	free(record);
	free(executable);
	free(tool);
	free(absent);
	objc_autoreleasePoolPop(pool);
	puts("PASS: pending status recorded before launch, shutdown drains "
	     "work and suppresses callbacks; new sessions and failures "
	     "recover");
	return 0;
}
