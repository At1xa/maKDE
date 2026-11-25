/* ExpanderArrow.qml: 180 deg rotation + linear cross-fade over 100 ms. */
#import <QuartzCore/QuartzCore.h>
#include <math.h>
#include "tray-art.h"
#include "tray-expander.h"

static NSString *const expandedkey = @"mak4.expander.expanded";

static CALayer *
glyph(CALayer *layer, NSString *name, int create)
{
	for (CALayer *g in layer.sublayers)
		if ([g.name isEqual:name])
			return g;
	if (!create)
		return nil;
	CALayer *g = [CALayer layer];
	g.name = name;
	[layer addSublayer:g];
	return g;
}

static void
place(CALayer *g, const char *icon, double width, double height, double scale, int hovered)
{
	CGImageRef image = tray_art(icon, scale > 1, hovered);
	CGPoint centre = CGPointMake(width / 2, height / 2);

	if ((__bridge CGImageRef)g.contents != image) {
		g.contents = (__bridge id)image;
		g.contentsScale = image ? CGImageGetWidth(image) / 22.0 : scale;
	}
	if (!CGRectEqualToRect(g.bounds, CGRectMake(0, 0, 22, 22)))
		g.bounds = CGRectMake(0, 0, 22, 22);
	if (!CGPointEqualToPoint(g.position, centre))
		g.position = centre;
}

/* Phase 0 is collapsed, 1 expanded; the down arrow leads by half a turn. */
static void
turn(CALayer *g, double from, double to, double duration)
{
	int up = [g.name isEqual:@"up"];
	double offset = up ? -1 : 0;

	[g setValue:@((to + offset) * M_PI) forKeyPath:@"transform.rotation.z"];
	g.opacity = up ? to : 1 - to;
	if (duration <= 0) {
		[g removeAllAnimations];
		return;
	}
	CABasicAnimation *rot = [CABasicAnimation animationWithKeyPath:@"transform.rotation.z"];
	CABasicAnimation *op = [CABasicAnimation animationWithKeyPath:@"opacity"];
	CAMediaTimingFunction *lin = [CAMediaTimingFunction functionWithName:kCAMediaTimingFunctionLinear];
	rot.fromValue = @((from + offset) * M_PI);
	rot.toValue = @((to + offset) * M_PI);
	op.fromValue = @(up ? from : 1 - from);
	op.toValue = @(up ? to : 1 - to);
	rot.duration = op.duration = duration;
	rot.timingFunction = op.timingFunction = lin;
	[g addAnimation:rot forKey:@"rotation"];
	[g addAnimation:op forKey:@"opacity"];
}

void
tray_expander_show(void *target, double width, double height, double scale,
    int expanded, int hovered)
{
	CALayer *layer = (__bridge CALayer *)target, *down = glyph(layer, @"down", 1),
	    *up = glyph(layer, @"up", 1), *shown = down.presentationLayer ?: down;
	NSNumber *was = [layer valueForKey:expandedkey];
	int want = expanded != 0;
	double to = want ? 1 : 0, from = was ? 1 - shown.opacity : to;

	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	place(down, "arrow-down", width, height, scale, hovered);
	place(up, "arrow-up", width, height, scale, hovered);
	if (!was || [was intValue] != want) {
		double dur = fabs(to - from) * 0.1;
		turn(down, from, to, dur);
		turn(up, from, to, dur);
		[layer setValue:@(want) forKey:expandedkey];
	}
	[CATransaction commit];
}

void
tray_expander_clear(void *target)
{
	CALayer *layer = (__bridge CALayer *)target, *g;
	if (!layer || ![layer valueForKey:expandedkey])
		return;
	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	if ((g = glyph(layer, @"down", 0))) [g removeFromSuperlayer];
	if ((g = glyph(layer, @"up", 0))) [g removeFromSuperlayer];
	[layer setValue:nil forKey:expandedkey];
	[CATransaction commit];
}
