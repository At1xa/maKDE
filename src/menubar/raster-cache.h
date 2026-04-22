/* Requires CoreGraphics and size_t. Calls must be serialized by the owner. */
#ifndef MAK4_RASTER_CACHE_H
#define MAK4_RASTER_CACHE_H

#define MAK4_RASTER_ENTRIES 64
#define MAK4_RASTER_BUDGET (64UL * 1024 * 1024)

struct mak4_raster_key {
	const char *directory;
	unsigned side, borders, mask;
	double width, height, scale;
};

struct mak4_raster_entry {
	struct mak4_raster_key key;
	CGImageRef image;
	size_t bytes;
	unsigned retention;
	unsigned long used;	/* the update that last showed it */
};

struct mak4_raster_transition { int active; };

struct mak4_raster_cache {
	struct mak4_raster_entry entries[MAK4_RASTER_ENTRIES];
	size_t count, bytes;
	unsigned long update;	/* settled updates so far */
};

#ifdef __cplusplus
extern "C" {
#endif

/* Get returns a caller-owned reference; put retains only on admission. */
CGImageRef mak4_raster_get(struct mak4_raster_cache *cache,
    const struct mak4_raster_key *key);
int mak4_raster_put(struct mak4_raster_cache *cache,
    const struct mak4_raster_key *key, CGImageRef image, size_t budget,
    size_t limit);
void mak4_raster_clear(struct mak4_raster_cache *cache);
void mak4_raster_transition_use(struct mak4_raster_cache *cache,
    struct mak4_raster_transition *transition, CGImageRef image,
    int gap, int full_gap);
void mak4_raster_transition_settle(struct mak4_raster_cache *cache,
    const struct mak4_raster_transition *transition);
/* Intermediate floating poses are rendered on demand. */
void mak4_raster_prepare_endpoints(void (*prepare)(double, void *),
    void *context);

#ifdef __cplusplus
}
#endif
#endif
