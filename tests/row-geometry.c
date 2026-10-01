#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/panel/row-geometry.h"

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

int
main(void)
{
	struct mak4_row_cache cache = {0};
	struct mak4_row_widths widths = {100, 200, 120, 80};
	const struct mak4_row_cache *row;
	struct mak4_row_layout layout;

	row = mak4_row_get(&cache, 512, widths, 100);
	CHECK(row->layout.fits && row->required == 512);
	CHECK(row->layout.tasks.width == 200 && row->clock_fits);
	row = mak4_row_get(&cache, 511, widths, 199);
	CHECK(row->layout.fits && row->required == 512);
	CHECK(row->layout.required == 511 && row->layout.tasks.width == 199);
	CHECK(row->layout.menu.x == 203 && row->layout.status.x == 307);
	CHECK(row->layout.clock.x == 431);
	row = mak4_row_get(&cache, 511, widths, 199);
	CHECK(row->required == 512 && row->layout.tasks.width == 199);
	row = mak4_row_get(&cache, 511, widths, 200);
	CHECK(!row->layout.fits && row->layout.tasks.width == 0);
	CHECK(row->clock_fits);
	row = mak4_row_get(&cache, 79, widths, 0);
	CHECK(!row->layout.fits && !row->clock_fits);
	row = mak4_row_get(&cache, 512, widths, 100);
	CHECK(row->layout.fits && row->layout.tasks.width == 200);
	widths.menu = 101;
	row = mak4_row_get(&cache, 512, widths, 100);
	CHECK(row->required == 513 && row->layout.tasks.width == 199);
	widths.tasks = 201;
	row = mak4_row_get(&cache, 512, widths, 100);
	CHECK(row->required == 514 && row->layout.tasks.width == 199);
	widths.status = 121;
	row = mak4_row_get(&cache, 512, widths, 100);
	CHECK(row->required == 515 && row->layout.tasks.width == 198);
	widths.clock = 81;
	row = mak4_row_get(&cache, 512, widths, 100);
	CHECK(row->required == 516 && row->layout.tasks.width == 197);
	widths = (struct mak4_row_widths){0, 200, 0, 0};
	row = mak4_row_get(&cache, 20, widths, 20);
	CHECK(row->layout.fits && row->layout.tasks.width == 20);
	CHECK(row->required == 200 && row->layout.required == 20);
	widths = (struct mak4_row_widths){100, 0, 120, 80};
	row = mak4_row_get(&cache, 307, widths, 0);
	CHECK(!row->layout.fits && row->required == 308);
	row = mak4_row_get(&cache, 308, widths, 0);
	CHECK(row->layout.fits && row->layout.menu.width == 100);
	widths.menu = NAN;
	row = mak4_row_get(&cache, 308, widths, 0);
	CHECK(!row->layout.fits && row->required == 0);
	widths.menu = 100;
	row = mak4_row_get(&cache, 308, widths, 0);
	CHECK(row->layout.fits && row->required == 308);
	row = mak4_row_get(&cache, -1, widths, 0);
	CHECK(!row->layout.fits && row->required == 308);
	row = mak4_row_get(&cache, INFINITY, widths, 0);
	CHECK(!row->layout.fits && row->required == 308);
	row = mak4_row_get(&cache, 308, widths, 0);
	CHECK(row->layout.fits && row->required == 308);
	layout = mak4_row_layout(0, (struct mak4_row_widths){0});
	CHECK(layout.fits && layout.required == 0);
	layout = mak4_row_layout(INFINITY, widths);
	CHECK(!layout.fits && layout.required == 0);
	puts("PASS: C row allocation, natural width, compression limits, "
	    "cache input changes, overflow and invalid-input recovery");
	return 0;
}
