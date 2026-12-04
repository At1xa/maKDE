#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <string.h>

#include "../objc.h"
#include "tray-art.h"
#include "tray-expander.h"

extern id const kCAMediaTimingFunctionLinear;

static id
glyph(id layer, const char *name, int create)
{
	id subs, g, gname;
	unsigned long i, n;

	subs = MSG(id, layer, "sublayers");
	n = mak4_count(subs);
	for (i = 0; i < n; i++) {
		g = mak4_at(subs, i);
		gname = MSG(id, g, "name");
		if (mak4_kind(gname, "NSString") &&
		    !strcmp(MSG(const char *, gname, "UTF8String"), name))
			return g;
	}
	if (!create)
		return nil;
	g = MSG(id, CLS("CALayer"), "layer");
	MSG1(void, g, "setName:", id, STR(name));
	MSG1(void, layer, "addSublayer:", id, g);
	return g;
}

static void
place(id g, const char *icon, double w, double h, double scale, int hovered)
{
	CGImageRef img = tray_art(icon, scale > 1, hovered);
	CGPoint centre = CGPointMake(w / 2, h / 2);
	CGRect box = CGRectMake(0, 0, 22, 22);

	if (MSG(id, g, "contents") != (id)img) {
		MSG1(void, g, "setContents:", id, (id)img);
		MSG1(void, g, "setContentsScale:", CGFloat,
		     img ? CGImageGetWidth(img) / 22.0 : scale);
	}
	if (!CGRectEqualToRect(MSG(CGRect, g, "bounds"), box))
		MSG1(void, g, "setBounds:", CGRect, box);
	if (!CGPointEqualToPoint(MSG(CGPoint, g, "position"), centre))
		MSG1(void, g, "setPosition:", CGPoint, centre);
}

static void
turn(id g, int up, double from, double to, double dur)
{
	double off = up ? -1 : 0;
	id rot, op, lin;

	MSG2(void, g, "setValue:forKeyPath:", id,
	     mak4_number((to + off) * M_PI), id, STR("transform.rotation.z"));
	MSG1(void, g, "setOpacity:", float, (float)(up ? to : 1 - to));
	if (dur <= 0) {
		MSG(void, g, "removeAllAnimations");
		return;
	}
	rot = MSG1(id, CLS("CABasicAnimation"), "animationWithKeyPath:", id,
	           STR("transform.rotation.z"));
	op = MSG1(id, CLS("CABasicAnimation"), "animationWithKeyPath:", id,
	          STR("opacity"));
	lin = MSG1(id, CLS("CAMediaTimingFunction"), "functionWithName:", id,
	           kCAMediaTimingFunctionLinear);
	MSG1(void, rot, "setFromValue:", id, mak4_number((from + off) * M_PI));
	MSG1(void, rot, "setToValue:", id, mak4_number((to + off) * M_PI));
	MSG1(void, op, "setFromValue:", id, mak4_number(up ? from : 1 - from));
	MSG1(void, op, "setToValue:", id, mak4_number(up ? to : 1 - to));
	MSG1(void, rot, "setDuration:", double, dur);
	MSG1(void, op, "setDuration:", double, dur);
	MSG1(void, rot, "setTimingFunction:", id, lin);
	MSG1(void, op, "setTimingFunction:", id, lin);
	MSG2(void, g, "addAnimation:forKey:", id, rot, id, STR("rotation"));
	MSG2(void, g, "addAnimation:forKey:", id, op, id, STR("opacity"));
}

void
tray_expander_show(void *target, double w, double h, double scale,
                   int expanded, int hovered)
{
	id layer = (id)target, down, up, shown, was;
	int want = expanded != 0;
	double to = want ? 1 : 0, from, dur;

	down = glyph(layer, "down", 1);
	up = glyph(layer, "up", 1);
	shown = MSG(id, down, "presentationLayer");
	if (!shown)
		shown = down;
	was = MSG1(id, layer, "valueForKey:", id,
	           (id)CFSTR("mak4.expander.expanded"));
	from = was ? 1.0 - (double)MSG(float, shown, "opacity") : to;
	MSG(void, CLS("CATransaction"), "begin");
	MSG1(void, CLS("CATransaction"), "setDisableActions:", BOOL, YES);
	place(down, "arrow-down", w, h, scale, hovered);
	place(up, "arrow-up", w, h, scale, hovered);
	if (!was || MSG(int, was, "intValue") != want) {
		dur = fabs(to - from) * 0.1;
		turn(down, 0, from, to, dur);
		turn(up, 1, from, to, dur);
		MSG2(void, layer, "setValue:forKey:", id, mak4_integer(want),
		     id, STR("mak4.expander.expanded"));
	}
	MSG(void, CLS("CATransaction"), "commit");
}

void
tray_expander_clear(void *target)
{
	id layer = (id)target, g;

	if (!layer || !MSG1(id, layer, "valueForKey:", id,
	                    (id)CFSTR("mak4.expander.expanded")))
		return;
	MSG(void, CLS("CATransaction"), "begin");
	MSG1(void, CLS("CATransaction"), "setDisableActions:", BOOL, YES);
	if ((g = glyph(layer, "down", 0)))
		MSG(void, g, "removeFromSuperlayer");
	if ((g = glyph(layer, "up", 0)))
		MSG(void, g, "removeFromSuperlayer");
	MSG2(void, layer, "setValue:forKey:", id, nil, id,
	     STR("mak4.expander.expanded"));
	MSG(void, CLS("CATransaction"), "commit");
}
