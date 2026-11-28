#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include "../objc.h"
#include "applet-hover.h"
#include "icon-highlight.h"

static CGFloat channel(CGFloat v, CGFloat a) {
	double c;
	if (v <= 0) return 0;
	c = mak4_icon_component(v * a, a, 0.7) / a;
	return c < 1 ? c : 1;
}

id mak4_applet_hover_foreground(id color) {
	id rgb = MSG1(id, color, "colorUsingColorSpace:", id, MSG(id, CLS("NSColorSpace"), "sRGBColorSpace"));
	CGFloat alpha;
	if (!rgb || (alpha = MSG(CGFloat, rgb, "alphaComponent")) <= 0) return color;
	return MSG4(id, CLS("NSColor"), "colorWithSRGBRed:green:blue:alpha:",
	    CGFloat, channel(MSG(CGFloat, rgb, "redComponent"), alpha),
	    CGFloat, channel(MSG(CGFloat, rgb, "greenComponent"), alpha),
	    CGFloat, channel(MSG(CGFloat, rgb, "blueComponent"), alpha), CGFloat, alpha);
}
