#import <AppKit/AppKit.h>
#include <math.h>
#include "tray-accessibility.h"

@interface MAK4TrayControl : NSAccessibilityElement
@property(nonatomic, weak) MAK4TrayAccessibleView *slot;
@property(nonatomic, copy) NSDictionary *descriptor;
@end

static int shown(MAK4TrayAccessibleView *v) {
	return v && !v.hiddenOrHasHiddenAncestor && v.window.visible && v.window.onActiveSpace && !NSIsEmptyRect(v.bounds);
}

static int numbers(id value, NSUInteger count) {
	if (![value isKindOfClass:NSArray.class] || [value count] != count) return 0;
	for (id n in value) if (![n isKindOfClass:NSNumber.class] || !isfinite([n doubleValue])) return 0;
	return 1;
}

NSString *mak4_tray_accessibility_command(NSInteger item, NSString *control) {
	return [NSString stringWithFormat:@"%ld %@", (long)item, control];
}

void mak4_tray_accessibility_metadata(MAK4TrayAccessibleView *view, NSDictionary *meta) {
	NSArray *controls = meta[@"axControls"];
	NSMutableArray *accepted;
	NSMutableSet *ids;

	view.accessibilityLabel = [meta[@"axLabel"] isKindOfClass:NSString.class] ? meta[@"axLabel"] : nil;
	view.accessibilityEnabled = [meta[@"axEnabled"] isKindOfClass:NSNumber.class] && [meta[@"axEnabled"] boolValue];
	if ([view.trayControls isEqual:controls]) return;
	if (![controls isKindOfClass:NSArray.class] || !controls.count || controls.count > 256) { view.trayControls = @[]; return; }
	accepted = [NSMutableArray new]; ids = [NSMutableSet new];
	for (id c in controls) {
		if (![c isKindOfClass:NSDictionary.class] || ![c[@"id"] isKindOfClass:NSString.class] ||
		    ![c[@"id"] length] || [c[@"id"] length] > 32 || [ids containsObject:c[@"id"]] ||
		    ![c[@"label"] isKindOfClass:NSString.class] || ![c[@"enabled"] isKindOfClass:NSNumber.class] ||
		    !numbers(c[@"frame"], 4) || !numbers(c[@"size"], 2)) {
			[accepted removeAllObjects]; break;
		}
		[ids addObject:c[@"id"]]; [accepted addObject:c];
	}
	view.trayControls = accepted;
}

@implementation MAK4TrayControl
- (id)accessibilityParent { return self.slot; }
- (NSString *)accessibilityLabel { return self.descriptor[@"label"]; }
- (BOOL)isAccessibilityEnabled { return self.slot.accessibilityEnabled && [self.descriptor[@"enabled"] boolValue]; }
- (NSString *)accessibilityRole { return [self.descriptor[@"role"] isKindOfClass:NSString.class] ? self.descriptor[@"role"] : NSAccessibilityButtonRole; }
- (id)accessibilityValue { id v = self.descriptor[@"value"]; return [v isKindOfClass:NSString.class] || [v isKindOfClass:NSNumber.class] ? v : nil; }
- (BOOL)isAccessibilityElement {
	return shown(self.slot) && self.slot.trayControlRequest &&
	    [self.slot.accessibilityChildren indexOfObjectIdenticalTo:self] != NSNotFound && !NSIsEmptyRect(self.accessibilityFrame);
}
- (NSRect)accessibilityFrame {
	MAK4TrayAccessibleView *slot = self.slot;
	NSArray *r = self.descriptor[@"frame"], *s = self.descriptor[@"size"];
	if (!slot) return NSZeroRect;
	NSRect f = NSMakeRect([r[0] doubleValue] + (NSWidth(slot.bounds) - [s[0] doubleValue]) / 2,
	    [r[1] doubleValue] + (NSHeight(slot.bounds) - [s[1] doubleValue]) / 2, [r[2] doubleValue], [r[3] doubleValue]);
	f = NSIntersectionRect(f, slot.bounds);
	return NSIsEmptyRect(f) ? NSZeroRect : [slot.window convertRectToScreen:[slot convertRect:f toView:nil]];
}
- (BOOL)accessibilityPerformPress {
	return self.isAccessibilityElement && self.isAccessibilityEnabled &&
	    self.slot.trayControlRequest && self.slot.trayControlRequest(self.descriptor[@"id"]);
}
- (BOOL)isAccessibilitySelectorAllowed:(SEL)sel {
	if (sel == @selector(accessibilityPerformIncrement) || sel == @selector(accessibilityPerformDecrement)) {
		NSString *r = self.accessibilityRole;
		return [r isEqual:NSAccessibilitySliderRole] || [r isEqual:NSAccessibilityIncrementorRole];
	}
	return [super isAccessibilitySelectorAllowed:sel];
}
- (BOOL)adjust:(NSString *)action {
	return self.isAccessibilityElement && self.isAccessibilityEnabled &&
	    [self isAccessibilitySelectorAllowed:@selector(accessibilityPerformIncrement)] &&
	    self.slot.trayControlRequest && self.slot.trayControlRequest([NSString stringWithFormat:@"%@ %@", self.descriptor[@"id"], action]);
}
- (BOOL)accessibilityPerformIncrement { return [self adjust:@"increment"]; }
- (BOOL)accessibilityPerformDecrement { return [self adjust:@"decrement"]; }
@end

@implementation MAK4TrayAccessibleView { NSArray *_controls; }
@synthesize trayControls = _trayControls;

- (void)setTrayControls:(NSArray *)controls {
	if ([_trayControls isEqual:controls]) return;
	_trayControls = [controls copy];
	NSMutableArray *next = [NSMutableArray new];
	for (NSDictionary *d in controls) {
		MAK4TrayControl *el = nil;
		for (MAK4TrayControl *old in _controls) if ([old.descriptor[@"id"] isEqual:d[@"id"]]) { el = old; break; }
		if (!el) el = [MAK4TrayControl new];
		el.slot = self; el.descriptor = d; [next addObject:el];
	}
	_controls = next;
}
- (NSArray *)accessibilityChildren { return shown(self) && self.trayControlRequest ? _controls : @[]; }
- (BOOL)isAccessibilityElement { return (self.trayPress || (_controls.count && self.trayControlRequest)) && self.accessibilityLabel.length && shown(self); }
- (NSString *)accessibilityRole { return _controls.count ? NSAccessibilityGroupRole : NSAccessibilityButtonRole; }
- (BOOL)accessibilityPerformPress {
	BOOL (^press)(void) = self.trayPress;
	return !_controls.count && self.isAccessibilityElement && self.accessibilityEnabled && press && press();
}
@end
