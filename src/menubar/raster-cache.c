#include <CoreGraphics/CoreGraphics.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "raster-cache.h"

enum { RasterUnclassified, RasterEndpoint, RasterTransient };

void
mak4_raster_prepare_endpoints(void (*prepare)(double, void *), void *context)
{
	prepare(0, context);
	prepare(1, context);
}

static int
equal(const struct mak4_raster_key *a, const struct mak4_raster_key *b)
{
	return a->side == b->side && a->borders == b->borders &&
	    a->mask == b->mask && a->width == b->width &&
	    a->height == b->height && a->scale == b->scale &&
	    !strcmp(a->directory, b->directory);
}

static void
remove_entry(struct mak4_raster_cache *cache, size_t index)
{
	struct mak4_raster_entry *entry = &cache->entries[index];

	cache->bytes -= entry->bytes;
	free((void *)entry->key.directory);
	CGImageRelease(entry->image);
	--cache->count;
	memmove(entry, entry + 1, (cache->count - index) * sizeof(*entry));
	memset(&cache->entries[cache->count], 0, sizeof(*entry));
}

CGImageRef
mak4_raster_get(struct mak4_raster_cache *cache,
    const struct mak4_raster_key *key)
{
	struct mak4_raster_entry entry;
	size_t i;

	for (i = 0; i < cache->count; ++i) {
		if (!equal(&cache->entries[i].key, key))
			continue;
		entry = cache->entries[i];
		memmove(&cache->entries[i], &cache->entries[i + 1],
		    (cache->count - i - 1) * sizeof(entry));
		cache->entries[cache->count - 1] = entry;
		return CGImageRetain(entry.image);
	}
	return NULL;
}

int
mak4_raster_put(struct mak4_raster_cache *cache,
    const struct mak4_raster_key *key, CGImageRef image, size_t budget,
    size_t limit)
{
	struct mak4_raster_entry *entry;
	size_t row, height, bytes, i;
	char *directory;

	if (!image || !limit || limit > MAK4_RASTER_ENTRIES)
		return 0;
	row = CGImageGetBytesPerRow(image);
	height = CGImageGetHeight(image);
	if (!row || !height || height > SIZE_MAX / row)
		return 0;
	bytes = row * height;
	if (bytes > budget)
		return 0;
	for (i = 0; i < cache->count; ++i)
		if (equal(&cache->entries[i].key, key))
			return 0;
	directory = strdup(key->directory);
	if (!directory)
		return 0;
	while (cache->count && (cache->count >= limit ||
	    cache->bytes > budget - bytes)) {
		for (i = 0; i < cache->count; i++)
			if (cache->entries[i].retention != RasterEndpoint)
				break;
		remove_entry(cache, i == cache->count ? 0 : i);
	}
	entry = &cache->entries[cache->count++];
	entry->key = *key;
	entry->key.directory = directory;
	entry->image = CGImageRetain(image);
	entry->bytes = bytes;
	entry->retention = RasterUnclassified;
	cache->bytes += bytes;
	return 1;
}

void
mak4_raster_clear(struct mak4_raster_cache *cache)
{
	while (cache->count)
		remove_entry(cache, 0);
	memset(cache, 0, sizeof(*cache));
}

void
mak4_raster_transition_use(struct mak4_raster_cache *cache,
    struct mak4_raster_transition *transition, CGImageRef image,
    int gap, int full_gap)
{
	size_t i;
	unsigned retention = gap == 0 || gap == full_gap ?
	    RasterEndpoint : RasterTransient;

	if (transition && retention == RasterTransient)
		transition->active = 1;
	for (i = 0; image && i < cache->count; i++) {
		if (cache->entries[i].image != image)
			continue;
		if (transition)
			cache->entries[i].used = cache->update;
		if (cache->entries[i].retention != RasterEndpoint)
			cache->entries[i].retention = retention;
	}
}

void
mak4_raster_transition_settle(struct mak4_raster_cache *cache,
    const struct mak4_raster_transition *transition)
{
	size_t i = 0;
	int active = transition->active;

	/* Mid-transition the layers hold the poses they show: an intermediate
	 * no output used in this update is not shown again unless the
	 * transition reverses, which renders it again. Settled, none stays. */
	while (i < cache->count)
		if (cache->entries[i].retention == RasterTransient &&
		    (!active || cache->entries[i].used != cache->update)) {
			remove_entry(cache, i);
		} else {
			i++;
		}
	cache->update++;
}
