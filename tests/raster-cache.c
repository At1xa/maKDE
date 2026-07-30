#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/raster-cache.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static CGImageRef
image(void)
{
	CGContextRef context;
	CGImageRef result;

	context = CGBitmapContextCreate(NULL, 16, 8, 8, 16, NULL,
	    kCGImageAlphaOnly);
	CHECK(context);
	memset(CGBitmapContextGetData(context), 127, 16 * 8);
	result = CGBitmapContextCreateImage(context);
	CGContextRelease(context);
	CHECK(result);
	return result;
}

static void
prepare(double pose, void *context)
{
	unsigned *calls = context;

	CHECK(pose == (*calls == 0 ? 0 : 1));
	++*calls;
}

static void
transitions(void)
{
	struct mak4_raster_cache cache = {0};
	struct mak4_raster_transition active = {0}, settled = {0};
	struct mak4_raster_key key = {"artwork", 0, 2, 1, 16, 8, 1};
	CGImageRef endpoint, intermediate, ordinary, other, found;
	CFDataRef pixels;
	size_t bytes;

	endpoint = image();
	intermediate = image();
	ordinary = image();
	other = image();
	bytes = CGImageGetBytesPerRow(endpoint) * CGImageGetHeight(endpoint);
	CHECK(mak4_raster_put(&cache, &key, endpoint, bytes * 3, 64));
	mak4_raster_transition_use(&cache, NULL, endpoint, 8, 8);
	key.width++;
	CHECK(mak4_raster_put(&cache, &key, intermediate, bytes * 3, 64));
	mak4_raster_transition_use(&cache, &active, intermediate, 4, 8);
	key.width++;
	CHECK(mak4_raster_put(&cache, &key, ordinary, bytes * 3, 64));
	mak4_raster_transition_settle(&cache, &active);
	CHECK(cache.count == 3 && cache.bytes == bytes * 3);
	mak4_raster_transition_settle(&cache, &settled);
	CHECK(cache.count == 2 && cache.bytes == bytes * 2);
	pixels = CGDataProviderCopyData(CGImageGetDataProvider(intermediate));
	CHECK(pixels && CFDataGetBytePtr(pixels)[0] == 127);
	CFRelease(pixels);
	key.width = 16;
	found = mak4_raster_get(&cache, &key);
	CHECK(found == endpoint);
	CGImageRelease(found);
	/* A shared endpoint image never becomes transient again. */
	mak4_raster_transition_use(&cache, NULL, endpoint, 3, 8);
	mak4_raster_transition_settle(&cache, &settled);
	CHECK(cache.count == 2);
	key.width = 19;
	CHECK(mak4_raster_put(&cache, &key, other, bytes * 2, 64));
	key.width = 16;
	found = mak4_raster_get(&cache, &key);
	CHECK(found == endpoint);
	CGImageRelease(found);
	key.width = 18;
	CHECK(!mak4_raster_get(&cache, &key));
	mak4_raster_clear(&cache);
	CHECK(mak4_raster_put(&cache, &key, endpoint, bytes, 64));
	mak4_raster_transition_use(&cache, NULL, endpoint, 0, 8);
	key.width++;
	CHECK(mak4_raster_put(&cache, &key, other, bytes, 64));
	CHECK(cache.count == 1 && cache.bytes == bytes);
	mak4_raster_clear(&cache);
	CGImageRelease(endpoint);
	CGImageRelease(intermediate);
	CGImageRelease(ordinary);
	CGImageRelease(other);
}

int
main(void)
{
	unsigned calls = 0;
	struct mak4_raster_cache cache = {0};
	struct mak4_raster_key key = {"artwork", 0, 2, 1, 16, 8, 1};
	CGImageRef a, held, found;
	CFDataRef pixels;
	size_t bytes, i;
	char directory[] = "artwork";

	mak4_raster_prepare_endpoints(prepare, &calls);
	CHECK(calls == 2);
	transitions();
	a = image();
	bytes = CGImageGetBytesPerRow(a) * CGImageGetHeight(a);
	key.directory = directory;
	CHECK(!mak4_raster_get(&cache, &key));
	CHECK(mak4_raster_put(&cache, &key, a, bytes * 2, 64));
	directory[0] = 'X';
	key.directory = "artwork";
	held = mak4_raster_get(&cache, &key);
	CHECK(held == a && cache.bytes == bytes && cache.count == 1);
	key.side = 1;
	CHECK(!mak4_raster_get(&cache, &key));
	key.side = 0;
	key.borders = 15;
	CHECK(!mak4_raster_get(&cache, &key));
	key.borders = 2;
	key.mask = 0;
	CHECK(!mak4_raster_get(&cache, &key));
	key.mask = 1;
	key.height = 9;
	CHECK(!mak4_raster_get(&cache, &key));
	key.height = 8;
	key.scale = 2;
	CHECK(!mak4_raster_get(&cache, &key));
	key.scale = 1;
	key.directory = "other";
	CHECK(!mak4_raster_get(&cache, &key));
	key.directory = "artwork";
	CHECK(!mak4_raster_put(&cache, &key, a, bytes * 2, 64));
	key.width = 17;
	CHECK(!mak4_raster_put(&cache, &key, NULL, bytes * 2, 64));
	CHECK(!mak4_raster_put(&cache, &key, a, bytes - 1, 64));
	CHECK(cache.count == 1 && !cache.evictions);
	CHECK(mak4_raster_put(&cache, &key, a, bytes * 2, 64));
	key.width = 16;
	found = mak4_raster_get(&cache, &key);
	CHECK(found == a);
	CGImageRelease(found);
	key.width = 18;
	CHECK(mak4_raster_put(&cache, &key, a, bytes * 2, 64));
	key.width = 17;
	CHECK(!mak4_raster_get(&cache, &key));
	CHECK(cache.count == 2 && cache.bytes == bytes * 2);
	CHECK(cache.evictions == 1);
	CHECK(mak4_raster_put(&cache, &key, a, bytes, 64));
	CHECK(cache.count == 1 && cache.bytes == bytes);
	CHECK(cache.evictions == 3);
	mak4_raster_clear(&cache);
	CHECK(!cache.bytes && !cache.count && !cache.hits && !cache.misses);
	mak4_raster_clear(&cache);
	pixels = CGDataProviderCopyData(CGImageGetDataProvider(held));
	CHECK(pixels && CFDataGetBytePtr(pixels)[0] == 127);
	CFRelease(pixels);
	CGImageRelease(held);
	for (i = 0; i <= MAK4_RASTER_ENTRIES; ++i) {
		key.width = i + 1;
		CHECK(mak4_raster_put(&cache, &key, a,
		    bytes * (MAK4_RASTER_ENTRIES + 1), 64));
	}
	CHECK(cache.count == MAK4_RASTER_ENTRIES);
	CHECK(cache.evictions == 1);
	CHECK(cache.bytes == bytes * MAK4_RASTER_ENTRIES);
	key.width = 100;
	CHECK(mak4_raster_put(&cache, &key, a, bytes * 64, 8));
	CHECK(cache.count == 8 && cache.bytes == bytes * 8);
	mak4_raster_clear(&cache);
	CGImageRelease(a);
	puts("PASS: raster byte/count limits, LRU, owned keys,"
	    " admission failure,"
	    " recovery, held-image lifetime and repeated cleanup");
	return 0;
}
