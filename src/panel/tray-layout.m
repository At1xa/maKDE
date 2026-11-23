#import <Foundation/Foundation.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>

#include "../menubar/status-order.h"
#include "tray-grid.h"
#include "tray-layout.h"

void
mak4_tray_add_keyboard(NSMutableArray *groups, int enabled)
{
	if (!enabled)
		return;
	for (NSDictionary *group in groups)
		for (NSDictionary *item in group[@"surfaces"])
			if ([item isKindOfClass:NSDictionary.class] &&
			    [item[@"applet"] isEqual:@"keyboard"])
				return;
	[groups addObject:@{@"pid": @(getpid()), @"surfaces": @[@{
	    @"window": @0, @"length": @22, @"applet": @"keyboard",
	    @"axLabel": @"Keyboard Input Sources", @"axEnabled": @YES, @"interactive": @YES
	}]}];
}

static void
order(NSMutableArray *items)
{
	size_t count = items.count;
	struct Mak4StatusOrder *keys = calloc(count, sizeof(*keys));
	NSArray *given = [items copy];

	if (!keys) abort();
	for (size_t i = 0; i < count; ++i) {
		NSDictionary *item = given[i];
		keys[i].position = [item[@"position"] isKindOfClass:NSNumber.class] ?
		    [item[@"position"] doubleValue] : HUGE_VAL;
		keys[i].sequence = [item[@"sequence"] isKindOfClass:NSNumber.class] ?
		    [item[@"sequence"] unsignedLongLongValue] :
		    [item[@"window"] unsignedLongLongValue];
		keys[i].index = i;
	}
	mak4_status_order(keys, count);
	for (size_t i = 0; i < count; ++i) items[i] = given[keys[i].index];
	free(keys);
}

NSArray *
mak4_tray_layout(NSArray *groups, int thickness, double *width)
{
	NSMutableArray *items = [NSMutableArray new];
	struct TrayGridItem *cells;
	size_t count, expander = SIZE_MAX;

	*width = 0;
	for (NSDictionary *group in groups) {
		for (NSDictionary *item in group[@"surfaces"]) {
			if (![item isKindOfClass:NSDictionary.class] ||
			    ![item[@"length"] isKindOfClass:NSNumber.class])
				continue;
			NSMutableDictionary *entry = [item mutableCopy];
			entry[@"pid"] = group[@"pid"];
			entry[@"key"] = [NSString stringWithFormat:@"tray/%@/%@",
			    group[@"pid"], item[@"window"]];
			[items addObject:entry];
		}
	}
	if (!(count = items.count))
		return items;
	order(items);
	if (!(cells = calloc(count, sizeof(*cells))))
		abort();
	for (size_t i = 0; i < count; ++i) {
		cells[i].length = [items[i][@"length"] doubleValue];
		if (expander == SIZE_MAX && [items[i][@"applet"] isEqual:@"controlcenter"])
			expander = i;
	}
	*width = tray_grid(cells, count, expander, thickness);
	for (size_t i = 0; i < count; ++i) {
		NSMutableDictionary *entry = items[i];
		entry[@"x"] = @(cells[i].x);
		entry[@"y"] = @(cells[i].y);
		entry[@"width"] = @(cells[i].width);
		entry[@"height"] = @(cells[i].height);
	}
	free(cells);
	return items;
}
