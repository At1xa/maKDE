#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <math.h>

#include "composition-cache.h"
#include "retired-keys.h"

@interface MAK4CompositionCache : NSObject
@property(nonatomic, strong) NSMutableDictionary *children;
@property(nonatomic) CGFloat edge, spacing;
@end
@implementation MAK4CompositionCache
@end

static MAK4CompositionCache *
cache(id parent, int create)
{
	MAK4CompositionCache *state;
	SEL key = sel_registerName("mak4CompositionCache");

	state = objc_getAssociatedObject(parent, key);
	if (!state && create) {
		state = [MAK4CompositionCache new];
		state.edge = NAN;
		objc_setAssociatedObject(parent, key, state,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	}
	return state;
}

NSView *
mak4_panel_child(NSView *parent, NSString *key, NSView *(^create)(void))
{
	MAK4CompositionCache *state;
	NSView *child;

	state = cache(parent, 0);
	child = state.children[key];
	if (child.superview == parent && [child.identifier isEqual:key])
		return child;
	[state.children removeObjectForKey:key];
	child = create ? create() : nil;
	if (child) {
		state = cache(parent, 1);
		if (!state.children)
			state.children = [NSMutableDictionary new];
		child.identifier = key;
		[parent addSubview:child];
		state.children[key] = child;
	}
	return child;
}

void
mak4_panel_remove_children(NSView *parent, NSSet *wanted)
{
	MAK4CompositionCache *state = cache(parent, 0);
	NSArray *retired;
	NSView *child;

	retired = CFBridgingRelease(mak4_retired_set_keys(
	    (__bridge CFDictionaryRef)state.children, (__bridge CFSetRef)wanted));
	for (NSString *key in retired)
		if (![wanted containsObject:key]) {
			child = state.children[key];
			if (child.superview == parent)
				[child removeFromSuperview];
			if (state.children[key] == child)
				[state.children removeObjectForKey:key];
		}
}

void
mak4_panel_popup_set(NSWindow *window, CGFloat edge, CGFloat spacing)
{
	MAK4CompositionCache *state = cache(window, 1);

	state.edge = edge;
	state.spacing = spacing;
}

CGFloat
mak4_panel_popup_edge(NSWindow *window)
{
	MAK4CompositionCache *state = cache(window, 0);

	return state ? state.edge : NAN;
}

CGFloat
mak4_panel_popup_spacing(NSWindow *window)
{
	return cache(window, 0).spacing;
}

int
mak4_panel_reveal(NSWindow *window, NSRect base, double amount, double height)
{
	int changed = 0;

	if (!window || !isfinite(amount) || amount < 0 || amount > 1 ||
	    !isfinite(height) || height <= 0)
		return 0;
	base.origin.y += round((1 - amount) * height);
	if (!NSEqualRects(window.frame, base)) {
		[window setFrame:base display:NO];
		changed = 1;
	}
	if ((amount > 0) != window.visible) {
		if (amount > 0)
			[window orderFrontRegardless];
		else
			[window orderOut:nil];
		changed = 1;
	}
	return changed;
}
