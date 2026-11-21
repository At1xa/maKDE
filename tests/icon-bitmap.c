#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../src/icon-bitmap.h"

#define CHECK(x) do { if (!(x)) return failed(#x, __LINE__); } while (0)

static int
failed(const char *expression, int line)
{
	fprintf(stderr, "%s:%d: %s\n", __FILE__, line, expression);
	return 1;
}

int
main(void)
{
	unsigned char bytes[48 + 16 * 16 * 4] = {0};
	unsigned char f16[48 + 4 * 8] = {0};
	unsigned char rgba[16 * 16 * 4] = {0};
	uint32_t v5[] = {5, 1024, 1};
	uint32_t v9[] = {9, 1024, 0, 1};
	uint32_t v9f16[] = {9, 32, 0, 1};
	uint32_t format = 0x00200000;
	float dimensions[] = {16, 16, 16, 16, 16, 16};
	float small_dims[] = {2, 2, 2, 2, 2, 2};
	float opacity = 1, invalid = NAN;
	uint16_t samples[16] = {
		0x0000, /* +0.0 -> 0 */
		0x8000, /* -0.0 -> 0 */
		0x3800, /* 0.5 -> 128 */
		0x3c00, /* 1.0 -> 255 */
		0x3ccd, /* ~1.2 HDR -> 255 */
		0x4000, /* 2.0 HDR -> 255 */
		0x7c00, /* +inf -> 255 */
		0xb800, /* -0.5 -> 0 */
		0xfc00, /* -inf -> 0 */
		0x7e00, /* qNaN -> 0 */
		0x7c01, /* sNaN -> 0 */
		0xfe00, /* -NaN -> 0 */
		0x0001, /* subnormal -> 0 */
		0x3800, /* 0.5 -> 128 */
		0x3c00, /* 1.0 -> 255 */
		0x0000, /* +0.0 -> 0 */
	};
	unsigned char want[16] = {
		0, 0, 128, 255,
		255, 255, 255, 0,
		0, 0, 0, 0,
		0, 128, 255, 0,
	};
	struct mak4_icon_bitmap h;
	size_t i;

	memcpy(bytes, v5, sizeof(v5));
	memcpy(bytes + 12, dimensions, sizeof(dimensions));
	CHECK(mak4_icon_bitmap_read(bytes, 36 + 1024, &h));
	CHECK(h.offset == 36 && h.width == 16 && h.scale == 1);
	bytes[36] = 17;
	bytes[36 + 1023] = 243;
	CHECK(mak4_icon_bitmap_rgba8(bytes, 36 + 1024, rgba, 1024));
	CHECK(rgba[0] == 17 && rgba[1023] == 243);
	CHECK(!mak4_icon_bitmap_rgba8(bytes, 36 + 1024, rgba, 1023));
	bytes[36] = 0;
	bytes[36 + 1023] = 0;
	memcpy(bytes, v9, sizeof(v9));
	memcpy(bytes + 16, dimensions, sizeof(dimensions));
	memcpy(bytes + 40, &format, 4);
	memcpy(bytes + 44, &opacity, 4);
	CHECK(mak4_icon_bitmap_read(bytes, sizeof(bytes), &h));
	CHECK(h.offset == 48 && h.length == 1024);
	bytes[48] = 91;
	bytes[sizeof(bytes) - 1] = 200;
	CHECK(mak4_icon_bitmap_rgba8(bytes, sizeof(bytes), rgba, 1024));
	CHECK(rgba[0] == 91 && rgba[1023] == 200);
	CHECK(!mak4_icon_bitmap_read(bytes, sizeof(bytes) - 1, &h));
	CHECK(!mak4_icon_bitmap_read(bytes, 47, &h));
	bytes[8] = 1;
	CHECK(!mak4_icon_bitmap_read(bytes, sizeof(bytes), &h));
	bytes[8] = 0;
	bytes[40] = 1;
	CHECK(!mak4_icon_bitmap_read(bytes, sizeof(bytes), &h));
	bytes[40] = 0;
	format = MAK4_ICON_RGBA16F;
	memcpy(bytes + 40, &format, 4);
	CHECK(!mak4_icon_bitmap_read(bytes, sizeof(bytes), &h));
	memcpy(bytes + 20, &(float){8}, 4);
	CHECK(mak4_icon_bitmap_read(bytes, sizeof(bytes), &h));
	CHECK(h.format == MAK4_ICON_RGBA16F && h.height == 8);
	memcpy(bytes + 16, &invalid, 4);
	CHECK(!mak4_icon_bitmap_read(bytes, sizeof(bytes), &h));
	CHECK(!mak4_icon_bitmap_rgba8(bytes, sizeof(bytes), rgba, 1024));

	memcpy(f16, v9f16, sizeof(v9f16));
	memcpy(f16 + 16, small_dims, sizeof(small_dims));
	memcpy(f16 + 40, &format, 4);
	memcpy(f16 + 44, &opacity, 4);
	memcpy(f16 + 48, samples, sizeof(samples));
	memset(rgba, 0xaa, sizeof(rgba));
	CHECK(!mak4_icon_bitmap_rgba8(f16, sizeof(f16), NULL, 16));
	CHECK(!mak4_icon_bitmap_rgba8(f16, sizeof(f16), rgba, 15));
	CHECK(mak4_icon_bitmap_rgba8(f16, sizeof(f16), rgba, 16));
	for (i = 0; i < 16; i++)
		CHECK(rgba[i] == want[i]);
	puts("PASS: v5/v9 icon bitmap layouts, half floats and malformed "
	     "record rejection");
	return 0;
}
