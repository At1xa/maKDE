#import "dock-badges.h"
#include <signal.h>
#include <stdio.h>
#include <unistd.h>

@implementation MAK4DockBadges {
	NSString *_daemon, *_service;
	NSTask *_task;
	dispatch_semaphore_t _exited;
	NSMutableData *_pending;
	/*
	 * pid -> @[pidVersion, label]: an event for an older incarnation of a
	 * reused pid never removes the newer process's badge.
	 */
	NSMutableDictionary<NSNumber *, NSArray *> *_owners;
	NSUInteger _generation;
	BOOL _serving;
}

- (instancetype)initWithDaemon:(NSString *)path service:(NSString *)service
{
	if ((self = [super init])) {
		_daemon = [path copy];
		_service = [service copy];
		_pending = [NSMutableData new];
		_owners = [NSMutableDictionary new];
	}
	return self;
}

- (BOOL)running
{
	return _task.running;
}

- (NSDictionary<NSNumber *, NSString *> *)badges
{
	NSMutableDictionary *labels =
	    [NSMutableDictionary dictionaryWithCapacity:_owners.count];

	[_owners enumerateKeysAndObjectsUsingBlock:
	    ^(NSNumber *pid, NSArray *owner, BOOL *stop) {
		(void)stop;
		labels[pid] = owner[1];
	}];
	return labels;
}

- (void)publish
{
	if (self.changed)
		self.changed(self.badges);
}

- (void)receive:(NSData *)line
{
	id event, label;
	NSNumber *pid, *version;
	NSString *kind;
	NSArray *current, *next;

	NSAssert(NSThread.isMainThread, @"Badges run on the main thread");
	event = [NSJSONSerialization JSONObjectWithData:line options:0
	    error:nil];
	if (![event isKindOfClass:NSDictionary.class])
		return;
	if ([event[@"event"] isEqual:@"listening"]) {
		if (self.ready)
			self.ready();
		return;
	}
	if ([event[@"event"] isEqual:@"serving"]) {
		_serving = YES;
		return;
	}
	pid = event[@"pid"];
	version = event[@"pidVersion"];
	kind = event[@"event"];
	label = event[@"label"];
	if (![pid isKindOfClass:NSNumber.class] || pid.intValue <= 0 ||
	    ![version isKindOfClass:NSNumber.class] ||
	    ![kind isKindOfClass:NSString.class])
		return;
	current = _owners[pid];
	if ([kind isEqual:@"set"] && [label isKindOfClass:NSString.class]) {
		next = @[version, label];
		if ([current isEqual:next])
			return;
		_owners[pid] = next;
	} else if ([kind isEqual:@"clear"] || [kind isEqual:@"exit"]) {
		if (!current || ![current[0] isEqual:version])
			return;
		[_owners removeObjectForKey:pid];
	} else {
		return;
	}
	[self publish];
}

- (void)consume:(NSData *)data
{
	NSUInteger offset = 0, generation = _generation;
	NSData *newline = [NSData dataWithBytes:"\n" length:1];
	NSRange end;
	NSData *line;

	[_pending appendData:data];
	for (;;) {
		end = [_pending rangeOfData:newline options:0
		    range:NSMakeRange(offset, _pending.length - offset)];
		if (end.location == NSNotFound)
			break;
		line = [_pending subdataWithRange:
		    NSMakeRange(offset, end.location - offset)];
		offset = end.location + 1;
		[self receive:line];
		if (_generation != generation)
			return;
	}
	if (offset)
		[_pending replaceBytesInRange:NSMakeRange(0, offset)
		    withBytes:NULL length:0];
	/* The daemon's lines are short; an unterminated flood is not a badge. */
	if (_pending.length > 64 * 1024)
		_pending.length = 0;
}

- (BOOL)start:(NSError **)error
{
	NSTask *task;
	NSMutableDictionary *environment;
	NSPipe *output;
	NSUInteger generation;
	__weak MAK4DockBadges *weak = self;
	dispatch_semaphore_t exited;

	NSAssert(NSThread.isMainThread, @"Badges run on the main thread");
	if (_task.running)
		return YES;
	if (_task)
		[self stop];
	_serving = NO;
	task = [NSTask new];
	task.executableURL = [NSURL fileURLWithPath:_daemon];
	task.arguments = @[_service];
	environment = [NSProcessInfo.processInfo.environment mutableCopy];
	/* The daemon exits with us. */
	environment[@"MAK4_DOCK_PARENT_PID"] =
	    [NSString stringWithFormat:@"%d", getpid()];
	task.environment = environment;
	output = [NSPipe pipe];
	task.standardOutput = output;
	task.standardInput = NSFileHandle.fileHandleWithNullDevice;
	generation = ++_generation;
	output.fileHandleForReading.readabilityHandler =
	    ^(NSFileHandle *handle) {
		NSData *data = handle.availableData;

		if (!data.length) {
			handle.readabilityHandler = nil;
			return;
		}
		dispatch_async(dispatch_get_main_queue(), ^{
			MAK4DockBadges *owner = weak;

			if (owner && owner->_generation == generation)
				[owner consume:data];
		});
	};
	exited = dispatch_semaphore_create(0);
	task.terminationHandler = ^(NSTask *ended) {
		int status = ended.terminationStatus;

		/* Signal before main-thread cleanup: stop runs on main. */
		dispatch_semaphore_signal(exited);
		dispatch_async(dispatch_get_main_queue(), ^{
			MAK4DockBadges *owner = weak;
			BOOL served;

			if (!owner || owner->_generation != generation)
				return;
			fprintf(stderr, "Panel badges: mak4-dockd exited (%d);"
			    " badges cleared\n", status);
			owner->_task = nil;
			owner->_pending.length = 0;
			if (owner->_owners.count) {
				[owner->_owners removeAllObjects];
				[owner publish];
			}
			served = owner->_serving;
			owner->_serving = NO;
			if (owner.died)
				owner.died(served);
		});
	};
	if (![task launchAndReturnError:error]) {
		output.fileHandleForReading.readabilityHandler = nil;
		return NO;
	}
	_task = task;
	_exited = exited;
	return YES;
}

- (void)stop
{
	NSTask *task;

	NSAssert(NSThread.isMainThread, @"Badges run on the main thread");
	++_generation;
	task = _task;
	((NSPipe *)task.standardOutput)
	    .fileHandleForReading.readabilityHandler = nil;
	/*
	 * Finish releasing the receive right before another start claims the
	 * name. Bound shutdown even if a child is wedged.
	 */
	if (task.running) {
		[task terminate];
		if (dispatch_semaphore_wait(_exited,
		    dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC)) &&
		    task.running) {
			fprintf(stderr, "Panel badges: mak4-dockd %d ignored "
			    "SIGTERM for 1s; sending SIGKILL\n",
			    task.processIdentifier);
			kill(task.processIdentifier, SIGKILL);
			dispatch_semaphore_wait(_exited,
			    dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC));
		}
	}
	_task = nil;
	_exited = nil;
	_pending.length = 0;
	if (_owners.count) {
		[_owners removeAllObjects];
		[self publish];
	}
}

- (void)dealloc
{
	if (_task.running)
		[_task terminate];
	((NSPipe *)_task.standardOutput)
	    .fileHandleForReading.readabilityHandler = nil;
}

@end
