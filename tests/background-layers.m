#import <QuartzCore/QuartzCore.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/dock/background-layers.h"

#define CHECK(e) do { if (!(e)) abort(); } while (0)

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
		puts("PASS: background detachment, sibling order, visibility "
		    "and replacement");
	}
	return 0;
}
