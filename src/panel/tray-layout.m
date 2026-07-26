#import <Foundation/Foundation.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include "tray-grid.h"
#include "tray-layout.h"

#define ICON 22

/*
 * The content width an owner reports. An owner that predates "length" and
 * draws its own tray grid has icon items.
 */
static double
contentlength(NSDictionary *item, NSDictionary *group)
{
	if ([item[@"length"] isKindOfClass:NSNumber.class])
		return [item[@"length"] doubleValue];
	if ([group[@"grid"] boolValue])
		return ICON;
	return [item[@"width"] doubleValue];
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
			if (![item isKindOfClass:NSDictionary.class])
				continue;
			entry = [item mutableCopy];
			entry[@"pid"] = group[@"pid"];
			entry[@"length"] = @(contentlength(item, group));
			[items addObject:entry];
		}
	}
	if (!(count = items.count))
		return items;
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
