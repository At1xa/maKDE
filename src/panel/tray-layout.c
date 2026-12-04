#include <CoreFoundation/CoreFoundation.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../menubar/status-order.h"
#include "../objc.h"
#include "tray-grid.h"
#include "tray-layout.h"

static int
is_str(id value, const char *text)
{
	return mak4_kind(value, "NSString") &&
	       !strcmp(MSG(const char *, value, "UTF8String"), text);
}

void
mak4_tray_add_keyboard(id groups, int enabled)
{
	unsigned long i, n, j, sn;
	id g, surfaces, item, entry, list, group;

	if (!enabled)
		return;
	n = mak4_count(groups);
	for (i = 0; i < n; i++) {
		g = mak4_at(groups, i);
		surfaces = mak4_get(g, "surfaces");
		sn = mak4_count(surfaces);
		for (j = 0; j < sn; j++) {
			item = mak4_at(surfaces, j);
			if (mak4_kind(item, "NSDictionary") &&
			    is_str(mak4_get(item, "applet"), "keyboard"))
				return;
		}
	}
	entry = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(entry, "window", mak4_integer(0));
	mak4_put(entry, "length", mak4_integer(22));
	mak4_put(entry, "applet", STR("keyboard"));
	mak4_put(entry, "axLabel", STR("Keyboard Input Sources"));
	mak4_put(entry, "axEnabled", mak4_boolean(1));
	mak4_put(entry, "interactive", mak4_boolean(1));
	list = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, entry);
	group = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(group, "pid", mak4_integer(getpid()));
	mak4_put(group, "surfaces", list);
	MSG1(void, groups, "addObject:", id, group);
}

static void
order(id items)
{
	size_t count = mak4_count(items), i;
	struct Mak4StatusOrder *keys;
	id given, item, pos, seq, win;

	keys = calloc(count, sizeof(*keys));
	if (!keys)
		abort();
	given = MSG(id, items, "copy");
	for (i = 0; i < count; i++) {
		item = mak4_at(given, i);
		pos = mak4_get(item, "position");
		seq = mak4_get(item, "sequence");
		win = mak4_get(item, "window");
		keys[i].position = mak4_kind(pos, "NSNumber") ?
		                           mak4_double(pos) :
		                           HUGE_VAL;
		keys[i].sequence =
			mak4_kind(seq, "NSNumber") ?
				MSG(unsigned long long, seq,
				    "unsignedLongLongValue") :
				(win ? MSG(unsigned long long, win,
				           "unsignedLongLongValue") :
				       0);
		keys[i].index = i;
	}
	mak4_status_order(keys, count);
	for (i = 0; i < count; i++)
		MSG2(void, items,
		     "replaceObjectAtIndex:withObject:", unsigned long, i, id,
		     mak4_at(given, keys[i].index));
	CFRelease(given);
	free(keys);
}

id
mak4_tray_layout(id groups, int thickness, double *width)
{
	id items, g, surfaces, item, e, pid, win;
	struct TrayGridItem *cells;
	size_t count, i, expander = SIZE_MAX;
	unsigned long gi, gn, si, sn;
	char keybuf[128];
	const char *pdesc, *wdesc;

	items = MSG(id, CLS("NSMutableArray"), "array");
	*width = 0;
	gn = mak4_count(groups);
	for (gi = 0; gi < gn; gi++) {
		g = mak4_at(groups, gi);
		surfaces = mak4_get(g, "surfaces");
		sn = mak4_count(surfaces);
		for (si = 0; si < sn; si++) {
			item = mak4_at(surfaces, si);
			if (!mak4_kind(item, "NSDictionary") ||
			    !mak4_kind(mak4_get(item, "length"), "NSNumber"))
				continue;
			e = MSG(id, item, "mutableCopy");
			pid = mak4_get(g, "pid");
			win = mak4_get(item, "window");
			if (pid)
				mak4_put(e, "pid", pid);
			pdesc = pid ? MSG(const char *,
			                  MSG(id, pid, "description"),
			                  "UTF8String") :
			              "(null)";
			wdesc = win ? MSG(const char *,
			                  MSG(id, win, "description"),
			                  "UTF8String") :
			              "(null)";
			snprintf(keybuf, sizeof(keybuf), "tray/%s/%s", pdesc,
			         wdesc);
			mak4_put(e, "key", STR(keybuf));
			MSG1(void, items, "addObject:", id, e);
			CFRelease(e);
		}
	}
	if (!(count = mak4_count(items)))
		return items;
	order(items);
	if (!(cells = calloc(count, sizeof(*cells))))
		abort();
	for (i = 0; i < count; i++) {
		e = mak4_at(items, i);
		cells[i].length = mak4_double(mak4_get(e, "length"));
		if (expander == SIZE_MAX &&
		    is_str(mak4_get(e, "applet"), "controlcenter"))
			expander = i;
	}
	*width = tray_grid(cells, count, expander, thickness);
	for (i = 0; i < count; i++) {
		e = mak4_at(items, i);
		mak4_put(e, "x", mak4_number(cells[i].x));
		mak4_put(e, "y", mak4_number(cells[i].y));
		mak4_put(e, "width", mak4_number(cells[i].width));
		mak4_put(e, "height", mak4_number(cells[i].height));
	}
	free(cells);
	return items;
}
