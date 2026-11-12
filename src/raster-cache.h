/* Fixed-capacity byte-budgeted CGImageRef LRU cache.
 * Requires CoreGraphics/CoreGraphics.h and stddef.h. */
#define MKD_RASTER_ENTRIES 64
#define MKD_RASTER_BUDGET (64UL * 1024 * 1024)

struct mkd_raster_key {
	const char *directory;
	unsigned side, borders, mask;
	double width, height, scale;
};

struct mkd_raster_entry {
	struct mkd_raster_key key;
	CGImageRef image;
	size_t bytes;
};

struct mkd_raster_cache {
	struct mkd_raster_entry entries[MKD_RASTER_ENTRIES];
	size_t count, bytes;
};

CGImageRef mkd_raster_get(struct mkd_raster_cache *,
                          const struct mkd_raster_key *);
int mkd_raster_put(struct mkd_raster_cache *, const struct mkd_raster_key *,
                   CGImageRef, size_t, size_t);
void mkd_raster_clear(struct mkd_raster_cache *);
