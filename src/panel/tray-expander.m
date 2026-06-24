/*
 * ExpanderArrow.qml: both arrows rotate by 180 degrees and cross-fade, with
 * linear easing over Units.shortDuration (100 ms in Kirigami's
 * platform/units.cpp), at a constant rate from wherever a reversed change
 * stands. Core Animation runs it in the panel window, so no process draws a
 * frame of it.
 */
#import <QuartzCore/QuartzCore.h>
#include <math.h>

#include "tray-art.h"
#include "tray-expander.h"

static CALayer *glyph(CALayer *layer, NSString *name, int create);
static void place(CALayer *glyph, const char *icon, double width,
    double height, double scale, int hovered);
static void turn(CALayer *glyph, double from, double to, double duration);

static NSString *const expandedkey = @"mak4.expander.expanded";

static CALayer *
glyph(CALayer *layer, NSString *name, int create)
{
	CALayer *g;

	for (g in layer.sublayers)
		if ([g.name isEqual:name])
			return g;
	if (!create)
		return nil;
	g = [CALayer layer];
	g.name = name;
	[layer addSublayer:g];
	return g;
}

static void
place(CALayer *g, const char *icon, double width, double height,
    double scale, int hovered)
{
	CGImageRef image;
	CGPoint centre;

	image = tray_art(icon, scale > 1, hovered);
	if ((__bridge CGImageRef)g.contents != image) {
		g.contents = (__bridge id)image;
		g.contentsScale = image ?
		    CGImageGetWidth(image) / 22.0 : scale;
	}
	if (!CGRectEqualToRect(g.bounds, CGRectMake(0, 0, 22, 22)))
		g.bounds = CGRectMake(0, 0, 22, 22);
	centre = CGPointMake(width / 2, height / 2);
	if (!CGPointEqualToPoint(g.position, centre))
		g.position = centre;
}

/* Phase 0 is collapsed, 1 expanded; the down arrow leads by half a turn. */
static void
turn(CALayer *g, double from, double to, double duration)
{
	int up;
	double offset;
	CABasicAnimation *rotation, *opacity;
	CAMediaTimingFunction *linear;

	up = [g.name isEqual:@"up"];
	offset = up ? -1 : 0;
	[g setValue:@((to + offset) * M_PI)
	    forKeyPath:@"transform.rotation.z"];
	g.opacity = up ? to : 1 - to;
	if (duration <= 0) {
		[g removeAllAnimations];
		return;
	}
	rotation = [CABasicAnimation
	    animationWithKeyPath:@"transform.rotation.z"];
	rotation.fromValue = @((from + offset) * M_PI);
	rotation.toValue = @((to + offset) * M_PI);
	opacity = [CABasicAnimation animationWithKeyPath:@"opacity"];
	opacity.fromValue = @(up ? from : 1 - from);
	opacity.toValue = @(up ? to : 1 - to);
	rotation.duration = opacity.duration = duration;
	linear = [CAMediaTimingFunction
	    functionWithName:kCAMediaTimingFunctionLinear];
	rotation.timingFunction = opacity.timingFunction = linear;
	[g addAnimation:rotation forKey:@"rotation"];
	[g addAnimation:opacity forKey:@"opacity"];
}

void
tray_expander_show(void *target, double width, double height, double scale,
    int expanded, int hovered)
{
	CALayer *layer, *down, *up, *shown;
	NSNumber *was;
	double from, to;

	layer = (__bridge CALayer *)target;
	was = [layer valueForKey:expandedkey];
	down = glyph(layer, @"down", 1);
	up = glyph(layer, @"up", 1);
	to = expanded ? 1 : 0;
	shown = down.presentationLayer ?: down;
	from = was ? 1 - shown.opacity : to;
	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	place(down, "arrow-down", width, height, scale, hovered);
	place(up, "arrow-up", width, height, scale, hovered);
	if (!was || [was intValue] != expanded) {
		turn(down, from, to, fabs(to - from) * 0.1);
		turn(up, from, to, fabs(to - from) * 0.1);
		[layer setValue:@(expanded) forKey:expandedkey];
	}
	[CATransaction commit];
}

void
tray_expander_clear(void *target)
{
	CALayer *layer, *g;

	layer = (__bridge CALayer *)target;
	if (!layer || ![layer valueForKey:expandedkey])
		return;
	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	if ((g = glyph(layer, @"down", 0)))
		[g removeFromSuperlayer];
	if ((g = glyph(layer, @"up", 0)))
		[g removeFromSuperlayer];
	[layer setValue:nil forKey:expandedkey];
	[CATransaction commit];
}
