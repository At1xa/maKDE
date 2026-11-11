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
	[groups addObject:@{@"pid": @(getpid()), @"surfaces": @[
	    @{@"window": @0, @"length": @22, @"applet": @"keyboard",
	    @"axLabel": @"Keyboard Input Sources", @"axEnabled": @YES,
	    @"interactive": @YES}
	]}];
}

/*
 * Apple's order across owners: saved positions from the clock, then the
 * rest by item identity: native window numbers grow over time, and an
 * item created windowless after the runtime started has a larger one.
 */
static void
order(NSMutableArray *items)
{
	struct Mak4StatusOrder *keys;
	NSDictionary *item;
	NSArray *given;
	size_t i, count = items.count;

	if (!(keys = calloc(count, sizeof(*keys))))
		abort();
	given = [items copy];
	for (i = 0; i < count; ++i) {
		item = given[i];
		keys[i].position = [item[@"position"] isKindOfClass:NSNumber.class] ?
		    [item[@"position"] doubleValue] : HUGE_VAL;
		/* A hosted item's window is its later host; owners name the item. */
		keys[i].sequence = [item[@"sequence"] isKindOfClass:NSNumber.class] ?
		    [item[@"sequence"] unsignedLongLongValue] :
		    [item[@"window"] unsignedLongLongValue];
		keys[i].index = i;
	}
	mak4_status_order(keys, count);
	for (i = 0; i < count; ++i)
		items[i] = given[keys[i].index];
	free(keys);
}

NSArray *
mak4_tray_layout(NSArray *groups, int thickness, double *width)
{
	NSMutableArray *items = [NSMutableArray new];
	NSMutableDictionary *entry;
	struct TrayGridItem *cells;
	size_t i, count, expander = SIZE_MAX;

	*width = 0;
	for (NSDictionary *group in groups) {
		for (NSDictionary *item in group[@"surfaces"]) {
			if (![item isKindOfClass:NSDictionary.class] ||
			    ![item[@"length"] isKindOfClass:NSNumber.class])
				continue;
			entry = [item mutableCopy];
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
	for (i = 0; i < count; ++i) {
		entry = items[i];
		cells[i].length = [entry[@"length"] doubleValue];
		if (expander == SIZE_MAX &&
		    [entry[@"applet"] isEqual:@"controlcenter"])
			expander = i;
	}
	*width = tray_grid(cells, count, expander, thickness);
	for (i = 0; i < count; ++i) {
		entry = items[i];
		entry[@"x"] = @(cells[i].x);
		entry[@"y"] = @(cells[i].y);
		entry[@"width"] = @(cells[i].width);
		entry[@"height"] = @(cells[i].height);
	}
	free(cells);
	return items;
}
