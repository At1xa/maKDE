#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <math.h>
#include "composition-cache.h"
#include "retired-keys.h"

@interface MAK4CompositionCache : NSObject
@property(nonatomic, strong) NSMutableDictionary *children;
@property(nonatomic) CGFloat edge, spacing;
@property(nonatomic, strong) NSArray *tray;
@property(nonatomic, strong) NSColor *trayColor;
@property(nonatomic) NSRect trayArea;
@end
@implementation MAK4CompositionCache
@end

static MAK4CompositionCache *cache(id parent, int create) {
	SEL key = sel_registerName("mak4CompositionCache");
	MAK4CompositionCache *s = objc_getAssociatedObject(parent, key);
	if (!s && create) { s = [MAK4CompositionCache new]; s.edge = NAN; objc_setAssociatedObject(parent, key, s, OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
	return s;
}

int mak4_panel_tray_changed(NSView *parent, NSArray *items, NSRect area, NSColor *color) {
	MAK4CompositionCache *s = cache(parent, 1);
	if (s.tray && (s.tray == items || [s.tray isEqual:items]) && NSEqualRects(s.trayArea, area) &&
	    (s.trayColor == color || [s.trayColor isEqual:color]))
		return 0;
	s.tray = items; s.trayArea = area; s.trayColor = color;
	return 1;
}

NSView *mak4_panel_child(NSView *parent, NSString *key, NSView *(^create)(void)) {
	MAK4CompositionCache *s = cache(parent, 0);
	NSView *child = s.children[key];
	if (child.superview == parent && [child.identifier isEqual:key]) return child;
	[s.children removeObjectForKey:key];
	if ((child = create ? create() : nil)) {
		s = cache(parent, 1);
		if (!s.children) s.children = [NSMutableDictionary new];
		child.identifier = key; [parent addSubview:child]; s.children[key] = child;
	}
	return child;
}

void mak4_panel_remove_children(NSView *parent, NSSet *wanted) {
	MAK4CompositionCache *s = cache(parent, 0);
	NSArray *retired = CFBridgingRelease(mak4_retired_set_keys((__bridge CFDictionaryRef)s.children, (__bridge CFSetRef)wanted));
	for (NSString *key in retired) {
		if ([wanted containsObject:key]) continue;
		NSView *child = s.children[key];
		if (child.superview == parent) [child removeFromSuperview];
		if (s.children[key] == child) [s.children removeObjectForKey:key];
	}
}

void mak4_panel_popup_set(NSWindow *w, CGFloat edge, CGFloat spacing) { MAK4CompositionCache *s = cache(w, 1); s.edge = edge; s.spacing = spacing; }
CGFloat mak4_panel_popup_edge(NSWindow *w) { MAK4CompositionCache *s = cache(w, 0); return s ? s.edge : NAN; }
CGFloat mak4_panel_popup_spacing(NSWindow *w) { return cache(w, 0).spacing; }

int mak4_panel_reveal(NSWindow *w, NSRect base, double amount, double height) {
	int changed = 0;
	if (!w || !isfinite(amount) || amount < 0 || amount > 1 || !isfinite(height) || height <= 0) return 0;
	base.origin.y += round((1 - amount) * height);
	if (!NSEqualRects(w.frame, base)) { [w setFrame:base display:NO]; changed = 1; }
	if ((amount > 0) != w.visible) {
		if (amount > 0) [w orderFrontRegardless]; else [w orderOut:nil];
		changed = 1;
	}
	return changed;
}
