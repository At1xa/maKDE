#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../dock/frame.h"
#include "panel-image.h"
#include "raster-cache.h"
#include "raster-policy.h"
#include "raster-stretch.h"

#define ASSET_LIMIT 4

struct asset_entry {
	char *id;
	struct mak4_frame_assets *assets;
	unsigned refs;
};

static pthread_mutex_t cache_lock = PTHREAD_MUTEX_INITIALIZER;
static struct mak4_raster_cache images;
static struct asset_entry *asset_cache[ASSET_LIMIT];
static size_t asset_count;

static void
set_err(char *error, size_t size, const char *msg)
{
	if (error && size)
		snprintf(error, size, "%s", msg ? msg : "");
}

static const char *
side_of(const char *location, char *error, size_t size)
{
	if (location && !strcmp(location, "top"))
		return "north";
	if (location && !strcmp(location, "bottom"))
		return "south";
	if (error && size)
		snprintf(error, size, "Unsupported panel location: %s",
		    location ? location : "(null)");
	return NULL;
}

static void
asset_release(struct asset_entry *entry)
{
	if (!entry)
		return;
	if (__atomic_sub_fetch(&entry->refs, 1, __ATOMIC_ACQ_REL) == 0) {
		mak4_frame_assets_close(entry->assets);
		free(entry->id);
		free(entry);
	}
}

/* Caller holds cache_lock; returned entry has +1 ref for the caller. */
static struct asset_entry *
load_assets(const char *directory, const char *side, char *error, size_t size)
{
	size_t dlen, slen, i;
	char *id;
	struct mak4_frame_assets *loaded;
	struct asset_entry *entry;

	dlen = strlen(directory);
	slen = strlen(side);
	if (!(id = malloc(dlen + 1 + slen + 1))) {
		set_err(error, size, "Out of memory");
		return NULL;
	}
	memcpy(id, directory, dlen);
	id[dlen] = '\n';
	memcpy(id + dlen + 1, side, slen + 1);

	for (i = 0; i < asset_count; i++) {
		if (!strcmp(asset_cache[i]->id, id)) {
			entry = asset_cache[i];
			if (i + 1 < asset_count) {
				memmove(&asset_cache[i], &asset_cache[i + 1],
				    (asset_count - 1 - i) * sizeof(*asset_cache));
				asset_cache[asset_count - 1] = entry;
			}
			free(id);
			__atomic_add_fetch(&entry->refs, 1, __ATOMIC_RELAXED);
			return entry;
		}
	}

	loaded = mak4_frame_assets_open_side(directory, side, error, size);
	if (!loaded) {
		free(id);
		return NULL;
	}
	if (!(entry = malloc(sizeof(*entry)))) {
		mak4_frame_assets_close(loaded);
		free(id);
		set_err(error, size, "Out of memory");
		return NULL;
	}
	entry->id = id;
	entry->assets = loaded;
	entry->refs = 2; /* 1 for cache, 1 for caller */

	if (asset_count == ASSET_LIMIT) {
		asset_release(asset_cache[0]);
		memmove(&asset_cache[0], &asset_cache[1],
		    (ASSET_LIMIT - 1) * sizeof(*asset_cache));
		asset_count--;
	}
	asset_cache[asset_count++] = entry;
	return entry;
}

static CGImageRef
cached_render(const char *directory, const char *location, unsigned borders,
    double width, double height, double scale, unsigned is_mask,
    char *error, size_t size)
{
	const char *side;
	struct mak4_raster_key key;
	struct asset_entry *loaded;
	CGImageRef found, rendered, existing;

	set_err(error, size, "");
	if (!directory || !*directory) {
		set_err(error, size, "Missing panel directory");
		return NULL;
	}
	if (!(side = side_of(location, error, size)))
		return NULL;
	borders &= MAK4_BORDER_ALL;
	key.directory = directory;
	key.side = (unsigned)(!strcmp(side, "south"));
	key.borders = borders;
	key.mask = is_mask;
	key.width = width;
	key.height = height;
	key.scale = scale;

	pthread_mutex_lock(&cache_lock);
	found = mak4_raster_get(&images, &key);
	if (found) {
		pthread_mutex_unlock(&cache_lock);
		return found;
	}
	loaded = load_assets(directory, side, error, size);
	pthread_mutex_unlock(&cache_lock);
	if (!loaded)
		return NULL;

	if (is_mask)
		rendered = mak4_frame_assets_render_mask(loaded->assets, side,
		    width, height, scale, borders, error, size);
	else
		rendered = mak4_frame_assets_render_borders(loaded->assets, side,
		    width, height, scale, borders, error, size);
	asset_release(loaded);
	if (!rendered) {
		if (error && size && !*error)
			set_err(error, size, "Cannot render panel");
		return NULL;
	}
	if (is_mask == 2) {
		CGImageRef compact = mak4_raster_stretch(rendered);
		CGImageRelease(rendered);
		rendered = compact;
		if (!rendered) {
			set_err(error, size, "Cannot compact panel mask");
			return NULL;
		}
	}

	pthread_mutex_lock(&cache_lock);
	existing = mak4_raster_get(&images, &key);
	if (existing) {
		pthread_mutex_unlock(&cache_lock);
		CGImageRelease(rendered);
		return existing;
	}
	mak4_raster_put(&images, &key, rendered, MAK4_RASTER_BUDGET,
	    MAK4_RASTER_ENTRIES);
	pthread_mutex_unlock(&cache_lock);
	return rendered;
}

__attribute__((visibility("hidden"))) CGImageRef
mak4_panel_image(const char *directory, const char *location, unsigned borders,
    double width, double height, double scale, char *error, size_t size)
{
	return cached_render(directory, location, borders, width, height, scale,
	    0, error, size);
}

__attribute__((visibility("hidden"))) CGImageRef
mak4_panel_mask(const char *directory, const char *location, unsigned borders,
    double width, double height, double scale, char *error, size_t size)
{
	return cached_render(directory, location, borders, width, height, scale,
	    1, error, size);
}

__attribute__((visibility("hidden"))) CGImageRef
mak4_panel_stretch_mask(const char *directory, const char *location,
    unsigned borders, double width, double height, double scale,
    char *error, size_t size)
{
	return cached_render(directory, location, borders, width, height, scale,
	    2, error, size);
}

__attribute__((visibility("hidden"))) int
mak4_panel_shadow(const char *directory, struct mak4_panel_shadow_assets *out,
    char *error, size_t size)
{
	static const char *const names[8] = {
	    "top", "topright", "right", "bottomright",
	    "bottom", "bottomleft", "left", "topleft"
	};
	struct asset_entry *loaded;
	struct mak4_frame_margins m;
	int i;

	set_err(error, size, "");
	if (!out)
		return 0;
	memset(out, 0, sizeof(*out));
	if (!directory || !*directory) {
		set_err(error, size, "Missing panel directory");
		return 0;
	}

	pthread_mutex_lock(&cache_lock);
	loaded = load_assets(directory, "shadow", error, size);
	pthread_mutex_unlock(&cache_lock);
	if (!loaded)
		return 0;

	for (i = 0; i < 8; i++) {
		char key[32];
		const struct mak4_frame_piece *piece;
		snprintf(key, sizeof(key), "shadow-%s", names[i]);
		piece = mak4_frame_assets_find(loaded->assets, key);
		if (!piece) {
			if (error && size)
				snprintf(error, size, "Missing panel piece: %s",
				    key);
			mak4_panel_shadow_release(out);
			asset_release(loaded);
			return 0;
		}
		if (!piece->image) {
			set_err(error, size, "Unexpected solid shadow tile");
			mak4_panel_shadow_release(out);
			asset_release(loaded);
			return 0;
		}
		out->tiles[i] = CGImageRetain(piece->image);
		out->sizes[i][0] = piece->w;
		out->sizes[i][1] = piece->h;
	}
	if (!mak4_frame_assets_margins(loaded->assets, "shadow", &m)) {
		set_err(error, size,
		    "Panel manifest has no shadow margins; re-export assets");
		mak4_panel_shadow_release(out);
		asset_release(loaded);
		return 0;
	}
	out->hints[0] = (int)lround(m.left);
	out->hints[1] = (int)lround(m.top);
	out->hints[2] = (int)lround(m.right);
	out->hints[3] = (int)lround(m.bottom);
	asset_release(loaded);
	return 1;
}

__attribute__((visibility("hidden"))) void
mak4_panel_shadow_release(struct mak4_panel_shadow_assets *out)
{
	int i;

	if (!out)
		return;
	for (i = 0; i < 8; i++) {
		if (out->tiles[i]) {
			CGImageRelease(out->tiles[i]);
			out->tiles[i] = NULL;
		}
	}
}

__attribute__((visibility("hidden"))) int
mak4_panel_margins_err(const char *directory, const char *location,
    double out[4], char *error, size_t size)
{
	const char *side;
	struct asset_entry *loaded;
	struct mak4_frame_margins m;
	int ok;

	set_err(error, size, "");
	if (!directory || !*directory) {
		set_err(error, size, "Missing panel directory");
		return 0;
	}
	if (!(side = side_of(location, error, size)))
		return 0;

	pthread_mutex_lock(&cache_lock);
	loaded = load_assets(directory, side, error, size);
	pthread_mutex_unlock(&cache_lock);
	if (!loaded)
		return 0;

	ok = mak4_frame_assets_margins(loaded->assets, side, &m);
	asset_release(loaded);
	if (!ok) {
		if (error && size)
			snprintf(error, size,
			    "Panel manifest has no margins for %s; "
			    "re-export assets", side);
		return 0;
	}
	out[0] = m.left;
	out[1] = m.top;
	out[2] = m.right;
	out[3] = m.bottom;
	return 1;
}

__attribute__((visibility("hidden"))) int
mak4_panel_margins(const char *directory, const char *location, double out[4])
{
	char err[256];

	return mak4_panel_margins_err(directory, location, out, err,
	    sizeof(err));
}

__attribute__((visibility("hidden"))) void
mak4_panel_cache_clear(void)
{
	size_t i;

	pthread_mutex_lock(&cache_lock);
	mak4_raster_clear(&images);
	for (i = 0; i < asset_count; i++) {
		asset_release(asset_cache[i]);
		asset_cache[i] = NULL;
	}
	asset_count = 0;
	pthread_mutex_unlock(&cache_lock);
}

__attribute__((visibility("hidden"))) void
mak4_panel_cache_usage(size_t *bytes, size_t *entries)
{
	pthread_mutex_lock(&cache_lock);
	*bytes = images.bytes;
	*entries = images.count;
	pthread_mutex_unlock(&cache_lock);
}

void
mak4_panel_raster_use(struct mak4_raster_transition *transition,
    CGImageRef image, int gap, int full_gap)
{
	pthread_mutex_lock(&cache_lock);
	mak4_raster_transition_use(&images, transition, image, gap, full_gap);
	pthread_mutex_unlock(&cache_lock);
}

void
mak4_panel_raster_settle(const struct mak4_raster_transition *transition)
{
	pthread_mutex_lock(&cache_lock);
	mak4_raster_transition_settle(&images, transition);
	pthread_mutex_unlock(&cache_lock);
}
