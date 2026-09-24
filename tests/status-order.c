#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/menubar/status-order.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

int
main(void)
{
	/* Saved positions (Control Centre), two unsaved items, a NaN one. */
	struct Mak4StatusOrder items[] = {
		{451, 10, 0, NULL}, /* Sound */
		{HUGE_VAL, 90, 1, NULL}, /* newer unsaved */
		{224, 12, 2, NULL}, /* WiFi */
		{HUGE_VAL, 40, 3, NULL}, /* older unsaved */
		{158, 11, 4, NULL}, /* BentoBox */
		{NAN, 40, 5, NULL}, /* no position, same window */
		{262, 13, 6, NULL} /* Battery */
	};
	size_t order[] = {4, 2, 6, 0, 3, 5, 1};
	size_t i;

	mak4_status_order(NULL, 0);
	mak4_status_order(items, 1);
	CHECK(items[0].index == 0);
	mak4_status_order(items, 7);
	for (i = 0; i < 7; ++i)
		CHECK(items[i].index == order[i]);
	mak4_status_order(items, 7);
	for (i = 0; i < 7; ++i)
		CHECK(items[i].index == order[i]);
	puts("PASS: saved positions from the clock, then unsaved items "
	    "oldest first");
	return 0;
}
