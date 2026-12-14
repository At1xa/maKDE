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

static int
has_applet(id item, const char *name)
{
	id applet = mkd_get(item, "applet");

	return mkd_kind(applet, "NSString") &&
	       !strcmp(mkd_utf8(applet), name);
}

void
mkd_tray_add_keyboard(id groups, int enabled)
{
	size_t i, j, count, n;
	id surfaces, item, group;

	if (!enabled)
		return;
	count = mkd_count(groups);
	for (i = 0; i < count; i++) {
		surfaces = mkd_get(mkd_at(groups, i), "surfaces");
		n = mkd_count(surfaces);
		for (j = 0; j < n; j++) {
			item = mkd_at(surfaces, j);
			if (mkd_kind(item, "NSDictionary") &&
			    has_applet(item, "keyboard"))
				return;
		}
	}
	item = mkd_dict();
	MV2(item, "setObject:forKey:", id, mkd_integer(0), id,
	    (id)CFSTR("window"));
	MV2(item, "setObject:forKey:", id, mkd_integer(TRAY_ICON), id,
	    (id)CFSTR("length"));
	MV2(item, "setObject:forKey:", id, (id)CFSTR("keyboard"), id,
	    (id)CFSTR("applet"));
	MV2(item, "setObject:forKey:", id, (id)CFSTR("Keyboard Input Sources"),
	    id, (id)CFSTR("axLabel"));
	MV2(item, "setObject:forKey:", id, mkd_boolean(1), id,
	    (id)CFSTR("axEnabled"));
	MV2(item, "setObject:forKey:", id, mkd_boolean(1), id,
	    (id)CFSTR("interactive"));
	group = mkd_dict();
	MV2(group, "setObject:forKey:", id, mkd_integer(getpid()), id,
	    (id)CFSTR("pid"));
	MV2(group, "setObject:forKey:", id,
	    MSG1(id, CLS("NSArray"), "arrayWithObject:", id, item), id,
	    (id)CFSTR("surfaces"));
	mkd_add(groups, group);
}

static CFStringRef
tray_key(id pid, id window)
{
	if (mkd_kind(pid, "NSNumber") && mkd_kind(window, "NSNumber") &&
	    !CFNumberIsFloatType((CFNumberRef)pid) &&
	    !CFNumberIsFloatType((CFNumberRef)window) && mkd_int(window) >= 0)
		return CFStringCreateWithFormat(
			NULL, NULL, CFSTR("tray/%ld/%llu"), mkd_int(pid),
			mkd_u64v(window));
	return CFStringCreateWithFormat(NULL, NULL, CFSTR("tray/%@/%@"), pid,
	                                window);
}

static void
collect_group(id group, struct MkdStatusOrder *order, size_t *count)
{
	id surfaces = mkd_get(group, "surfaces");
	id pid = mkd_get(group, "pid");
	size_t i, n = mkd_count(surfaces);

	for (i = 0; i < n; i++) {
		id source = mkd_at(surfaces, i);
		id item, window, position, sequence;
		CFStringRef key;

		if (!mkd_kind(source, "NSDictionary") ||
		    !mkd_kind(mkd_get(source, "length"), "NSNumber"))
			continue;
		item = MID(source, "mutableCopy");
		window = mkd_get(source, "window");
		position = mkd_get(source, "position");
		sequence = mkd_get(source, "sequence");
		if (!mkd_kind(sequence, "NSNumber"))
			sequence = window;
		if (pid)
			MV2(item, "setObject:forKey:", id, pid, id,
			    (id)CFSTR("pid"));
		key = tray_key(pid, window);
		MV2(item, "setObject:forKey:", id, (id)key, id,
		    (id)CFSTR("key"));
		CFRelease(key);
		order[*count] = (struct MkdStatusOrder){
			.position = mkd_kind(position, "NSNumber") ?
			                    mkd_double(position) :
			                    HUGE_VAL,
			.sequence = mkd_u64v(sequence),
			.index = *count,
			.value = item
		};
		(*count)++;
	}
}

id
mkd_tray_layout(id groups, int thickness, double *width)
{
	id items = mkd_arr();
	struct MkdStatusOrder *order;
	struct TrayGridItem *cells;
	size_t i, count = mkd_count(groups), capacity = 0, n = 0,
		  expander = SIZE_MAX;

	*width = 0;
	for (i = 0; i < count; i++)
		capacity +=
			mkd_count(mkd_get(mkd_at(groups, i), "surfaces"));
	if (!capacity)
		return items;
	order = calloc(capacity, sizeof(*order));
	cells = calloc(capacity, sizeof(*cells));
	if (!order || !cells)
		abort();
	for (i = 0; i < count; i++)
		collect_group(mkd_at(groups, i), order, &n);
	mkd_status_order(order, n);
	for (i = 0; i < n; i++) {
		id item = order[i].value;
		cells[i].length = mkd_double(mkd_get(item, "length"));
		if (expander == SIZE_MAX && has_applet(item, "controlcenter"))
			expander = i;
	}
	*width = tray_grid(cells, n, expander, thickness);
	for (i = 0; i < n; i++) {
		id item = order[i].value;
		MV2(item, "setObject:forKey:", id, mkd_number(cells[i].x), id,
		    (id)CFSTR("x"));
		MV2(item, "setObject:forKey:", id, mkd_number(cells[i].y), id,
		    (id)CFSTR("y"));
		MV2(item, "setObject:forKey:", id, mkd_number(cells[i].width),
		    id, (id)CFSTR("width"));
		MV2(item, "setObject:forKey:", id,
		    mkd_number(cells[i].height), id, (id)CFSTR("height"));
		mkd_add(items, item);
		CFRelease(item);
	}
	free(order);
	free(cells);
	return items;
}
