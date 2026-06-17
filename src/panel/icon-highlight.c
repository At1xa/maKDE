#include <math.h>
#include <stddef.h>

#include "icon-highlight.h"

/* Kirigami icon.frag: preserve alpha and allow additive over-brightening. */
double
mak4_icon_component(double value, double alpha, double amount)
{
	return pow(value, 1 / (2 * fmax(0.25, amount * alpha) + 0.5));
}

void
mak4_icon_highlight(unsigned char *rgba, size_t count, double amount)
{
	double alpha, value;
	size_t i;
	int c;

	for (i = 0; i < count; i++, rgba += 4) {
		if (!rgba[3])
			continue;
		alpha = rgba[3] / 255.0;
		for (c = 0; c < 3; c++) {
			value = mak4_icon_component(rgba[c] / 255.0, alpha,
			    amount);
			rgba[c] = (unsigned char)lround(fmin(1, value) * 255);
		}
	}
}
