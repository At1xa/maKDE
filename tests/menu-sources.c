#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/menubar/menu-sources.h"

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, \
                    #e); \
                exit(1); \
        } \
} while (0)

int
main(void)
{
	struct mak4_menu_sources sources = {0};
	const char *two[] = {"1:7", "2:9"}, *swapped[] = {"2:9", "3:4"};
	CGRect screens[] = {
		{{0, 0}, {1440, 900}}, {{1440, 0}, {1920, 1080}}
	};
	double x[] = {10, 60, 110}, width[] = {50, 50, 40};
	uint32_t first, second, hit = 0;
	CGPoint local = CGPointMake(-1, -1);

	CHECK(mak4_menu_sources_sync(&sources, two, screens, 2) == 1);
	CHECK(sources.n == 2);
	first = sources.v[0].id, second = sources.v[1].id;
	CHECK(first && second && first != second);
	CHECK(CGRectIsEmpty(sources.v[0].slot) && isnan(sources.v[0].popup));
	CHECK(mak4_menu_sources_sync(&sources, two, screens, 2) == 0);
	CHECK(sources.v[0].id == first && sources.v[1].id == second);

	/* Placed: titles hit across the slot, from its left edge. */
	CHECK(mak4_menu_sources_place(&sources, first,
	    CGRectMake(100, 852, 150, 48), 852));
	CHECK(!mak4_menu_sources_place(&sources, 999, CGRectZero, 0));
	CHECK(mak4_menu_sources_at(&sources, CGPointMake(100, 852), &local) ==
	    &sources.v[0] && local.x == 0 && local.y == 0);
	CHECK(!mak4_menu_sources_at(&sources, CGPointMake(250, 860), &local));
	CHECK(!mak4_menu_sources_at(&sources, CGPointMake(115, 900), &local));
	CHECK(mak4_menu_sources_hit(&sources, CGPointMake(115, 860), x, width,
	    3, 48, &hit) == 0 && hit == first);
	CHECK(mak4_menu_sources_hit(&sources, CGPointMake(170, 899), x, width,
	    3, 48, &hit) == 1);
	CHECK(mak4_menu_sources_hit(&sources, CGPointMake(160, 860), x, width,
	    3, 48, &hit) == 1);
	CHECK(mak4_menu_sources_hit(&sources, CGPointMake(105, 860), x, width,
	    3, 48, &hit) == -1 && hit == first);
	CHECK(mak4_menu_sources_hit(&sources, CGPointMake(115, 900), x, width,
	    3, 48, &hit) == -1);
	hit = 0;
	CHECK(mak4_menu_sources_hit(&sources, CGPointMake(1500, 860), x, width,
	    3, 48, &hit) == -1 && hit == 0);

	/* A kept key keeps its id and slot; a new key gets a new id. */
	CHECK(mak4_menu_sources_place(&sources, second,
	    CGRectMake(1500, 1032, 150, 48), NAN));
	CHECK(mak4_menu_sources_sync(&sources, swapped, screens, 2) == 1);
	CHECK(sources.v[0].id == second && sources.v[1].id != first);
	CHECK(sources.v[1].id != second && !mak4_menu_sources_find(&sources,
	    first));
	CHECK(CGRectEqualToRect(sources.v[0].slot,
	    CGRectMake(1500, 1032, 150, 48)));
	CHECK(CGRectEqualToRect(sources.v[0].screen, screens[0]));
	mak4_menu_sources_unplace(&sources);
	CHECK(CGRectIsEmpty(sources.v[0].slot) && isnan(sources.v[0].popup));
	CHECK(mak4_menu_sources_hit(&sources, CGPointMake(1510, 1040), x,
	    width, 3, 48, &hit) == -1);

	CHECK(mak4_menu_sources_sync(&sources, NULL, NULL, 0) == 1);
	CHECK(sources.n == 0);
	mak4_menu_sources_free(&sources);
	CHECK(!sources.v && !sources.n);
	puts("PASS: stable source ids by target, slot placement, title hits "
	    "with NSPointInRect edges and removal");
	return 0;
}
