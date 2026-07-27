#import <AppKit/AppKit.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/panel/task-model.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

@interface ModelActor : NSObject
@property pid_t processIdentifier;
@property NSApplicationActivationPolicy activationPolicy;
@property(strong) NSURL *bundleURL;
@end
@implementation ModelActor
@end

@interface ModelSource : NSObject <MAK4TaskModelSource>
@property(copy) NSArray *items, *next;
@property NSUInteger revision, reads;
@property BOOL fail;
@property(strong) ModelActor *actor;
@property(copy) void (^duringSnapshot)(void);
@end
@implementation ModelSource
- (NSArray *)snapshot {
	++self.reads;
	if (self.fail)
		@throw [NSException exceptionWithName:@"fixture" reason:nil
		    userInfo:nil];
	if (self.duringSnapshot)
		self.duringSnapshot();
	return self.next;
}
- (NSRunningApplication *)activeApplication {
	return (NSRunningApplication *)self.actor;
}
@end

int
main(void)
{
	@autoreleasepool {
		struct mak4_task_model_state state = {0};
		ModelSource *source = [ModelSource new];
		ModelActor *actor = [ModelActor new];
		NSArray *next = nil, *previous;
		NSDictionary *a, *b, *replacement;
		NSUInteger reads;

		a = @{@"pids":@[@10, @11], @"url":@"file:///Apps/A.app",
		    @"active":@YES, @"label":@"A"};
		b = @{@"pids":@[@20], @"url":@"file:///Apps/B.app",
		    @"active":@NO, @"label":@"B"};
		source.items = @[a, b];
		source.actor = actor;
		actor.processIdentifier = 20;
		actor.bundleURL = [NSURL fileURLWithPath:@"/Apps/B.app"];
		actor.activationPolicy = NSApplicationActivationPolicyRegular;
		CHECK(mak4_task_model_prepare(&state, source, &next));
		CHECK(!source.reads && ![next[0][@"active"] boolValue]);
		CHECK([next[1][@"active"] boolValue]);
		CHECK([next[0][@"label"] isEqual:@"A"]);
		source.items = next;
		++source.revision;
		CHECK(!mak4_task_model_prepare(&state, source, &next));
		CHECK(!source.reads);
		actor.processIdentifier = 11;
		actor.bundleURL = [NSURL fileURLWithPath:@"/Apps/A.app"];
		CHECK(mak4_task_model_prepare(&state, source, &next));
		CHECK([next[0][@"active"] boolValue] && !source.reads);

		replacement = @{@"pids":@[@20], @"url":@"file:///Apps/New.app",
		    @"active":@YES, @"label":@"New"};
		actor.processIdentifier = 20;
		actor.bundleURL = [NSURL fileURLWithPath:@"/Apps/New.app"];
		source.next = @[replacement];
		CHECK(mak4_task_model_prepare(&state, source, &next));
		CHECK(source.reads == 1 && next == source.next);
		source.items = next;
		++source.revision;
		reads = source.reads;
		mak4_task_model_notice(&state,
		    NSWorkspaceDidHideApplicationNotification);
		mak4_task_model_notice(&state,
		    NSWorkspaceDidActivateApplicationNotification);
		CHECK(!mak4_task_model_prepare(&state, source, &next));
		CHECK(source.reads == reads + 1 && !state.structural);

		previous = source.items;
		source.fail = YES;
		mak4_task_model_changed(&state);
		CHECK(!mak4_task_model_prepare(&state, source, &next));
		CHECK(source.items == previous && state.structural);
		source.fail = NO;
		source.next = nil;
		CHECK(!mak4_task_model_prepare(&state, source, &next));
		CHECK(state.structural && source.items == previous);
		source.next = @[a, b];
		CHECK(mak4_task_model_prepare(&state, source, &next));
		CHECK(!state.structural && next == source.next);

		mak4_task_model_changed(&state);
		__weak ModelSource *weak = source;
		source.duringSnapshot = ^{
			weak.items = @[];
			++weak.revision;
		};
		CHECK(!mak4_task_model_prepare(&state, source, &next));
		CHECK(!source.items.count);
		source.duringSnapshot = nil;
		puts("PASS: activation-only selection, grouped tasks, unchanged"
		    " identity, PID replacement, structural bursts, failure/recovery"
		    " and nested newer publication");
	}
	return 0;
}
