#import <Foundation/Foundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/panel/fade-sources.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

@interface FadeFixture : MAK4FadeSources
@property(nonatomic) unsigned queries;
@property(nonatomic, strong) NSArray *inventory;
@property(nonatomic, copy) NSArray *requested;
@end

@implementation FadeFixture
- (NSArray *)snapshot:(NSArray *)windows
{
	++self.queries;
	self.requested = windows;
	return self.inventory;
}
@end

static NSDictionary *
window(unsigned wid, unsigned pid)
{
	return @{ (id)kCGWindowNumber: @(wid), (id)kCGWindowOwnerPID: @(pid) };
}

int
main(void)
{
	@autoreleasepool {
		FadeFixture *sources;
		NSDictionary *first, *replacement;
		unsigned i, queries;

		sources = [FadeFixture new];
		sources.inventory = @[window(10, 100), window(11, 100),
		    window(12, 200), window(13, 100)];
		first = @{@100: @[@{@"window": @10, @"context": @1},
		    @{@"window": @11, @"context": @2, @"raster": @YES},
		    @{@"window": @12, @"context": @3},
		    @{@"window": @10, @"context": @1}]};
		CHECK([sources updateSurfaces:first]);
		CHECK(([[sources.requested sortedArrayUsingSelector:@selector(compare:)]
		    isEqual:@[@10, @12]]));
		CHECK([[sources windowsOnSpace:7] isEqual:@"10 7\n"]);
		CHECK([[sources windowsOnSpace:8] isEqual:@"10 8\n"]);
		CHECK([[sources windowsOnSpace:0] isEqual:@""]);
		queries = sources.queries;
		CHECK(sources.publicationPending);
		CHECK([sources updateSurfaces:first] && sources.queries == queries);
		sources.publicationPending = NO;
		for (i = 0; i < 100; ++i) {
			CHECK(![sources updateSurfaces:first]);
			CHECK([[sources windowsOnSpace:7] isEqual:@"10 7\n"]);
		}
		CHECK(sources.queries == queries);
		/* Changed pixels and geometry do not change transaction membership. */
		[sources updateSurfaces:@{@100: @[
		    @{@"window": @10, @"context": @50, @"x": @900},
		    @{@"window": @12, @"context": @3}]}];
		CHECK(sources.queries == queries);
		sources.inventory = nil;
		replacement = @{@100: @[@{@"window": @13, @"context": @3}]};
		[sources updateSurfaces:replacement];
		CHECK([[sources windowsOnSpace:7] isEqual:@""]);
		sources.inventory = @[window(13, 100)];
		[sources updateSurfaces:replacement];
		CHECK([[sources windowsOnSpace:7] isEqual:@"13 7\n"]);
		sources.inventory = @[];
		replacement = @{@100: @[@{@"window": @14, @"context": @4}]};
		[sources updateSurfaces:replacement];
		CHECK([[sources windowsOnSpace:7] isEqual:@""]);
		sources.inventory = @[window(14, 100)];
		[sources updateSurfaces:replacement];
		CHECK([[sources windowsOnSpace:7] isEqual:@"14 7\n"]);
		replacement = @{@100: @[@{@"window": @13, @"context": @3}]};
		sources.inventory = @[window(13, 100)];
		[sources updateSurfaces:replacement];
		sources.inventory = nil;
		[sources updateSurfaces:@{@100: @[@{@"window": @13, @"context": @3},
		    @{@"window": @14, @"context": @4}]}];
		CHECK([[sources windowsOnSpace:7] isEqual:@"13 7\n"]);
		sources.inventory = @[window(13, 200)];
		[sources updateSurfaces:replacement];
		CHECK([[sources windowsOnSpace:7] isEqual:@""]);
		[sources updateSurfaces:@{@100: @[@{@"window": @13, @"context": @1}],
		    @200: @[@{@"window": @13, @"context": @2}]}];
		CHECK([[sources windowsOnSpace:7] isEqual:@""]);
		[sources updateSurfaces:@{@100: @[@{@"window": @-1, @"context": @1},
		    @{@"window": @0x100000000ULL, @"context": @1},
		    @{@"window": @13, @"raster": @"bad", @"context": @2},
		    @{@"window": @13, @"context": @0}, NSNull.null]}];
		CHECK([[sources windowsOnSpace:7] isEqual:@""]);
		[sources updateSurfaces:@{}];
		CHECK([[sources windowsOnSpace:7] isEqual:@""]);
	}
	puts("PASS: hosted fade ownership, raster exclusion, unchanged membership, "
	    "snapshot failure and recovery, removal and identity replacement");
	return 0;
}
