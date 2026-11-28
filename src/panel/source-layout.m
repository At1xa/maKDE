#import <AppKit/AppKit.h>
#include <stdint.h>
#include <stddef.h>
#include "source-layout.h"
#include "source-layout-state.h"
#include "retired-keys.h"

@interface MAK4SourceSnapshot : NSObject { @public struct mak4_layout_snapshot *state; }
@end
@implementation MAK4SourceSnapshot
- (void)dealloc { mak4_layout_snapshot_free(state); }
@end

@implementation MAK4SourceLayouts { NSMutableDictionary *_sent; uint64_t _generation; }
- (instancetype)init { if ((self = [super init])) _sent = [NSMutableDictionary new]; return self; }
- (void)forgetPort:(NSString *)port { if (port) { [_sent removeObjectForKey:port]; ++_generation; } }
- (void)clear { [_sent removeAllObjects]; ++_generation; }

- (void)publish:(NSDictionary *)layouts sender:(BOOL (^)(NSString *, NSArray *))sender {
	NSArray *retired = CFBridgingRelease(mak4_retired_dictionary_keys((__bridge CFDictionaryRef)_sent, (__bridge CFDictionaryRef)layouts));
	for (NSString *port in retired) if (!layouts[port]) [self forgetPort:port];
	uint64_t gen = ++_generation;
	for (NSString *port in layouts) {
		if (gen != _generation) return;
		NSArray *frames = layouts[port];
		MAK4SourceSnapshot *snap = _sent[port];
		if (mak4_layout_snapshot_matches(snap ? snap->state : NULL, (__bridge CFArrayRef)frames)) continue;
		snap = [MAK4SourceSnapshot new];
		if (!(snap->state = mak4_layout_snapshot_create((__bridge CFArrayRef)frames))) continue;
		NSMutableArray *wire = [NSMutableArray new];
		for (NSDictionary *f in frames) {
			NSMutableDictionary *enc = [f mutableCopy];
			if ([f[@"frame"] isKindOfClass:NSValue.class] && ![f[@"frame"] isKindOfClass:NSNumber.class])
				enc[@"frame"] = NSStringFromRect([f[@"frame"] rectValue]);
			if ([f[@"cell"] isKindOfClass:NSValue.class] && ![f[@"cell"] isKindOfClass:NSNumber.class])
				enc[@"cell"] = NSStringFromSize([f[@"cell"] sizeValue]);
			[wire addObject:enc];
		}
		if (sender && sender(port, wire) && gen == _generation) _sent[port] = snap;
	}
}
@end
