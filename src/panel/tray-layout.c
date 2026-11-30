#include <CoreFoundation/CoreFoundation.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "../menubar/menubar-items.h"
#include "../menubar/status-order.h"
#include "../objc.h"
#include "tray-grid.h"
#include "tray-layout.h"

/* Layout dictionaries live entirely in the panel executable. */

struct tray_entry {
	struct MkdStatusOrder order;
	int rank;
};

static const char *
item_applet(id item)
{
	id applet = mkd_get(item, "applet");

	return mkd_kind(applet, "NSString") ? mkd_utf8(applet) : NULL;
}

static int
has_applet(id item, const char *name)
{
	const char *ap = item_applet(item);

	return ap && !strcmp(ap, name);
}

/* Matches KDE Plasma 6 SortedSystemTrayModel (right-to-left grid indices:
 * expander=0, Hardware=1, SystemServices=2, Notifications/Focus=3,
 * Communications=4, 3rd-party SNIs=5). */
static int
tray_sort_rank(const char *ap)
{
	const struct mkd_menubar_item *it = mkd_menubar_item_find(ap);

	if (!it)
		return 5;
	if (it->placement == MKD_ITEM_TRAY_EXPANDER)
		return 0;
	switch (it->category) {
	case MKD_TRAY_CAT_HARDWARE:
		return 1;
	case MKD_TRAY_CAT_SERVICES:
		return (it->flags & MKD_ITEM_NOTIFY_FIRST) ? 3 : 2;
	case MKD_TRAY_CAT_COMMS:
		return 4;
	case MKD_TRAY_CAT_APP:
	case MKD_TRAY_CAT_UNKNOWN:
		return 5;
	}
	return 5;
}

static int
entry_before(const struct tray_entry *a, const struct tray_entry *b)
{
	if (a->rank != b->rank)
		return a->rank < b->rank;
	return mkd_status_before(&a->order, &b->order);
}

static void
sort_entries(struct tray_entry *items, size_t count)
{
	size_t i, j;

	for (i = 1; i < count; i++) {
		struct tray_entry cur = items[i];

		for (j = i; j > 0 && entry_before(&cur, &items[j - 1]); j--)
			items[j] = items[j - 1];
		items[j] = cur;
	}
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
collect_group(id group, struct tray_entry *tray, size_t *tray_n)
{
	id surfaces = mkd_get(group, "surfaces");
	id pid = mkd_get(group, "pid");
	size_t i, n = mkd_count(surfaces);

	for (i = 0; i < n; i++) {
		id source = mkd_at(surfaces, i);
		id item, window, position, sequence;
		const char *ap;
		struct tray_entry e;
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
		ap = item_applet(item);
		e.order = (struct MkdStatusOrder){
			.position = mkd_kind(position, "NSNumber") ?
			                    mkd_double(position) :
			                    HUGE_VAL,
			.sequence = mkd_u64v(sequence),
			.index = *tray_n,
			.value = item
		};
		e.rank = tray_sort_rank(ap);
		tray[(*tray_n)++] = e;
	}
}

static void
set_item_frame(id item, double x, double y, double w, double h)
{
	MV2(item, "setObject:forKey:", id, mkd_number(x), id, (id)CFSTR("x"));
	MV2(item, "setObject:forKey:", id, mkd_number(y), id, (id)CFSTR("y"));
	MV2(item, "setObject:forKey:", id, mkd_number(w), id,
	    (id)CFSTR("width"));
	MV2(item, "setObject:forKey:", id, mkd_number(h), id,
	    (id)CFSTR("height"));
}

static int
item_in_list(id item, id list)
{
	static const char *const fields[3] = { "applet", "autosaveName",
	                                       "axLabel" };
	size_t i, j, n;

	if (!mkd_kind(list, "NSArray") || !(n = mkd_count(list)))
		return 0;
	for (j = 0; j < 3; j++) {
		id v = mkd_get_string(item, fields[j]);
		const char *s = mkd_kind(v, "NSString") ? mkd_utf8(v) : NULL;

		if (!s || !*s)
			continue;
		for (i = 0; i < n; i++) {
			id el = mkd_at(list, i);
			const char *es =
				mkd_kind(el, "NSString") ? mkd_utf8(el) : NULL;

			if (es && !strcasecmp(s, es))
				return 1;
		}
	}
	return 0;
}

static void
reverse_non_expander(struct tray_entry *tray, size_t tray_n)
{
	size_t lo = 0, hi;

	while (lo < tray_n && tray[lo].rank == 0)
		lo++;
	if (tray_n <= lo + 1)
		return;
	for (hi = tray_n - 1; lo < hi; lo++, hi--) {
		struct tray_entry tmp = tray[lo];

		tray[lo] = tray[hi];
		tray[hi] = tmp;
	}
}

static double
layout_kept(const struct tray_entry *tray, const uint8_t *dropped,
            size_t tray_n, int thickness, struct TrayGridConfig gcfg,
            struct TrayGridItem *cells, size_t *kept_out)
{
	size_t i, kept = 0, expander = SIZE_MAX;

	for (i = 0; i < tray_n; i++) {
		id item;

		if (dropped && dropped[i])
			continue;
		item = tray[i].order.value;
		cells[kept] = (struct TrayGridItem){
			.length = mkd_double(mkd_get(item, "length"))
		};
		if (expander == SIZE_MAX && has_applet(item, "controlcenter"))
			expander = kept;
		kept++;
	}
	*kept_out = kept;
	return kept ? tray_grid_cfg(cells, kept, expander, thickness, gcfg) :
	              0.0;
}

static size_t
pick_evict_victim(const struct tray_entry *tray, const uint8_t *dropped,
                  size_t tray_n, id shown_items)
{
	size_t i, victim = SIZE_MAX;
	int best_tier = 100;

	for (i = 0; i < tray_n; i++) {
		int tier;

		if (dropped[i])
			continue;
		if (item_in_list(tray[i].order.value, shown_items))
			continue;
		tier = mkd_menubar_item_evict_tier(
			item_applet(tray[i].order.value));
		if (tier < 0)
			continue;
		/* Lower tier evicts first; within a tier, evict leftmost
		 * (highest index in right-to-left sorted tray) first. */
		if (tier < best_tier || (tier == best_tier && i > victim)) {
			best_tier = tier;
			victim = i;
		}
	}
	return victim;
}

id
mkd_tray_layout_fit_cfg(id groups, int thickness, double max_width,
                        const struct MkdTrayLayoutConfig *cfg, double *width)
{
	struct MkdTrayLayoutConfig def = { TRAY_ICON_SPACING, 0, 0, 0, 0, 0 };
	const struct MkdTrayLayoutConfig *c = cfg ? cfg : &def;
	struct TrayGridConfig gcfg = { c->icon_spacing, c->scale_to_fit };
	id items = mkd_arr();
	struct tray_entry *tray;
	struct TrayGridItem *cells = NULL;
	uint8_t *dropped = NULL;
	size_t i, ki, count = mkd_count(groups), capacity = 0;
	size_t tray_n = 0, kept = 0;
	double tray_w = 0.0;
	int icon_sz = 0;

	*width = 0;
	if (thickness <= 0)
		return items;
	for (i = 0; i < count; i++)
		capacity += mkd_count(mkd_get(mkd_at(groups, i), "surfaces"));
	if (!capacity)
		return items;
	tray = calloc(capacity, sizeof(*tray));
	if (!tray)
		abort();
	for (i = 0; i < count; i++)
		collect_group(mkd_at(groups, i), tray, &tray_n);
	sort_entries(tray, tray_n);
	if (c->reverse_order)
		reverse_non_expander(tray, tray_n);
	if (tray_n) {
		cells = calloc(tray_n, sizeof(*cells));
		dropped = calloc(tray_n, sizeof(*dropped));
		if (!cells || !dropped)
			abort();
		if (!c->show_all && mkd_count(c->hidden_items)) {
			for (i = 0; i < tray_n; i++)
				if (tray[i].rank > 0 &&
				    item_in_list(tray[i].order.value,
				                 c->hidden_items))
					dropped[i] = 1;
		}
		tray_w = layout_kept(tray, dropped, tray_n, thickness, gcfg,
		                     cells, &kept);
		if (isfinite(max_width) && max_width >= 0.0) {
			while (tray_w > max_width) {
				size_t victim = pick_evict_victim(
					tray, dropped, tray_n, c->shown_items);

				if (victim == SIZE_MAX)
					break;
				dropped[victim] = 1;
				tray_w = layout_kept(tray, dropped, tray_n,
				                     thickness, gcfg, cells,
				                     &kept);
			}
		}
		if (c->scale_to_fit)
			icon_sz = tray_grid_metrics_cfg(thickness, kept, gcfg)
			                  .iconSize;
		for (i = 0, ki = 0; i < tray_n; i++) {
			id item = tray[i].order.value;

			if (!dropped[i]) {
				set_item_frame(item, cells[ki].x, cells[ki].y,
				               cells[ki].width,
				               cells[ki].height);
				if (icon_sz > 0)
					MV2(item, "setObject:forKey:", id,
					    mkd_integer(icon_sz), id,
					    (id)CFSTR("iconSize"));
				mkd_add(items, item);
				ki++;
			}
			CFRelease(item);
		}
		free(dropped);
		free(cells);
	}
	*width = tray_w;
	free(tray);
	return items;
}

id
mkd_tray_layout_fit(id groups, int thickness, double max_width, double *width)
{
	return mkd_tray_layout_fit_cfg(groups, thickness, max_width, NULL,
	                               width);
}

id
mkd_tray_layout(id groups, int thickness, double *width)
{
	return mkd_tray_layout_fit(groups, thickness, HUGE_VAL, width);
}
