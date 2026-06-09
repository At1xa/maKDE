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
	launches->tasks = CFSetCreateMutable(NULL, 0, &kCFTypeSetCallBacks);
	if (!launches->tasks) {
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
track(struct mak4_status_launches *launches, NSTask *task,
    void (^completed)(int))
{
	NSError *error = nil;

	if (!launches || launches->stopped || !completed)
		return 0;
	CFSetAddValue(launches->tasks, (__bridge CFTypeRef)task);
	launches->refs++;
	task.terminationHandler = ^(NSTask *finished) {
		int code = finished.terminationStatus;

		CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
			CFSetRemoveValue(launches->tasks,
			    (__bridge CFTypeRef)finished);
			if (!launches->stopped)
				completed(code);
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
launchstatus(struct mak4_status_launches *launches, NSString *root,
    NSString *state, pid_t pid, uint64_t birth,
    void (^finished)(int))
{
	NSTask *status;

	if (launches->stopped || mak4_status_owner_birth(pid) != birth)
		return 0;

	status = task(state, [root stringByAppendingPathComponent:
	    @"build/menubar-status"], @[root, @"on", @"--pid",
	    @(pid).stringValue]);
	/* Off reads this record only after the host has drained its launches. */
	if (mak4_status_record_add([[state stringByAppendingPathComponent:
	    @"status.pids"] fileSystemRepresentation], pid)) {
		fprintf(stderr, "Panel: cannot record status owner %d\n", pid);
		return 0;
	}
	return track(launches, status, ^(int code) {
		finished(!code && mak4_status_owner_birth(pid) == birth);
		if (code)
			fprintf(stderr, "Panel: pid %d status update "
			    "failed\n", pid);
	});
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
mak4_status_launch(struct mak4_status_launches *launches,
    NSString *root, NSString *state, pid_t pid,
    void (^finished)(int))
{
	uint64_t birth;
	NSTask *load;

	if (!launches || launches->stopped || !finished)
		return 0;
	birth = mak4_status_owner_birth(pid);
	if (!birth)
		return 0;
	if (!(load = icons(root, state, pid)))
		return launchstatus(launches, root, state, pid, birth, finished);
	if (track(launches, load, ^(int code) {
		if (code)
			fprintf(stderr, "Panel: pid %d icon runtime "
			    "failed\n", pid);
		if (mak4_status_owner_birth(pid) != birth ||
		    !launchstatus(launches, root, state, pid, birth, finished))
			finished(0);
	}))
		return 1;
	return launchstatus(launches, root, state, pid, birth, finished);
}
