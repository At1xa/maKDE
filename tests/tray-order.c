#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/panel/tray-order.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

int
main(void)
{
	struct Mak4TraySlot row[] = {
		{-30, 0, 30, 48}, {-60, 0, 30, 48},
		{-90, 0, 30, 48}, {-110, 0, 20, 48}
	};
	struct Mak4TraySlot stacked[] = {
		{-30, 24, 30, 24}, {-30, 0, 30, 24}, {-60, 0, 30, 48}
	};

	CHECK(mak4_tray_order(row, 4, SIZE_MAX) == 0);
	CHECK(row[0].x == -30 && row[3].x == -110);
	CHECK(mak4_tray_order(row, 4, 2) == 0);
	CHECK(row[2].x == -30 && row[2].height == 48);
	CHECK(row[0].x == -60 && row[1].x == -90 && row[3].x == -110);
	CHECK(mak4_tray_order(row, 4, 2) == 0);
	CHECK(row[0].x == -60 && row[1].x == -90 && row[3].x == -110);
	CHECK(mak4_tray_order(stacked, 3, 0) == 30);
	CHECK(stacked[0].x == -30 && stacked[0].y == 0 &&
	    stacked[0].height == 48);
	CHECK(stacked[1].x == -60 && stacked[1].y == 0 &&
	    stacked[2].x == -90);
	puts("PASS: trailing tray slot stays nearest the clock; no overlaps");
	return 0;
}
