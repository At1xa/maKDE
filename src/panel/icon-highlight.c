#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>

#include "../objc.h"
#include "applet-hover.h"
#include "icon-highlight.h"

#define COMP(v, a, m) pow((v), 1 / (2 * fmax(0.25, (m) * (a)) + 0.5))
#define CH(r, s, a, t)                 \
        ((t) = MSG(CGFloat, (r), (s)), \
         (t) <= 0 ? 0 : fmin(1, COMP((t) * (a), (a), 0.7) / (a)))

void
mak4_icon_highlight(unsigned char *p, size_t n, double amt)
{
	double a;
	size_t i;
	int c;
	for (i = 0; i < n; i++, p += 4)
		if (p[3])
			for (a = p[3] / 255.0, c = 0; c < 3; c++)
				p[c] = (unsigned char)lround(
					fmin(1, COMP(p[c] / 255.0, a, amt)) *
					255);
}
id
mak4_applet_hover_foreground(id color)
{
	id rgb = MSG1(id, color, "colorUsingColorSpace:", id,
	              MC("NSColorSpace", "sRGBColorSpace"));
	CGFloat a, r, g, b;
	if (!rgb || (a = MSG(CGFloat, rgb, "alphaComponent")) <= 0)
		return color;
	r = CH(rgb, "redComponent", a, r), g = CH(rgb, "greenComponent", a, g),
	b = CH(rgb, "blueComponent", a, b);
	return MSG4(id, CLS("NSColor"),
	            "colorWithSRGBRed:green:blue:alpha:", CGFloat, r, CGFloat,
	            g, CGFloat, b, CGFloat, a);
}
