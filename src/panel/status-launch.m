#import <Foundation/Foundation.h>
#include <libproc.h>
#include <string.h>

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

static NSTask *
task(NSString *state, NSString *executable, NSArray *arguments)
{
	NSFileHandle *log;
	NSTask *task;

	log = [NSFileHandle fileHandleForWritingAtPath:
	    [state stringByAppendingPathComponent:@"status.log"]];
	[log seekToEndOfFile];
	task = [NSTask new];
	task.executableURL = [NSURL fileURLWithPath:executable];
	task.arguments = arguments;
	task.standardInput = NSFileHandle.fileHandleWithNullDevice;
	if (log) {
		task.standardOutput = log;
		task.standardError = log;
	}
	return task;
}

static int
launchstatus(NSString *root, NSString *state, pid_t pid, uint64_t birth,
    void (^finished)(void))
{
	NSTask *status;
	NSError *error = nil;

	status = task(state, [root stringByAppendingPathComponent:
	    @"build/menubar-status"], @[root, @"on", @"--pid",
	    @(pid).stringValue]);
	status.terminationHandler = ^(NSTask *completed) {
		int code = completed.terminationStatus;

		dispatch_async(dispatch_get_main_queue(), ^{
			finished();
			if (code) {
				fprintf(stderr, "Panel: pid %d status update "
				    "failed\n", pid);
				return;
			}
			if (mak4_status_owner_birth(pid) != birth)
				return;
			recordowner(state, pid);
		});
	};
	if ([status launchAndReturnError:&error])
		return 1;
	fprintf(stderr, "Panel: %s\n", error.localizedDescription.UTF8String);
	return 0;
}

/*
 * A relaunched Control Centre or input agent has lost its Oxygen icon views,
 * so its items would take the hosted path with native windows. The icon
 * runtime goes back in first, with the icons menu-bar extras turned on.
 */
static NSTask *
icons(NSString *root, NSString *state, pid_t pid)
{
	char path[PROC_PIDPATHINFO_MAXSIZE];
	const char *name;
	NSString *runtimes, *runtime, *text;
	NSMutableArray *arguments;
	NSMutableDictionary *environment;
	NSTask *load;
	int keyboard;

	if (proc_pidpath(pid, path, sizeof(path)) <= 0)
		return nil;
	name = strrchr(path, '/');
	name = name ? name + 1 : path;
	if (!strcmp(name, "ControlCenter"))
		runtime = @"menubar-icons-cc";
	else if (!strcmp(name, "TextInputMenuAgent"))
		runtime = @"menubar-icons-input";
	else
		return nil;
	keyboard = [runtime isEqual:@"menubar-icons-input"];
	runtimes = state.stringByDeletingLastPathComponent;
	text = [NSString stringWithContentsOfFile:[runtimes
	    stringByAppendingPathComponent:@"menubar-icons.on"]
	    encoding:NSUTF8StringEncoding error:nil];
	arguments = [@[[root stringByAppendingPathComponent:@"src/runtime"],
	    root, runtimes, @"run", runtime, @"1", @"set",
	    [runtimes stringByAppendingPathComponent:@"menubar-icons"]]
	    mutableCopy];
	for (NSString *icon in [text componentsSeparatedByCharactersInSet:
	    NSCharacterSet.whitespaceAndNewlineCharacterSet])
		if (icon.length && [icon isEqual:@"keyboard"] == keyboard)
			[arguments addObject:icon];
	if (arguments.count == 8)
		return nil;
	load = task(state, @"/usr/bin/env", [@[@"luajit"]
	    arrayByAddingObjectsFromArray:arguments]);
	/* The installed tree has no Makefile; its runtimes are built. */
	environment = [NSProcessInfo.processInfo.environment mutableCopy];
	environment[@"MAK4_BUILT"] = @"1";
	load.environment = environment;
	return load;
}

int
mak4_status_launch(NSString *root, NSString *state, pid_t pid,
    void (^finished)(void))
{
	uint64_t birth;
	NSTask *load;
	NSError *error = nil;

	birth = mak4_status_owner_birth(pid);
	if (!birth)
		return 0;
	if (!(load = icons(root, state, pid)))
		return launchstatus(root, state, pid, birth, finished);
	load.terminationHandler = ^(NSTask *completed) {
		int code = completed.terminationStatus;

		dispatch_async(dispatch_get_main_queue(), ^{
			if (code)
				fprintf(stderr, "Panel: pid %d icon runtime "
				    "failed\n", pid);
			if (mak4_status_owner_birth(pid) != birth ||
			    !launchstatus(root, state, pid, birth, finished))
				finished();
		});
	};
	if ([load launchAndReturnError:&error])
		return 1;
	fprintf(stderr, "Panel: %s\n", error.localizedDescription.UTF8String);
	return launchstatus(root, state, pid, birth, finished);
}
