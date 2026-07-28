#include <CoreText/CoreText.h>
#include <string.h>

#include "preview-metrics.h"

const struct mak4_preview_geometry *
mak4_preview_geometry_get(struct mak4_preview_metrics *cache,
    double width, double height,
    void (*resolve)(void *, double, double, struct mak4_preview_geometry *),
    void *context)
{
	struct mak4_preview_geometry next;

	if (!cache->valid || cache->width != width ||
	    cache->height != height) {
		resolve(context, width, height, &next);
		cache->geometry = next;
		cache->width = width;
		cache->height = height;
		cache->valid = 1;
	}
	return &cache->geometry;
}

int
mak4_preview_clock_changed(struct mak4_preview_clock *cache,
    CTLineRef time, CTLineRef date, double width, double height,
    double content_height, double bottom)
{
	if (cache->time == time && cache->date == date &&
	    cache->width == width && cache->height == height &&
	    cache->content_height == content_height && cache->bottom == bottom)
		return 0;
	if (time)
		CFRetain(time);
	if (date)
		CFRetain(date);
	mak4_preview_clock_clear(cache);
	cache->time = time;
	cache->date = date;
	cache->width = width;
	cache->height = height;
	cache->content_height = content_height;
	cache->bottom = bottom;
	return 1;
}

void
mak4_preview_clock_clear(struct mak4_preview_clock *cache)
{
	if (cache->time)
		CFRelease(cache->time);
	if (cache->date)
		CFRelease(cache->date);
	memset(cache, 0, sizeof(*cache));
}
