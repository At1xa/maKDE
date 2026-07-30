#import <Foundation/Foundation.h>
#include <stdio.h>
#include <stdlib.h>

static unsigned allocations;
static int refuse;

static CFMutableArrayRef
allocate(CFAllocatorRef allocator, CFIndex capacity,
    const CFArrayCallBacks *callbacks)
{
	++allocations;
	return refuse ? NULL : CFArrayCreateMutable(allocator, capacity, callbacks);
}

#define CFArrayCreateMutable allocate
#include "../src/panel/retired-keys.c"
#undef CFArrayCreateMutable

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

@interface IdentityKey : NSObject<NSCopying>
@end
@implementation IdentityKey
- (id)copyWithZone:(NSZone *)zone
{
	(void)zone;
	return self;
}
@end

int
main(void)
{
	@autoreleasepool {
		NSDictionary *retained = @{@1: @"one", @(UINT64_MAX): @"wide",
		    @(UINT64_MAX - 1): @"other", @"kept": @"kept"};
		NSDictionary *current = @{@1.0: @"one", @"kept": @"kept"};
		NSSet *wanted = [NSSet setWithArray:current.allKeys];
		NSArray *obsolete;
		NSSet *expected = [NSSet setWithObjects:@(UINT64_MAX),
		    @(UINT64_MAX - 1), nil];
		NSMutableDictionary *owned;
		__weak IdentityKey *held;
		unsigned before;

		CHECK(!mak4_retired_dictionary_keys(NULL, NULL));
		CHECK(!mak4_retired_set_keys(NULL, NULL));
		CHECK(!mak4_retired_dictionary_keys((__bridge CFDictionaryRef)@{},
		    (__bridge CFDictionaryRef)current));
		CHECK(!mak4_retired_dictionary_keys((__bridge CFDictionaryRef)retained,
		    (__bridge CFDictionaryRef)retained));
		CHECK(!mak4_retired_set_keys((__bridge CFDictionaryRef)retained,
		    (__bridge CFSetRef)[NSSet setWithArray:retained.allKeys]));
		CHECK(allocations == 0);
		obsolete = CFBridgingRelease(mak4_retired_dictionary_keys(
		    (__bridge CFDictionaryRef)retained, (__bridge CFDictionaryRef)current));
		CHECK([[NSSet setWithArray:obsolete] isEqual:expected]);
		CHECK(allocations == 1);
		obsolete = CFBridgingRelease(mak4_retired_set_keys(
		    (__bridge CFDictionaryRef)retained, (__bridge CFSetRef)wanted));
		CHECK([[NSSet setWithArray:obsolete] isEqual:expected]);
		CHECK(allocations == 2);
		refuse = 1;
		before = allocations;
		CHECK(!mak4_retired_dictionary_keys((__bridge CFDictionaryRef)retained,
		    (__bridge CFDictionaryRef)current));
		CHECK(allocations == before + 1 && retained.count == 4);
		refuse = 0;
		obsolete = CFBridgingRelease(mak4_retired_dictionary_keys(
		    (__bridge CFDictionaryRef)retained, NULL));
		CHECK(obsolete.count == retained.count);
		owned = [NSMutableDictionary new];
		@autoreleasepool {
			IdentityKey *key = [IdentityKey new];

			held = key;
			owned[key] = @YES;
			obsolete = CFBridgingRelease(mak4_retired_set_keys(
			    (__bridge CFDictionaryRef)owned, NULL));
			[owned removeAllObjects];
			key = nil;
			CHECK(held && obsolete.firstObject == held);
			obsolete = nil;
		}
		CHECK(held == nil);
		puts("PASS: no array allocation for unchanged keys, sparse removal, "
		    "wide/numeric equality, retained keys and failed-allocation retry");
	}
	return 0;
}
