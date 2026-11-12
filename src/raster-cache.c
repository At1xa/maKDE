/* Fixed-capacity byte-budgeted CGImageRef LRU cache. */
#include <CoreGraphics/CoreGraphics.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "lru.h"
#include "raster-cache.h"

static int
rfind(struct mkd_raster_cache *c, const struct mkd_raster_key *k)
{
	size_t i;

	for (i = 0; i < c->count; i++) {
		const struct mkd_raster_key *a = &c->entries[i].key;
		if (a->side == k->side && a->borders == k->borders &&
		    a->mask == k->mask && a->width == k->width &&
		    a->height == k->height && a->scale == k->scale &&
		    !strcmp(a->directory, k->directory))
			return (int)i;
	}
	return -1;
}

static void
rdrop(struct mkd_raster_cache *c)
{
	struct mkd_raster_entry *e = c->entries;

	c->bytes -= e->bytes;
	free((void *)(uintptr_t)e->key.directory);
	CGImageRelease(e->image);
	mkd_lru_shift(e, sizeof(*e), c->count--);
	memset(e + c->count, 0, sizeof(*e));
}

CGImageRef
mkd_raster_get(struct mkd_raster_cache *c, const struct mkd_raster_key *k)
{
	int i;
	struct mkd_raster_entry e;

	if (!c || !k || !k->directory || (i = rfind(c, k)) < 0)
		return NULL;
	mkd_lru_promote(c->entries, sizeof(e), c->count, (size_t)i, &e);
	return CGImageRetain(c->entries[c->count - 1].image);
}

int
mkd_raster_put(struct mkd_raster_cache *c, const struct mkd_raster_key *k,
               CGImageRef img, size_t bud, size_t lim)
{
	struct mkd_raster_entry *e;
	size_t row, h, by;
	char *dir;

	if (!c || !k || !k->directory || !img || !lim ||
	    lim > MKD_RASTER_ENTRIES || !(row = CGImageGetBytesPerRow(img)) ||
	    !(h = CGImageGetHeight(img)) || h > SIZE_MAX / row ||
	    (by = row * h) > bud || rfind(c, k) >= 0 ||
	    !(dir = strdup(k->directory)))
		return 0;
	while (c->count && (c->count >= lim || c->bytes > bud - by))
		rdrop(c);
	e = &c->entries[c->count++];
	e->key = *k;
	e->key.directory = dir;
	e->image = CGImageRetain(img);
	c->bytes += (e->bytes = by);
	return 1;
}

void
mkd_raster_clear(struct mkd_raster_cache *c)
{
	if (!c)
		return;
	while (c->count)
		rdrop(c);
	memset(c, 0, sizeof(*c));
}
