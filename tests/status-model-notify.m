#import <AppKit/AppKit.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/menubar/status-model-notify.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

@interface NoticeView : NSView
@property(strong) NSMutableArray *nodes;
@property(copy) void (^changed)(void);
@property unsigned notices;
@end
@implementation NoticeView
- (NSArray<NSView *> *)subviews { return _nodes ?: @[]; }
- (void)fixtureNotice
{
	self.notices++;
	if (self.changed)
		self.changed();
}
@end

int
main(void)
{
	@autoreleasepool {
		NoticeView *root = [NoticeView new];
		NoticeView *first = [NoticeView new];
		__weak NoticeView *released;
		unsigned __block delivered = 0;
		BOOL caught = NO;

		[NSApplication sharedApplication];
		@autoreleasepool {
			NoticeView *second = [NoticeView new];

			released = second;
			second.changed = ^{ delivered++; };
			root.nodes = [@[first, second] mutableCopy];
		}
		first.changed = ^{ [root.nodes removeAllObjects]; };
		mak4_status_model_notify((__bridge void *)root, "fixtureNotice");
		CHECK(root.notices == 1 && first.notices == 1 && delivered == 1);
		CHECK(!released);
		first.changed = nil;
		/* An exception must unwind retained snapshots and detached children. */
		@autoreleasepool {
			NoticeView *second = [NoticeView new];

			released = second;
			root.nodes = [@[first, second] mutableCopy];
		}
		first.changed = ^{
			[root.nodes removeAllObjects];
			@throw [NSException exceptionWithName:@"FixtureNotice"
			    reason:@"callback failed" userInfo:nil];
		};
		@try {
			mak4_status_model_notify((__bridge void *)root,
			    "fixtureNotice");
		} @catch (NSException *exception) {
			CHECK([exception.name isEqual:@"FixtureNotice"]);
			caught = YES;
		}
		CHECK(caught && !released);
		first.changed = nil;
		mak4_status_model_notify(NULL, "fixtureNotice");
		mak4_status_model_notify((__bridge void *)root, NULL);
	}
	puts("PASS: model callbacks preserve sibling delivery and release "
	    "snapshots through mutation and exceptions");
	return 0;
}
