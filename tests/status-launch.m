#import <Foundation/Foundation.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#include "../src/panel/status-launch.h"

#define CHECK(x) do { if (!(x)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
        exit(1); } } while (0)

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

static void
writefile(NSString *path, NSString *text)
{
	CHECK([text writeToFile:path atomically:YES
	    encoding:NSUTF8StringEncoding error:nil]);
}

static int
exists(NSString *root, NSString *name)
{
	return [NSFileManager.defaultManager fileExistsAtPath:
	    [root stringByAppendingPathComponent:name]];
}

static void
until(int (^ready)(void))
{
	CFAbsoluteTime deadline = CFAbsoluteTimeGetCurrent() + 5;

	while (!ready() && CFAbsoluteTimeGetCurrent() < deadline)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, false);
	CHECK(ready());
}

static void
clear(NSString *root)
{
	for (NSString *name in @[@"status.started", @"status.done",
	    @"icons.started", @"icons.done", @"state/status.pids", @"fail", @"gate"])
		[NSFileManager.defaultManager removeItemAtPath:
		    [root stringByAppendingPathComponent:name] error:nil];
}

static void
releaseOnDrain(NSString *root)
{
	NSString *gate = [root stringByAppendingPathComponent:@"gate"];

	CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopDefaultMode, ^{
		int fd = open(gate.fileSystemRepresentation, O_WRONLY | O_NONBLOCK);

		CHECK(fd >= 0 && write(fd, "x", 1) == 1);
		CHECK(close(fd) == 0);
	});
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		char directory[] = "/private/tmp/mak4-status-launch.XXXXXX";
		NSString *root, *state, *executable, *record;
		struct mak4_status_launches *launches;
		__block unsigned calls = 0;
		__block int success = -1;
		void (^finished)(int) = ^(int value) { calls++; success = value; };

		if ((argc == 5 && !strcmp(argv[2], "on")) ||
		    (argc == 3 && !strcmp(argv[2], "icons"))) {
			int icons = argc == 3;
			int fd;
			char byte;
			struct pollfd waiting;

			root = @(argv[1]);
			fd = open([root stringByAppendingPathComponent:@"gate"].fileSystemRepresentation, O_RDWR);
			CHECK(fd >= 0 || errno == ENOENT);
			writefile([root stringByAppendingPathComponent:
			    icons ? @"icons.started" : @"status.started"], @"started");
			if (fd >= 0) {
				waiting = (struct pollfd){fd, POLLIN, 0};
				CHECK(poll(&waiting, 1, 5000) == 1);
				CHECK(read(fd, &byte, 1) == 1 && byte == 'x');
				CHECK(close(fd) == 0);
			}
			writefile([root stringByAppendingPathComponent:
			    icons ? @"icons.done" : @"status.done"], @"done");
			return exists(root, @"fail") ? 7 : 0;
		}
		CHECK(argc == 1 && mkdtemp(directory));
		root = @(directory);
		state = [root stringByAppendingPathComponent:@"state"];
		record = [state stringByAppendingPathComponent:@"status.pids"];
		for (NSString *name in @[@"state", @"build", @"src"])
			CHECK([NSFileManager.defaultManager createDirectoryAtPath:
			    [root stringByAppendingPathComponent:name]
			    withIntermediateDirectories:YES attributes:nil error:nil]);
		executable = [NSURL fileURLWithPath:@(argv[0])].path;
		CHECK([NSFileManager.defaultManager createSymbolicLinkAtPath:
		    [root stringByAppendingPathComponent:@"build/menubar-status"]
		    withDestinationPath:executable error:nil]);
		writefile([root stringByAppendingPathComponent:@"src/runtime"],
		    @"local ffi=require('ffi')\n"
		    "ffi.cdef('int execv(const char *, const char *const *);')\n"
		    "local path=arg[1]..'/build/menubar-status'\n"
		    "local args=ffi.new('const char *[4]', {path,arg[1],'icons',nil})\n"
		    "ffi.C.execv(path,args); error('fixture exec failed')\n");
		writefile([root stringByAppendingPathComponent:
		    @"menubar-icons.on"], @"network\n");

		launches = mak4_status_launches_create();
		CHECK(mkfifo([root stringByAppendingPathComponent:@"gate"].fileSystemRepresentation, 0600) == 0);
		CHECK(launches && mak4_status_launch(launches, root, state,
		    getpid(), finished));
		CHECK(exists(state, @"status.pids"));
		until(^int { return exists(root, @"status.started"); });
		releaseOnDrain(root);
		mak4_status_launches_stop(launches);
		CHECK(!calls && exists(root, @"status.done"));
		clear(root);

		launches = mak4_status_launches_create();
		CHECK(mak4_status_launch(launches, root, state, getpid(), finished));
		until(^int { return calls == 1; });
		CHECK(success == 1 && exists(state, @"status.pids"));
		mak4_status_launches_stop(launches);
		clear(root);
		writefile([root stringByAppendingPathComponent:@"fail"], @"fail");
		launches = mak4_status_launches_create();
		CHECK(mak4_status_launch(launches, root, state, getpid(), finished));
		until(^int { return calls == 2; });
		CHECK(success == 0);
		mak4_status_launches_stop(launches);
		clear(root);

		iconowner = 1;
		launches = mak4_status_launches_create();
		CHECK(mkfifo([root stringByAppendingPathComponent:@"gate"].fileSystemRepresentation, 0600) == 0);
		CHECK(mak4_status_launch(launches, root, state, getpid(), finished));
		until(^int { return exists(root, @"icons.started"); });
		releaseOnDrain(root);
		mak4_status_launches_stop(launches);
		CHECK(calls == 2 && exists(root, @"icons.done"));
		CHECK(!exists(root, @"status.started"));
		clear(root);
		launches = mak4_status_launches_create();
		CHECK(mak4_status_launch(launches, root, state, getpid(), finished));
		until(^int { return calls == 3; });
		CHECK(success == 1 && exists(root, @"status.done"));
		mak4_status_launches_stop(launches);
		clear(root);
		iconowner = 0;
		{
			__block struct mak4_status_launches *current =
			    mak4_status_launches_create();
			void (^stopfinished)(int) = ^(int value) {
				CHECK(value && current);
				mak4_status_launches_stop(current);
				current = NULL;
			};

			CHECK(mak4_status_launch(current, root, state, getpid(),
			    stopfinished));
			CHECK(mak4_status_launch(current, root, state, getpid(),
			    stopfinished));
			until(^int { return current == NULL; });
		}
		clear(root);
		launches = mak4_status_launches_create();
		CHECK(!mak4_status_launch(launches, root,
		    [root stringByAppendingPathComponent:@"absent"],
		    getpid(), finished));
		mak4_status_launches_stop(launches);
		CHECK(!exists(root, @"status.started"));
		CHECK(![NSFileManager.defaultManager fileExistsAtPath:record]);
		CHECK([NSFileManager.defaultManager removeItemAtPath:root error:nil]);
		puts("PASS: pending status recorded before launch, shutdown drains "
		    "work and cancels later stages; new sessions and failures recover");
	}
	return 0;
}
