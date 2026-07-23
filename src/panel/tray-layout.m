#import <Foundation/Foundation.h>
#include <stdint.h>
#include <stdlib.h>

#include "tray-layout.h"
#include "tray-order.h"

NSArray *
mak4_tray_layout(NSArray *groups, double *width)
{
	NSMutableArray *items = [NSMutableArray new];
	NSMutableDictionary *entry;
	struct Mak4TraySlot *slots;
	double right = 0;
	size_t i, count, tail = SIZE_MAX;

	for (NSDictionary *group in groups) {
		for (NSDictionary *item in group[@"surfaces"]) {
			entry = [item mutableCopy];
			entry[@"pid"] = group[@"pid"];
			entry[@"x"] = @(right + [item[@"x"] doubleValue]);
			[items addObject:entry];
		}
		right -= [group[@"width"] doubleValue];
	}
	*width = -right;
	count = items.count;
	if (!count)
		return items;
	if (!(slots = calloc(count, sizeof(*slots))))
		abort();
	for (i = 0; i < count; ++i) {
		entry = items[i];
		slots[i] = (struct Mak4TraySlot){[entry[@"x"] doubleValue],
		    [entry[@"y"] doubleValue], [entry[@"width"] doubleValue],
		    [entry[@"height"] doubleValue]};
		if (tail == SIZE_MAX && [entry[@"applet"] isEqual:@"controlcenter"])
			tail = i;
	}
	*width += mak4_tray_order(slots, count, tail);
	for (i = 0; i < count; ++i) {
		entry = items[i];
		entry[@"x"] = @(slots[i].x);
		entry[@"y"] = @(slots[i].y);
		entry[@"height"] = @(slots[i].height);
	}
	free(slots);
	return items;
}
