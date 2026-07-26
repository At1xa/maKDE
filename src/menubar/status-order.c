#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include "status-order.h"

static double
position(const struct Mak4StatusOrder *item)
{
	return isnan(item->position) ? HUGE_VAL : item->position;
}

static int
compare(const void *left, const void *right)
{
	const struct Mak4StatusOrder *a = left, *b = right;
	double x = position(a), y = position(b);

	if (x != y)
		return x < y ? -1 : 1;
	if (a->sequence != b->sequence)
		return a->sequence < b->sequence ? -1 : 1;
	return (a->index > b->index) - (a->index < b->index);
}

void
mak4_status_order(struct Mak4StatusOrder *items, size_t count)
{
	if (count > 1)
		qsort(items, count, sizeof(*items), compare);
}
