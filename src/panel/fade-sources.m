#import <Foundation/Foundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>

#include "fade-sources.h"
#include "window-query.h"

static int
identifier(id value, uint64_t maximum)
{
	double number;

	if (![value isKindOfClass:NSNumber.class])
		return 0;
	number = [value doubleValue];
	return isfinite(number) && number > 0 && number <= maximum &&
	    floor(number) == number;
}

@implementation MAK4FadeSources {
	NSDictionary *_declared;
	NSDictionary *_accepted;
	NSArray *_windows;
	BOOL _dirty;
}

- (NSArray *)snapshot:(NSArray *)windows
{
	return CFBridgingRelease(mak4_window_descriptions(
	    (__bridge CFArrayRef)windows));
}

- (BOOL)updateSurfaces:(NSDictionary *)surfaces
{
	NSMutableDictionary *declared, *accepted, *owners;
	NSMutableSet *conflicts;
	NSArray *snapshot;
	id group, item, window;
	BOOL retry = NO;
	BOOL changed;
	NSArray *windows;

	declared = [NSMutableDictionary new];
	conflicts = [NSMutableSet new];
	for (id pid in surfaces) {
		group = surfaces[pid];
		if (!identifier(pid, INT_MAX) || ![group isKindOfClass:NSArray.class])
			continue;
		for (item in group) {
			if (![item isKindOfClass:NSDictionary.class] ||
			    (item[@"raster"] && ![item[@"raster"] isKindOfClass:NSNumber.class]) ||
			    [item[@"raster"] boolValue] ||
			    !identifier(item[@"context"], UINT32_MAX) ||
			    !identifier(item[@"window"], UINT32_MAX))
				continue;
			window = @([item[@"window"] unsignedIntValue]);
			if (declared[window] && ![declared[window] isEqual:pid])
				[conflicts addObject:window];
			declared[window] = pid;
		}
	}
	[declared removeObjectsForKeys:conflicts.allObjects];
	if (!_dirty && [_declared isEqual:declared])
		return self.publicationPending;
	accepted = [NSMutableDictionary new];
	for (window in _accepted)
		if ([_accepted[window] isEqual:declared[window]])
			accepted[window] = declared[window];
	/* A failed snapshot can keep known survivors, never a removed ID. */
	snapshot = declared.count ? [self snapshot:declared.allKeys] : @[];
	if (snapshot) {
		owners = [NSMutableDictionary new];
		for (NSDictionary *info in snapshot)
			if (info[(id)kCGWindowNumber] && info[(id)kCGWindowOwnerPID])
				owners[info[(id)kCGWindowNumber]] = info[(id)kCGWindowOwnerPID];
		[accepted removeAllObjects];
		for (window in declared) {
			if ([owners[window] isEqual:declared[window]])
				accepted[window] = declared[window];
			else if (!owners[window])
				retry = YES;
		}
	}
	_declared = [declared copy];
	_accepted = [accepted copy];
	windows = [accepted.allKeys sortedArrayUsingSelector:@selector(compare:)];
	changed = ![_windows isEqual:windows];
	_windows = windows;
	_dirty = snapshot == nil || retry;
	self.publicationPending |= changed;
	return self.publicationPending;
}

- (NSString *)windowsOnSpace:(uint64_t)space
{
	NSMutableString *result;

	result = [NSMutableString new];
	if (space)
		for (NSNumber *window in _windows)
			[result appendFormat:@"%u %llu\n", window.unsignedIntValue,
			    (unsigned long long)space];
	return result;
}
@end
