#import <AppKit/AppKit.h>
#include <stdint.h>
#include <stddef.h>

#include "source-layout.h"
#include "source-layout-state.h"
#include "retired-keys.h"

@interface MAK4SourceSnapshot : NSObject {
@public struct mak4_layout_snapshot *state;
}
@end
@implementation MAK4SourceSnapshot
- (void)dealloc
{
	mak4_layout_snapshot_free(state);
}
@end

@implementation MAK4SourceLayouts {
	NSMutableDictionary *_sent;
	uint64_t _generation;
}
- (instancetype)init
{
	if ((self = [super init]))
		_sent = [NSMutableDictionary new];
	return self;
}
- (void)forgetPort:(NSString *)port
{
	if (port) {
		[_sent removeObjectForKey:port];
		++_generation;
	}
}
- (void)clear
{
	[_sent removeAllObjects];
	++_generation;
}
- (void)publish:(NSDictionary *)layouts
    sender:(BOOL (^)(NSString *, NSArray *))sender
{
	NSMutableArray *wire;
	MAK4SourceSnapshot *snapshot;
	NSMutableDictionary *encoded;
	NSArray *frames, *retired;
	uint64_t generation;

	retired = CFBridgingRelease(mak4_retired_dictionary_keys(
	    (__bridge CFDictionaryRef)_sent, (__bridge CFDictionaryRef)layouts));
	for (NSString *port in retired)
		if (!layouts[port])
			[self forgetPort:port];
	generation = ++_generation;
	for (NSString *port in layouts) {
		if (generation != _generation)
			return;
		frames = layouts[port];
		snapshot = _sent[port];
		if (mak4_layout_snapshot_matches(
		    snapshot ? snapshot->state : NULL,
		    (__bridge CFArrayRef)frames))
			continue;
		snapshot = [MAK4SourceSnapshot new];
		snapshot->state = mak4_layout_snapshot_create(
		    (__bridge CFArrayRef)frames);
		if (!snapshot->state)
			continue;
		wire = [NSMutableArray new];
		for (NSDictionary *frame in frames) {
			encoded = [frame mutableCopy];
			if ([frame[@"frame"] isKindOfClass:NSValue.class])
				encoded[@"frame"] = NSStringFromRect(
				    [frame[@"frame"] rectValue]);
			if ([frame[@"cell"] isKindOfClass:NSValue.class])
				encoded[@"cell"] = NSStringFromSize(
				    [frame[@"cell"] sizeValue]);
			[wire addObject:encoded];
		}
		if (sender && sender(port, wire) && generation == _generation)
			_sent[port] = snapshot;
	}
}
@end
