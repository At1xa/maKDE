#import <Foundation/Foundation.h>
#include <libproc.h>
#include <stdlib.h>
#include <string.h>

#include "status-launch.h"
#include "status-record.h"
#include "exit-wait.h"

struct mak4_status_launches {
	CFMutableSetRef tasks;
	unsigned refs;
	int stopped;
};

static void
release(struct mak4_status_launches *launches)
{
	if (--launches->refs)
		return;
	CFRelease(launches->tasks);
	free(launches);
}

struct mak4_status_launches *
mak4_status_launches_create(void)
{
	struct mak4_status_launches *launches = calloc(1, sizeof(*launches));
	if (!launches)
		return NULL;
	if (!(launches->tasks = CFSetCreateMutable(NULL, 0, &kCFTypeSetCallBacks))) {
		free(launches);
		return NULL;
	}
	launches->refs = 1;
	return launches;
}

void
mak4_status_launches_stop(struct mak4_status_launches *launches)
{
	if (!launches)
		return;
	launches->stopped = 1;
	for (NSTask *task in [(__bridge NSSet *)launches->tasks allObjects])
		if (task.running)
			mak4_exit_wait(task.processIdentifier, -1);
	release(launches);
}

static int
track(struct mak4_status_launches *launches, NSTask *task, void (^completed)(int))
{
	NSError *error = nil;
	if (!launches || launches->stopped || !completed)
		return 0;
	CFSetAddValue(launches->tasks, (__bridge CFTypeRef)task);
	launches->refs++;
	task.terminationHandler = ^(NSTask *finished) {
		int code = finished.terminationStatus;
		CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
			CFSetRemoveValue(launches->tasks, (__bridge CFTypeRef)finished);
			if (!launches->stopped) completed(code);
			release(launches);
		});
		CFRunLoopWakeUp(CFRunLoopGetMain());
	};
	if ([task launchAndReturnError:&error])
		return 1;
	CFSetRemoveValue(launches->tasks, (__bridge CFTypeRef)task);
	launches->refs--;
	fprintf(stderr, "Panel: %s\n", error.localizedDescription.UTF8String);
	return 0;
}

int
mak4_status_launch(struct mak4_status_launches *launches, NSString *root,
    NSString *state, pid_t pid, void (^finished)(int))
{
	uint64_t birth;

	if (!launches || launches->stopped || !finished ||
	    !(birth = mak4_status_owner_birth(pid)))
		return 0;
	NSFileHandle *log = [NSFileHandle fileHandleForWritingAtPath:
	    [state stringByAppendingPathComponent:@"status.log"]];
	[log seekToEndOfFile];
	NSTask *status = [NSTask new];
	status.executableURL = [NSURL fileURLWithPath:
	    [root stringByAppendingPathComponent:@"build/menubar-status"]];
	status.arguments = @[root, @"on", @"--pid", @(pid).stringValue];
	status.standardInput = NSFileHandle.fileHandleWithNullDevice;
	if (log)
		status.standardOutput = status.standardError = log;
	if (mak4_status_record_add([[state stringByAppendingPathComponent:@"status.pids"]
	    fileSystemRepresentation], pid)) {
		fprintf(stderr, "Panel: cannot record status owner %d\n", pid);
		return 0;
	}
	return track(launches, status, ^(int code) {
		finished(!code && mak4_status_owner_birth(pid) == birth);
		if (code)
			fprintf(stderr, "Panel: pid %d status update failed\n", pid);
	});
}
