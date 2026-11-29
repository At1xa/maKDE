#define TEST_FOUNDATION
#include "helpers.h"
#import <QuartzCore/QuartzCore.h>

#include "../src/dock/background-layers.h"

@interface MAK4TestLayerDelegate : NSObject
@end
@implementation MAK4TestLayerDelegate
@end

static void
test_dispose_sublayers(void)
{
	CALayer *root = [CALayer layer];
	MAK4TestLayerDelegate *root_delegate = [MAK4TestLayerDelegate new];
	__weak CALayer *weak_child = nil;
	__weak CALayer *weak_nested = nil;
	__weak CALayer *weak_mask = nil;
	__weak CALayer *weak_root_mask = nil;
	__weak MAK4TestLayerDelegate *weak_child_del = nil;
	unsigned i;

	root.frame = CGRectMake(0, 0, 320, 48);
	root.delegate = (id)root_delegate;
	CHECK(!mak4_background_sublayers_empty((__bridge void *)root));
	@autoreleasepool {
		static const char *const names[4] = {
			"material", "shadow", "rim", "capture"
		};
		CALayer *root_mask = [CALayer layer];
		MAK4TestLayerDelegate *child_del = [MAK4TestLayerDelegate new];

		weak_root_mask = root_mask;
		root.mask = root_mask;
		for (i = 0; i < 4; i++) {
			CALayer *child = [CALayer layer];
			CALayer *nested = [CALayer layer];
			CALayer *mask = [CALayer layer];

			child.name = [NSString stringWithUTF8String:names[i]];
			child.delegate = (id)child_del;
			child.mask = mask;
			[child addSublayer:nested];
			[root addSublayer:child];
			if (i == 0) {
				weak_child = child;
				weak_nested = nested;
				weak_mask = mask;
				weak_child_del = child_del;
			}
		}
		CHECK(root.sublayers.count == 4);
		mak4_background_dispose_sublayers((__bridge void *)root);
		[CATransaction flush];
	}
	CHECK(mak4_background_sublayers_empty((__bridge void *)root));
	CHECK(root.delegate == (id)root_delegate);
	CHECK(weak_child == nil && weak_nested == nil);
	CHECK(weak_mask == nil && weak_root_mask == nil);
	CHECK(weak_child_del == nil);
}

int
main(void)
{
	@autoreleasepool {
		CALayer *parent = [CALayer layer];
		NSMutableArray *layers = [NSMutableArray new];
		CALayer *replacement;
		unsigned i;

		for (i = 0; i < 5; i++) {
			CALayer *layer = [CALayer layer];

			layer.hidden = i % 2;
			[layers addObject:layer];
			[parent addSublayer:layer];
		}
		for (i = 0; i < 5; i++) {
			mak4_background_detach(i, (__bridge void *)layers[i]);
			mak4_background_detach(i, (__bridge void *)layers[i]);
		}
		CHECK(parent.sublayers.count == 0);
		CHECK(mak4_background_detached());
		mak4_background_restore();
		CHECK([parent.sublayers isEqual:layers]);
		for (i = 0; i < 5; i++)
			CHECK([layers[i] isHidden] == (BOOL)(i % 2));
		mak4_background_detach(0, (__bridge void *)layers[0]);
		replacement = [CALayer layer];
		[parent insertSublayer:replacement atIndex:0];
		mak4_background_detach(0, (__bridge void *)replacement);
		mak4_background_restore();
		CHECK(parent.sublayers.firstObject == replacement);
		CHECK(![layers[0] superlayer]);
		mak4_background_restore();
		test_dispose_sublayers();
		puts("PASS: background detachment, sibling order, visibility, "
		    "replacement and sublayer disposal");
	}
	return 0;
}
