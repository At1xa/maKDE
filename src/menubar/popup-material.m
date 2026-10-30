/*
 * Applet popups take the panel's look over KWin's blur. A popup's outermost
 * material is three sibling layers: a backdrop, one solid fill and Apple's
 * colour-adapting chameleon layer (Control Center's module window on Darwin
 * 23: a 0.157 grey fill at 40% and the chameleon at 5%). The panel draws its
 * theme background at Oxygen's body opacity over the same blur, so the fill
 * takes that colour and opacity and the chameleon is hidden. Materials nested
 * inside keep their own tint, so a popup's tiles stay apart from it. Popups
 * are windows at status level and above, other than the status bar's own.
 * The owner may build or reset a material after the window shows, so every
 * update of a visible popup looks again.
 */
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

#include "popup-material.h"

static CGColorRef fill;
static float opacity;
static NSMutableArray *tokens;
/* Each changed layer and its own fill and opacity. */
static NSMapTable<CALayer *, NSArray *> *native;

static int
material(NSArray<CALayer *> *c)
{
	static Class backdrop, chameleon;

	if (!backdrop) {
		backdrop = NSClassFromString(@"CABackdropLayer");
		chameleon = NSClassFromString(@"CAChameleonLayer");
	}
	return backdrop && chameleon && c.count == 3 &&
	    [c[0] isKindOfClass:backdrop] && c[1].backgroundColor &&
	    !c[1].sublayers.count && [c[2] isKindOfClass:chameleon];
}

static void
set(CALayer *layer, CGColorRef color, float alpha)
{
	if (layer.opacity == alpha && (!color ||
	    CGColorEqualToColor(layer.backgroundColor, color)))
		return;
	if (![native objectForKey:layer])
		[native setObject:@[layer.backgroundColor ?
		    (__bridge id)layer.backgroundColor : NSNull.null,
		    @(layer.opacity)] forKey:layer];
	if (color)
		layer.backgroundColor = color;
	layer.opacity = alpha;
}

static void
theme(NSWindow *window)
{
	static Class bar;
	NSMutableArray<CALayer *> *queue;
	NSArray<CALayer *> *children;
	CALayer *layer;

	if (!bar)
		bar = NSClassFromString(@"NSStatusBarWindow");
	if (!fill || !window.visible || window.level < NSStatusWindowLevel ||
	    (bar && [window isKindOfClass:bar]) || !window.contentView.layer)
		return;
	queue = [NSMutableArray arrayWithObject:window.contentView.layer];
	while (queue.count) {
		layer = queue.firstObject;
		[queue removeObjectAtIndex:0];
		children = layer.sublayers;
		if (material(children)) {
			[CATransaction begin];
			[CATransaction setDisableActions:YES];
			set(children[1], fill, opacity);
			set(children[2], NULL, 0);
			[CATransaction commit];
			return;
		}
		if (children)
			[queue addObjectsFromArray:children];
	}
}

void
mak4_popup_material_install(double r, double g, double b, double alpha)
{
	NSString *name;

	mak4_popup_material_remove();
	fill = CGColorCreateSRGB(r, g, b, 1);
	opacity = (float)alpha;
	native = [NSMapTable weakToStrongObjectsMapTable];
	tokens = [NSMutableArray new];
	for (name in @[NSWindowDidChangeOcclusionStateNotification,
	    NSWindowDidBecomeKeyNotification, NSWindowDidUpdateNotification])
		[tokens addObject:[NSNotificationCenter.defaultCenter
		    addObserverForName:name object:nil queue:nil
		    usingBlock:^(NSNotification *note) {
			theme(note.object);
		}]];
	for (NSWindow *window in NSApp.windows)
		theme(window);
}

void
mak4_popup_material_remove(void)
{
	NSArray *values;
	CALayer *layer;
	id color;

	for (id token in tokens)
		[NSNotificationCenter.defaultCenter removeObserver:token];
	tokens = nil;
	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	for (layer in native) {
		values = [native objectForKey:layer];
		color = values[0];
		layer.backgroundColor = color == NSNull.null ? NULL :
		    (__bridge CGColorRef)color;
		layer.opacity = [values[1] floatValue];
	}
	[CATransaction commit];
	native = nil;
	if (fill)
		CGColorRelease(fill);
	fill = NULL;
}
