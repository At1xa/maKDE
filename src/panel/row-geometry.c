#include <math.h>
#include <stddef.h>
#include "row-geometry.h"

struct mak4_row_layout mak4_row_layout(double width, struct mak4_row_widths req) {
	struct mak4_row_layout res = {0};
	double vals[] = {req.menu, req.tasks, req.status, req.clock}, left = 0, right = width, sum = 0;
	unsigned count = 0;
	if (!isfinite(width) || width < 0) return res;
	for (unsigned i = 0; i < 4; i++) {
		if (!isfinite(vals[i]) || vals[i] < 0) return res;
		if (vals[i] > 0) { ++count; sum += vals[i]; }
	}
	res.required = sum + (count ? count - 1 : 0) * 4;
	if (res.required > width) return res;
	res.fits = 1;
	if (req.tasks > 0) { res.tasks = (struct mak4_row_slot){left, req.tasks}; left += req.tasks + 4; }
	if (req.menu > 0) res.menu = (struct mak4_row_slot){left, req.menu};
	if (req.clock > 0) { right -= req.clock; res.clock = (struct mak4_row_slot){right, req.clock}; right -= 4; }
	if (req.status > 0) res.status = (struct mak4_row_slot){right - req.status, req.status};
	return res;
}

const struct mak4_row_cache *mak4_row_get(struct mak4_row_cache *c, double avail, struct mak4_row_widths req, double min_tasks) {
	struct mak4_row_layout layout;
	if (!c) return NULL;
	if (c->valid && c->available == avail && c->minimum_tasks == min_tasks &&
	    c->requested.menu == req.menu && c->requested.tasks == req.tasks &&
	    c->requested.status == req.status && c->requested.clock == req.clock)
		return c;
	c->requested = req; c->available = avail; c->minimum_tasks = min_tasks;
	layout = mak4_row_layout(avail, req);
	c->required = isfinite(avail) && avail >= 0 ? layout.required : mak4_row_layout(1e9, req).required;
	if (!layout.fits && req.tasks > 0) {
		struct mak4_row_widths fixed = req;
		double room;
		fixed.tasks = 0;
		room = avail - mak4_row_layout(1e9, fixed).required - (fixed.menu > 0 || fixed.status > 0 || fixed.clock > 0 ? 4 : 0);
		if (room > 0 && room >= min_tasks) { req.tasks = fmin(req.tasks, room); layout = mak4_row_layout(avail, req); }
	}
	c->layout = layout;
	c->clock_fits = mak4_row_layout(avail, (struct mak4_row_widths){0, 0, 0, req.clock}).fits;
	c->valid = 1;
	return c;
}
