#define TEST_FOUNDATION
#include "helpers.h"
#import <QuartzCore/QuartzCore.h>
#include "../src/dock/floor.h"

@interface MKDTestLayerDelegate : NSObject @end
@implementation MKDTestLayerDelegate @end

static void test_dispose_sublayers(void) {
	static const char *const names[4] = { "material", "shadow", "rim", "capture" };
	CALayer *root = [CALayer layer];
	MKDTestLayerDelegate *rdel = [MKDTestLayerDelegate new];
	__weak CALayer *wc = nil;
	__weak CALayer *wn = nil;
	__weak CALayer *wm = nil;
	__weak CALayer *wrm = nil;
	__weak MKDTestLayerDelegate *wd = nil;
	unsigned i;

	root.frame = CGRectMake(0, 0, 320, 48);
	root.delegate = (id)rdel;
	CHECK(!mkd_background_sublayers_empty((__bridge void *)root));
	@autoreleasepool {
		CALayer *rm = [CALayer layer];
		MKDTestLayerDelegate *cd = [MKDTestLayerDelegate new];

		wrm = rm; root.mask = rm;
		for (i = 0; i < 4; i++) {
			CALayer *c = [CALayer layer], *n = [CALayer layer], *m = [CALayer layer];
			c.name = [NSString stringWithUTF8String:names[i]]; c.delegate = (id)cd; c.mask = m;
			[c addSublayer:n]; [root addSublayer:c];
			if (!i) { wc = c; wn = n; wm = m; wd = cd; }
		}
		CHECK(root.sublayers.count == 4);
		mkd_background_dispose_sublayers((__bridge void *)root);
		[CATransaction flush];
	}
	CHECK(mkd_background_sublayers_empty((__bridge void *)root) &&
	    root.delegate == (id)rdel && !wc && !wn && !wm && !wrm && !wd);
}

int main(void) {
	@autoreleasepool {
		CALayer *parent = [CALayer layer], *rep;
		NSMutableArray *layers = [NSMutableArray new];
		unsigned i;

		for (i = 0; i < 5; i++) {
			CALayer *l = [CALayer layer]; l.hidden = i % 2;
			[layers addObject:l]; [parent addSublayer:l];
		}
		for (i = 0; i < 5; i++) {
			mkd_background_detach(i, (__bridge void *)layers[i]);
			mkd_background_detach(i, (__bridge void *)layers[i]);
		}
		CHECK(!parent.sublayers.count && mkd_background_detached());
		mkd_background_restore(); CHECK([parent.sublayers isEqual:layers]);
		for (i = 0; i < 5; i++) CHECK([layers[i] isHidden] == (BOOL)(i % 2));
		mkd_background_detach(0, (__bridge void *)layers[0]);
		rep = [CALayer layer]; [parent insertSublayer:rep atIndex:0];
		mkd_background_detach(0, (__bridge void *)rep);
		mkd_background_restore();
		CHECK(parent.sublayers.firstObject == rep && ![layers[0] superlayer]);
		mkd_background_restore();
		test_dispose_sublayers();
		puts("PASS: background detachment, sibling order, visibility, replacement and sublayer disposal");
	}
	return 0;
}
