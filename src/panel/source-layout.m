#import <AppKit/AppKit.h>
#include <stdint.h>

#include "source-layout.h"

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
	NSMutableArray *wire, *snapshot;
	NSMutableDictionary *encoded;
	NSArray *frames;
	uint64_t generation;

	for (NSString *port in _sent.allKeys)
		if (!layouts[port])
			[self forgetPort:port];
	generation = ++_generation;
	for (NSString *port in layouts) {
		if (generation != _generation)
			return;
		frames = layouts[port];
		if ([_sent[port] isEqual:frames])
			continue;
		wire = [NSMutableArray new];
		snapshot = [NSMutableArray new];
		for (NSDictionary *frame in frames) {
			[snapshot addObject:[frame copy]];
			encoded = [frame mutableCopy];
			if ([frame[@"frame"] isKindOfClass:NSValue.class])
				encoded[@"frame"] = NSStringFromRect([frame[@"frame"] rectValue]);
			if ([frame[@"cell"] isKindOfClass:NSValue.class])
				encoded[@"cell"] = NSStringFromSize([frame[@"cell"] sizeValue]);
			[wire addObject:encoded];
		}
		if (sender && sender(port, wire) && generation == _generation)
			_sent[port] = [snapshot copy];
	}
}
@end
