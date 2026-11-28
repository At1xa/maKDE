#import <Foundation/Foundation.h>
#include <libproc.h>
#include <stdlib.h>
#include <string.h>
#include "status-launch.h"
#include "status-record.h"
#include "exit-wait.h"

struct mak4_status_launches { CFMutableSetRef tasks; unsigned refs; int stopped; };

static void release(struct mak4_status_launches *l) {
	if (--l->refs) return;
	CFRelease(l->tasks); free(l);
}

struct mak4_status_launches *mak4_status_launches_create(void) {
	struct mak4_status_launches *l = calloc(1, sizeof(*l));
	if (!l) return NULL;
	if (!(l->tasks = CFSetCreateMutable(NULL, 0, &kCFTypeSetCallBacks))) { free(l); return NULL; }
	l->refs = 1;
	return l;
}

void mak4_status_launches_stop(struct mak4_status_launches *l) {
	if (!l) return;
	l->stopped = 1;
	for (NSTask *t in [(__bridge NSSet *)l->tasks allObjects]) if (t.running) mak4_exit_wait(t.processIdentifier, -1);
	release(l);
}

static int track(struct mak4_status_launches *l, NSTask *task, void (^completed)(int)) {
	NSError *err = nil;
	if (!l || l->stopped || !completed) return 0;
	CFSetAddValue(l->tasks, (__bridge CFTypeRef)task);
	l->refs++;
	task.terminationHandler = ^(NSTask *finished) {
		int code = finished.terminationStatus;
		CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
			CFSetRemoveValue(l->tasks, (__bridge CFTypeRef)finished);
			if (!l->stopped) completed(code);
			release(l);
		});
		CFRunLoopWakeUp(CFRunLoopGetMain());
	};
	if ([task launchAndReturnError:&err]) return 1;
	CFSetRemoveValue(l->tasks, (__bridge CFTypeRef)task);
	l->refs--;
	fprintf(stderr, "Panel: %s\n", err.localizedDescription.UTF8String);
	return 0;
}

int mak4_status_launch(struct mak4_status_launches *l, NSString *root, NSString *state, pid_t pid, void (^finished)(int)) {
	uint64_t birth;
	if (!l || l->stopped || !finished || !(birth = mak4_status_owner_birth(pid))) return 0;
	NSFileHandle *log = [NSFileHandle fileHandleForWritingAtPath:[state stringByAppendingPathComponent:@"status.log"]];
	[log seekToEndOfFile];
	NSTask *status = [NSTask new];
	status.executableURL = [NSURL fileURLWithPath:[root stringByAppendingPathComponent:@"build/menubar-status"]];
	status.arguments = @[root, @"on", @"--pid", @(pid).stringValue];
	status.standardInput = NSFileHandle.fileHandleWithNullDevice;
	if (log) status.standardOutput = status.standardError = log;
	if (mak4_status_record_add([[state stringByAppendingPathComponent:@"status.pids"] fileSystemRepresentation], pid)) {
		fprintf(stderr, "Panel: cannot record status owner %d\n", pid);
		return 0;
	}
	return track(l, status, ^(int code) {
		finished(!code && mak4_status_owner_birth(pid) == birth);
		if (code) fprintf(stderr, "Panel: pid %d status update failed\n", pid);
	});
}
