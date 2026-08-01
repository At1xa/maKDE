#import <Foundation/Foundation.h>

#include "status-launch.h"
#include "status-record.h"

static void
recordowner(NSString *state, pid_t pid)
{
	NSString *record;
	NSFileHandle *out;
	NSData *line;

	record = [state stringByAppendingPathComponent:@"status.pids"];
	out = [NSFileHandle fileHandleForWritingAtPath:record];
	if (!out) {
		[NSFileManager.defaultManager createFileAtPath:record
		    contents:nil attributes:nil];
		out = [NSFileHandle fileHandleForWritingAtPath:record];
	}
	line = [[@(pid).stringValue stringByAppendingString:@"\n"]
	    dataUsingEncoding:NSUTF8StringEncoding];
	[out seekToEndOfFile];
	[out writeData:line];
	[out closeFile];
}

int
mak4_status_launch(NSString *root, NSString *state, pid_t pid,
    void (^finished)(void))
{
	uint64_t birth;
	NSFileHandle *log;
	NSTask *task;
	NSError *error = nil;

	birth = mak4_status_owner_birth(pid);
	if (!birth)
		return 0;
	log = [NSFileHandle fileHandleForWritingAtPath:
	    [state stringByAppendingPathComponent:@"status.log"]];
	[log seekToEndOfFile];
	task = [NSTask new];
	task.executableURL = [NSURL fileURLWithPath:
	    [root stringByAppendingPathComponent:@"build/menubar-status"]];
	task.arguments = @[root, @"on", @"--pid", @(pid).stringValue];
	task.standardInput = NSFileHandle.fileHandleWithNullDevice;
	if (log) {
		task.standardOutput = log;
		task.standardError = log;
	}
	task.terminationHandler = ^(NSTask *completed) {
		int status = completed.terminationStatus;

		dispatch_async(dispatch_get_main_queue(), ^{
			finished();
			if (status) {
				fprintf(stderr, "Panel: pid %d status update "
				    "failed\n", pid);
				return;
			}
			if (mak4_status_owner_birth(pid) != birth)
				return;
			recordowner(state, pid);
		});
	};
	if ([task launchAndReturnError:&error])
		return 1;
	fprintf(stderr, "Panel: %s\n", error.localizedDescription.UTF8String);
	return 0;
}
