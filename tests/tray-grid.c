#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/panel/tray-grid.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static int
cell(const struct TrayGridItem *it, double x, double y, double w,
    double h)
{
	return it->x == x && it->y == y && it->width == w && it->height == h;
}

int
main(void)
{
	struct TrayGridItem items[8], again[8];
	size_t i;

	/* 48 pt: the live tray; the expander is nearest the clock. */
	for (i = 0; i < 8; ++i)
		items[i] = (struct TrayGridItem){22, 0, 0, 0, 0};
	items[6].length = 30;
	CHECK(tray_grid(items, 8, 0, 48) == 236);
	CHECK(cell(&items[0], -22, 0, 22, 48));
	CHECK(cell(&items[1], -54, 0, 30, 48));
	CHECK(cell(&items[7], -234, 0, 30, 48));
	CHECK(items[1].x + items[1].width + 2 == items[0].x);
	for (i = 0; i < 8; ++i)
		again[i] = items[i];
	CHECK(tray_grid(again, 8, 0, 48) == 236);
	for (i = 0; i < 8; ++i)
		CHECK(cell(&again[i], items[i].x, items[i].y, items[i].width,
		    items[i].height));

	/* Two items: Qt rounds the grid's 2.93 pt share; halves move right. */
	items[0].length = items[1].length = 22;
	CHECK(tray_grid(items, 3, 2, 48) == 86);
	CHECK(cell(&items[0], -54, 0, 30, 48));
	CHECK(cell(&items[1], -84, 0, 30, 48));
	CHECK(cell(&items[2], -22, 0, 22, 48));
	CHECK(tray_grid(items, 2, 0, 48) == 56);
	CHECK(cell(&items[1], -55, 0, 30, 48));
	CHECK(cell(&items[0], -23, 0, 22, 48));

	/* No expander: the grid is centred in the smallSpacing surplus. */
	CHECK(tray_grid(items, 3, SIZE_MAX, 48) == 94);
	CHECK(cell(&items[0], -32, 0, 30, 48));
	CHECK(cell(&items[2], -92, 0, 30, 48));

	/* 56 pt: two 28 pt rows, top first; columns run from the clock. */
	for (i = 0; i < 7; ++i)
		items[i].length = 22;
	CHECK(tray_grid(items, 7, 0, 56) == 116);
	CHECK(cell(&items[0], -22, 0, 22, 56));
	CHECK(cell(&items[1], -54, 28, 30, 28));
	CHECK(cell(&items[2], -54, 0, 30, 28));
	CHECK(cell(&items[3], -84, 28, 30, 28));
	CHECK(cell(&items[6], -114, 0, 30, 28));

	/* Below an icon's height: no cell spacing, one row. */
	CHECK(tray_grid(items, 3, SIZE_MAX, 20) == 70);
	CHECK(cell(&items[0], -24, 0, 22, 20));

	/* Wide or malformed content, then a valid report: no stale cell. */
	items[0].length = 60;
	items[1].length = NAN;
	items[2].length = -5;
	CHECK(tray_grid(items, 3, SIZE_MAX, 48) == 124);
	CHECK(cell(&items[0], -62, 0, 60, 48));
	CHECK(cell(&items[1], -92, 0, 30, 48));
	CHECK(cell(&items[2], -122, 0, 30, 48));
	items[0].length = items[1].length = items[2].length = 22;
	CHECK(tray_grid(items, 3, SIZE_MAX, 48) == 94);
	CHECK(cell(&items[0], -32, 0, 30, 48));

	/* Only the expander, nothing, or no thickness. */
	CHECK(tray_grid(items, 1, 0, 48) == 26);
	CHECK(cell(&items[0], -24, 0, 22, 48));
	CHECK(tray_grid(items, 0, SIZE_MAX, 48) == 0);
	CHECK(tray_grid(items, 3, SIZE_MAX, 0) == 0);
	puts("PASS: tray cells, expander and surplus match Plasma's "
	    "system tray");
	return 0;
}
