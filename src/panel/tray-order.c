#include "tray-order.h"

double
mak4_tray_order(struct Mak4TraySlot *slots, size_t count, size_t tail)
{
	struct Mak4TraySlot end;
	double height = 0;
	size_t i;
	int shared = 0;

	if (tail >= count)
		return 0;
	end = slots[tail];
	for (i = 0; i < count; ++i) {
		if (slots[i].y + slots[i].height > height)
			height = slots[i].y + slots[i].height;
		if (i != tail && slots[i].x < end.x + end.width - 1e-6 &&
		    slots[i].x + slots[i].width > end.x + 1e-6)
			shared = 1;
	}
	for (i = 0; i < count; ++i)
		if (i != tail &&
		    (shared || slots[i].x >= end.x + end.width - 1e-6))
			slots[i].x -= end.width;
	slots[tail].x = -end.width;
	slots[tail].y = 0;
	slots[tail].height = height;
	return shared ? end.width : 0;
}
