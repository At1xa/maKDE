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
	uint32_t v5[] = {5, 1024, 1};
	uint32_t v9[] = {9, 1024, 0, 1};
	uint32_t format = 0x00200000;
	float dimensions[] = {16, 16, 16, 16, 16, 16};
	float opacity = 1, invalid = NAN;
	struct mak4_icon_bitmap h;

	memcpy(bytes, v5, sizeof(v5));
	memcpy(bytes + 12, dimensions, sizeof(dimensions));
	CHECK(mak4_icon_bitmap_read(bytes, 36 + 1024, &h));
	CHECK(h.offset == 36 && h.width == 16 && h.scale == 1);
	memcpy(bytes, v9, sizeof(v9));
	memcpy(bytes + 16, dimensions, sizeof(dimensions));
	memcpy(bytes + 40, &format, 4);
	memcpy(bytes + 44, &opacity, 4);
	CHECK(mak4_icon_bitmap_read(bytes, sizeof(bytes), &h));
	CHECK(h.offset == 48 && h.length == 1024);
	CHECK(!mak4_icon_bitmap_read(bytes, sizeof(bytes) - 1, &h));
	CHECK(!mak4_icon_bitmap_read(bytes, 47, &h));
	bytes[8] = 1;
	CHECK(!mak4_icon_bitmap_read(bytes, sizeof(bytes), &h));
	bytes[8] = 0;
	bytes[40] = 1;
	CHECK(!mak4_icon_bitmap_read(bytes, sizeof(bytes), &h));
	bytes[40] = 0;
	memcpy(bytes + 16, &invalid, 4);
	CHECK(!mak4_icon_bitmap_read(bytes, sizeof(bytes), &h));
	puts("PASS: v5/v9 icon bitmap layouts and malformed record rejection");
	return 0;
}
