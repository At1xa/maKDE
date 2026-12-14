#include "helpers.h"
#include <math.h>
#include <stdint.h>
#include "../src/panel/tray-grid.h"

static int cell(const struct TrayGridItem *it, double x, double y, double w, double h) {
	return it->x == x && it->y == y && it->width == w && it->height == h;
}

int main(void) {
	struct TrayGridItem items[8], again[8];
	size_t i;

	for (i = 0; i < 8; ++i) items[i] = (struct TrayGridItem){22, 0, 0, 0, 0};
	items[6].length = 30;
	CHECK(tray_grid(items, 8, 0, 48) == 236 && cell(&items[0], -22, 0, 22, 48) &&
	    cell(&items[1], -54, 0, 30, 48) && cell(&items[7], -234, 0, 30, 48) &&
	    items[1].x + items[1].width + 2 == items[0].x);
	memcpy(again, items, sizeof(items));
	CHECK(tray_grid(again, 8, 0, 48) == 236);
	for (i = 0; i < 8; ++i) CHECK(cell(&again[i], items[i].x, items[i].y, items[i].width, items[i].height));

	items[0].length = items[1].length = 22;
	CHECK(tray_grid(items, 3, 2, 48) == 86 && cell(&items[0], -54, 0, 30, 48) &&
	    cell(&items[1], -84, 0, 30, 48) && cell(&items[2], -22, 0, 22, 48));
	CHECK(tray_grid(items, 2, 0, 48) == 56 && cell(&items[1], -55, 0, 30, 48) && cell(&items[0], -23, 0, 22, 48));
	CHECK(tray_grid(items, 3, SIZE_MAX, 48) == 94 && cell(&items[0], -32, 0, 30, 48) && cell(&items[2], -92, 0, 30, 48));

	for (i = 0; i < 7; ++i) items[i].length = 22;
	CHECK(tray_grid(items, 7, 0, 56) == 116 && cell(&items[0], -22, 0, 22, 56) &&
	    cell(&items[1], -54, 28, 30, 28) && cell(&items[2], -54, 0, 30, 28) &&
	    cell(&items[3], -84, 28, 30, 28) && cell(&items[6], -114, 0, 30, 28));
	CHECK(tray_grid(items, 3, SIZE_MAX, 20) == 70 && cell(&items[0], -24, 0, 22, 20));

	items[0].length = 60; items[1].length = NAN; items[2].length = -5;
	CHECK(tray_grid(items, 3, SIZE_MAX, 48) == 124 && cell(&items[0], -62, 0, 60, 48) &&
	    cell(&items[1], -92, 0, 30, 48) && cell(&items[2], -122, 0, 30, 48));
	items[0].length = items[1].length = items[2].length = 22;
	CHECK(tray_grid(items, 3, SIZE_MAX, 48) == 94 && cell(&items[0], -32, 0, 30, 48));
	CHECK(tray_grid(items, 1, 0, 48) == 26 && cell(&items[0], -24, 0, 22, 48));
	/* An expander between rows must not split the column. */
	items[2].length = 42;
	CHECK(tray_grid(items, 5, 1, 57) == 98);
	CHECK(cell(&items[0], -66, 29, 42, 28));
	CHECK(cell(&items[1], -22, 0, 22, 57));
	CHECK(cell(&items[2], -66, 1, 42, 28));
	CHECK(cell(&items[4], -96, 1, 30, 28));
	CHECK(tray_grid(items, 0, SIZE_MAX, 48) == 0 && tray_grid(items, 3, SIZE_MAX, 0) == 0);
	puts("PASS: tray cells, expander and surplus match Plasma's system tray");
	return 0;
}
