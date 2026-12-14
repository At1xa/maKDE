#include <CoreFoundation/CoreFoundation.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../menubar/status-order.h"
#include "../objc.h"
#include "tray-grid.h"
#include "tray-layout.h"

/* Layout dictionaries live entirely in the panel executable. */
#define PUT(d, key, value) \
        MV2(d, "setObject:forKey:", id, value, id, (id)CFSTR(key))

static int
has_applet(id item, const char *name)
{
	id applet = mak4_get(item, "applet");

	return mak4_kind(applet, "NSString") &&
	       !strcmp(mak4_utf8(applet), name);
}

void
mak4_tray_add_keyboard(id groups, int enabled)
{
	size_t i, j, count, n;
	id surfaces, item, group;

	if (!enabled)
		return;
	count = mak4_count(groups);
	for (i = 0; i < count; i++) {
		surfaces = mak4_get(mak4_at(groups, i), "surfaces");
		n = mak4_count(surfaces);
		for (j = 0; j < n; j++) {
			item = mak4_at(surfaces, j);
			if (mak4_kind(item, "NSDictionary") &&
			    has_applet(item, "keyboard"))
				return;
		}
	}
	item = mak4_dict();
	PUT(item, "window", mak4_integer(0));
	PUT(item, "length", mak4_integer(TRAY_ICON));
	PUT(item, "applet", (id)CFSTR("keyboard"));
	PUT(item, "axLabel", (id)CFSTR("Keyboard Input Sources"));
	PUT(item, "axEnabled", mak4_boolean(1));
	PUT(item, "interactive", mak4_boolean(1));
	group = mak4_dict();
	PUT(group, "pid", mak4_integer(getpid()));
	PUT(group, "surfaces",
	    MSG1(id, CLS("NSArray"), "arrayWithObject:", id, item));
	mak4_add(groups, group);
}

static CFStringRef
tray_key(id pid, id window)
{
	if (mak4_kind(pid, "NSNumber") && mak4_kind(window, "NSNumber") &&
	    !CFNumberIsFloatType((CFNumberRef)pid) &&
	    !CFNumberIsFloatType((CFNumberRef)window) && mak4_int(window) >= 0)
		return CFStringCreateWithFormat(
			NULL, NULL, CFSTR("tray/%ld/%llu"), mak4_int(pid),
			mak4_u64v(window));
	return CFStringCreateWithFormat(NULL, NULL, CFSTR("tray/%@/%@"), pid,
	                                window);
}

static void
collect_group(id group, struct Mak4StatusOrder *order, size_t *count)
{
	id surfaces = mak4_get(group, "surfaces");
	id pid = mak4_get(group, "pid");
	size_t i, n = mak4_count(surfaces);

	for (i = 0; i < n; i++) {
		id source = mak4_at(surfaces, i);
		id item, window, position, sequence;
		CFStringRef key;

		if (!mak4_kind(source, "NSDictionary") ||
		    !mak4_kind(mak4_get(source, "length"), "NSNumber"))
			continue;
		item = MID(source, "mutableCopy");
		window = mak4_get(source, "window");
		position = mak4_get(source, "position");
		sequence = mak4_get(source, "sequence");
		if (!mak4_kind(sequence, "NSNumber"))
			sequence = window;
		if (pid)
			PUT(item, "pid", pid);
		key = tray_key(pid, window);
		PUT(item, "key", (id)key);
		CFRelease(key);
		order[*count] = (struct Mak4StatusOrder){
			.position = mak4_kind(position, "NSNumber") ?
			                    mak4_double(position) :
			                    HUGE_VAL,
			.sequence = mak4_u64v(sequence),
			.index = *count,
			.value = item
		};
		(*count)++;
	}
}

id
mak4_tray_layout(id groups, int thickness, double *width)
{
	id items = mak4_arr();
	struct Mak4StatusOrder *order;
	struct TrayGridItem *cells;
	size_t i, count = mak4_count(groups), capacity = 0, n = 0,
		  expander = SIZE_MAX;

	*width = 0;
	for (i = 0; i < count; i++)
		capacity +=
			mak4_count(mak4_get(mak4_at(groups, i), "surfaces"));
	if (!capacity)
		return items;
	order = calloc(capacity, sizeof(*order));
	cells = calloc(capacity, sizeof(*cells));
	if (!order || !cells)
		abort();
	for (i = 0; i < count; i++)
		collect_group(mak4_at(groups, i), order, &n);
	mak4_status_order(order, n);
	for (i = 0; i < n; i++) {
		id item = order[i].value;
		cells[i].length = mak4_double(mak4_get(item, "length"));
		if (expander == SIZE_MAX && has_applet(item, "controlcenter"))
			expander = i;
	}
	*width = tray_grid(cells, n, expander, thickness);
	for (i = 0; i < n; i++) {
		id item = order[i].value;
		PUT(item, "x", mak4_number(cells[i].x));
		PUT(item, "y", mak4_number(cells[i].y));
		PUT(item, "width", mak4_number(cells[i].width));
		PUT(item, "height", mak4_number(cells[i].height));
		mak4_add(items, item);
		CFRelease(item);
	}
	free(order);
	free(cells);
	return items;
}
