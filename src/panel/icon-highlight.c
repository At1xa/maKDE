#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stddef.h>

#include "../objc.h"
#include "applet-hover.h"
#include "icon-highlight.h"

/* Below this alpha the hover exponent is one, so every channel is unchanged.
 */
enum {
	HOVER_PERCENT = 70,
	FIRST_ALPHA = 1 + 255 * 25 / HOVER_PERCENT
};
static unsigned char highlight[256 - FIRST_ALPHA][256];
static pthread_once_t highlight_once = PTHREAD_ONCE_INIT;

static double
hover_gamma(double alpha)
{
	return 1.0 / (2.0 * fmax(0.25, (HOVER_PERCENT / 100.0) * alpha) + 0.5);
}

static void
init_highlight(void)
{
	int alpha, value;

	for (alpha = FIRST_ALPHA; alpha < 256; alpha++) {
		double gamma = hover_gamma(alpha / 255.0);
		unsigned char *row = highlight[alpha - FIRST_ALPHA];

		for (value = 0; value < 256; value++)
			row[value] = lround(pow(value / 255.0, gamma) * 255.0);
	}
}

void
mak4_icon_highlight(unsigned char *pixel, size_t count)
{
	size_t i;

	pthread_once(&highlight_once, init_highlight);
	for (i = 0; i < count; i++, pixel += 4) {
		const unsigned char *row;

		if (pixel[3] < FIRST_ALPHA)
			continue;
		row = highlight[pixel[3] - FIRST_ALPHA];
		pixel[0] = row[pixel[0]];
		pixel[1] = row[pixel[1]];
		pixel[2] = row[pixel[2]];
	}
}

static double
hover_channel(double value, double alpha, double gamma)
{
	if (value <= 0)
		return 0;
	return fmin(1, pow(value * alpha, gamma) / alpha);
}

id
mak4_applet_hover_foreground(id color)
{
	id rgb = MSG1(id, color, "colorUsingColorSpace:", id,
	              MC("NSColorSpace", "sRGBColorSpace"));
	CGFloat alpha, gamma, r, g, b;

	if (!rgb || (alpha = MSG(CGFloat, rgb, "alphaComponent")) <= 0)
		return color;
	gamma = hover_gamma(alpha);
	r = hover_channel(MSG(CGFloat, rgb, "redComponent"), alpha, gamma);
	g = hover_channel(MSG(CGFloat, rgb, "greenComponent"), alpha, gamma);
	b = hover_channel(MSG(CGFloat, rgb, "blueComponent"), alpha, gamma);
	return MSG4(id, CLS("NSColor"),
	            "colorWithSRGBRed:green:blue:alpha:", CGFloat, r, CGFloat,
	            g, CGFloat, b, CGFloat, alpha);
}
