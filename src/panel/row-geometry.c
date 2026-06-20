#include <math.h>

#include "row-geometry.h"

struct mak4_row_layout
mak4_row_layout(double width, struct mak4_row_widths requested)
{
	struct mak4_row_layout result = {0};
	double values[] = {requested.menu, requested.tasks,
	    requested.status, requested.clock};
	double left = 0, right = width, sum = 0;
	unsigned i, count = 0;

	if (!isfinite(width) || width < 0)
		return result;
	for (i = 0; i < 4; i++) {
		if (!isfinite(values[i]) || values[i] < 0)
			return result;
		if (values[i] > 0) {
			++count;
			sum += values[i];
		}
	}
	result.required = sum + (count ? count - 1 : 0) * 4;
	if (result.required > width)
		return result;
	result.fits = 1;
	if (requested.tasks > 0) {
		result.tasks = (struct mak4_row_slot){left, requested.tasks};
		left += requested.tasks + 4;
	}
	if (requested.menu > 0)
		result.menu = (struct mak4_row_slot){left, requested.menu};
	if (requested.clock > 0) {
		right -= requested.clock;
		result.clock = (struct mak4_row_slot){right, requested.clock};
		right -= 4;
	}
	if (requested.status > 0) {
		right -= requested.status;
		result.status = (struct mak4_row_slot){right,
		    requested.status};
	}
	return result;
}

const struct mak4_row_cache *
mak4_row_get(struct mak4_row_cache *cache, double available,
    struct mak4_row_widths requested, double minimum_tasks)
{
	struct mak4_row_widths fixed;
	struct mak4_row_layout layout;
	double room;

	if (cache->valid && cache->available == available &&
	    cache->minimum_tasks == minimum_tasks &&
	    cache->requested.menu == requested.menu &&
	    cache->requested.tasks == requested.tasks &&
	    cache->requested.status == requested.status &&
	    cache->requested.clock == requested.clock)
		return cache;
	cache->requested = requested;
	cache->available = available;
	cache->minimum_tasks = minimum_tasks;
	layout = mak4_row_layout(available, requested);
	cache->required = isfinite(available) && available >= 0 ?
	    layout.required : mak4_row_layout(1e9, requested).required;
	if (!layout.fits && requested.tasks > 0) {
		fixed = requested;
		fixed.tasks = 0;
		room = available - mak4_row_layout(1e9, fixed).required;
		if (fixed.menu > 0 || fixed.status > 0 || fixed.clock > 0)
			room -= 4;
		if (room >= minimum_tasks) {
			requested.tasks = fmin(requested.tasks, room);
			layout = mak4_row_layout(available, requested);
		}
	}
	cache->layout = layout;
	cache->clock_fits = mak4_row_layout(available,
	    (struct mak4_row_widths){0, 0, 0, requested.clock}).fits;
	cache->valid = 1;
	return cache;
}
