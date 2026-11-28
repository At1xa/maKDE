#include <CoreText/CoreText.h>
#include <string.h>
#include "preview-metrics.h"

const struct mak4_preview_geometry *mak4_preview_geometry_get(struct mak4_preview_metrics *c, double w, double h,
    void (*resolve)(void *, double, double, struct mak4_preview_geometry *), void *ctx) {
	if (!c->valid || c->width != w || c->height != h) {
		struct mak4_preview_geometry next;
		resolve(ctx, w, h, &next);
		c->geometry = next; c->width = w; c->height = h; c->valid = 1;
	}
	return &c->geometry;
}

int mak4_preview_clock_changed(struct mak4_preview_clock *c, CTLineRef time, CTLineRef date,
    double w, double h, double ch, double bottom) {
	if (c->time == time && c->date == date && c->width == w && c->height == h && c->content_height == ch && c->bottom == bottom)
		return 0;
	if (time) CFRetain(time);
	if (date) CFRetain(date);
	mak4_preview_clock_clear(c);
	c->time = time; c->date = date; c->width = w; c->height = h; c->content_height = ch; c->bottom = bottom;
	return 1;
}

void mak4_preview_clock_clear(struct mak4_preview_clock *c) {
	if (c->time) CFRelease(c->time);
	if (c->date) CFRelease(c->date);
	memset(c, 0, sizeof(*c));
}
