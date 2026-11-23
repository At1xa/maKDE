#define TEST_FOUNDATION
#include "helpers.h"
#include "../src/panel/status-launch.h"

static int iconowner;

int
fixture_proc_pidpath(int pid, void *buffer, unsigned size)
{
	const char *path = iconowner ? "/fixture/ControlCenter" : "/fixture/App";

	(void)pid;
	CHECK(strlen(path) < size);
	strcpy(buffer, path);
	return (int)strlen(path);
}

static int
exists(NSString *root, NSString *name)
{
	return [NSFileManager.defaultManager fileExistsAtPath:[root stringByAppendingPathComponent:name]];
}

static void until(BOOL (^ready)(void)) { CHECK(test_pump_runloop_until(ready, 5)); }

static void
clear(NSString *root)
{
	for (NSString *name in @[@"status.started", @"status.done", @"icons.started", @"icons.done",
	    @"state/status.pids", @"fail", @"gate"])
		[NSFileManager.defaultManager removeItemAtPath:[root stringByAppendingPathComponent:name] error:nil];
}

static void
release_gate(NSString *root)
{
	int fd = open([root stringByAppendingPathComponent:@"gate"].fileSystemRepresentation, O_WRONLY | O_NONBLOCK);

	/* Stopping runs no run loop, so the gate opens before it. */
	CHECK(fd >= 0 && write(fd, "x", 1) == 1 && close(fd) == 0);
}

int
main(void)
{
	@autoreleasepool {
		NSString *root = test_mkdtemp_ns(), *state = [root stringByAppendingPathComponent:@"state"],
		    *record = [state stringByAppendingPathComponent:@"status.pids"],
		    *executable = [NSFileManager.defaultManager.currentDirectoryPath stringByAppendingPathComponent:@"build/status-launch-child"];
		struct mak4_status_launches *launches;
		__block unsigned calls = 0;
		__block int success = -1;
		void (^finished)(int) = ^(int value) { calls++; success = value; };

		test_mkdir_p(state.UTF8String);
		test_symlink_tool(executable.UTF8String, [root stringByAppendingPathComponent:@"build/menubar-status"].UTF8String);

		launches = mak4_status_launches_create();
		CHECK(mkfifo([root stringByAppendingPathComponent:@"gate"].fileSystemRepresentation, 0600) == 0);
		CHECK(launches && mak4_status_launch(launches, root, state, getpid(), finished) && exists(state, @"status.pids"));
		until(^BOOL { return exists(root, @"status.started"); });
		release_gate(root);
		mak4_status_launches_stop(launches);
		CHECK(!calls && exists(root, @"status.done"));
		clear(root);

		launches = mak4_status_launches_create();
		CHECK(mak4_status_launch(launches, root, state, getpid(), finished));
		until(^BOOL { return calls == 1; });
		CHECK(success == 1 && exists(state, @"status.pids"));
		mak4_status_launches_stop(launches); clear(root);
		test_write_textf(root.UTF8String, "fail", "fail");
		launches = mak4_status_launches_create();
		CHECK(mak4_status_launch(launches, root, state, getpid(), finished));
		until(^BOOL { return calls == 2; });
		CHECK(success == 0);
		mak4_status_launches_stop(launches); clear(root);

		iconowner = 1;
		launches = mak4_status_launches_create();
		CHECK(mkfifo([root stringByAppendingPathComponent:@"gate"].fileSystemRepresentation, 0600) == 0);
		CHECK(mak4_status_launch(launches, root, state, getpid(), finished));
		until(^BOOL { return exists(root, @"status.started"); });
		release_gate(root);
		mak4_status_launches_stop(launches);
		CHECK(calls == 2 && exists(root, @"status.done") && !exists(root, @"icons.started"));
		clear(root);
		launches = mak4_status_launches_create();
		CHECK(mak4_status_launch(launches, root, state, getpid(), finished));
		until(^BOOL { return calls == 3; });
		CHECK(success == 1 && exists(root, @"status.done"));
		mak4_status_launches_stop(launches); clear(root);
		iconowner = 0;
		{
			__block struct mak4_status_launches *current = mak4_status_launches_create();
			void (^stopfinished)(int) = ^(int value) {
				CHECK(value && current);
				mak4_status_launches_stop(current); current = NULL;
			};

			CHECK(mak4_status_launch(current, root, state, getpid(), stopfinished));
			CHECK(mak4_status_launch(current, root, state, getpid(), stopfinished));
			until(^BOOL { return current == NULL; });
		}
		clear(root);
		launches = mak4_status_launches_create();
		CHECK(!mak4_status_launch(launches, root, [root stringByAppendingPathComponent:@"absent"], getpid(), finished));
		mak4_status_launches_stop(launches);
		CHECK(!exists(root, @"status.started") && ![NSFileManager.defaultManager fileExistsAtPath:record]);
		test_rmtree(root.UTF8String);
		puts("PASS: pending status recorded before launch, shutdown drains "
		    "work and cancels later stages; new sessions and failures recover");
	}
	return 0;
}
