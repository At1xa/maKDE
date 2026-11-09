#import <AppKit/AppKit.h>
#include <math.h>

#include "tray-accessibility.h"

@interface MAK4TrayControl : NSAccessibilityElement
@property(nonatomic, weak) MAK4TrayAccessibleView *slot;
@property(nonatomic, copy) NSDictionary *descriptor;
@end

static int
shown(MAK4TrayAccessibleView *view)
{
	return view && !view.hiddenOrHasHiddenAncestor &&
	    view.window.visible && view.window.onActiveSpace &&
	    !NSIsEmptyRect(view.bounds);
}

static int
numbers(id value, NSUInteger count)
{
	if (![value isKindOfClass:NSArray.class] || [value count] != count)
		return 0;
	for (id number in value)
		if (![number isKindOfClass:NSNumber.class] ||
		    !isfinite([number doubleValue]))
			return 0;
	return 1;
}

NSString *
mak4_tray_accessibility_command(NSInteger item, NSString *control)
{
	return [NSString stringWithFormat:@"%ld %@", (long)item, control];
}

void
mak4_tray_accessibility_metadata(MAK4TrayAccessibleView *view,
    NSDictionary *metadata)
{
	NSArray *controls = metadata[@"axControls"];
	NSMutableArray *accepted;
	NSMutableSet *identities;

	view.accessibilityLabel =
	    [metadata[@"axLabel"] isKindOfClass:NSString.class] ?
	    metadata[@"axLabel"] : nil;
	view.accessibilityEnabled =
	    [metadata[@"axEnabled"] isKindOfClass:NSNumber.class] &&
	    [metadata[@"axEnabled"] boolValue];
	if ([view.trayControls isEqual:controls])
		return;
	if (![controls isKindOfClass:NSArray.class] || !controls.count ||
	    controls.count > 256) {
		view.trayControls = @[];
		return;
	}
	accepted = [NSMutableArray new];
	identities = [NSMutableSet new];
	if ([controls isKindOfClass:NSArray.class] && controls.count <= 256)
		for (id control in controls) {
			if (![control isKindOfClass:NSDictionary.class] ||
			    ![control[@"id"] isKindOfClass:NSString.class] ||
			    ![control[@"id"] length] ||
			    [control[@"id"] length] > 32 ||
			    [identities containsObject:control[@"id"]] ||
			    ![control[@"label"] isKindOfClass:NSString.class] ||
			    ![control[@"enabled"] isKindOfClass:NSNumber.class] ||
			    !numbers(control[@"frame"], 4) ||
			    !numbers(control[@"size"], 2)) {
				[accepted removeAllObjects];
				break;
			}
			[identities addObject:control[@"id"]];
			[accepted addObject:control];
		}
	view.trayControls = accepted;
}

@implementation MAK4TrayControl
- (id)accessibilityParent
{
	return self.slot;
}

- (BOOL)isAccessibilityElement
{
	return shown(self.slot) && self.slot.trayControlRequest &&
	    [self.slot.accessibilityChildren indexOfObjectIdenticalTo:self] !=
	    NSNotFound && !NSIsEmptyRect(self.accessibilityFrame);
}

- (NSString *)accessibilityRole
{
	return [self.descriptor[@"role"] isKindOfClass:NSString.class] ?
	    self.descriptor[@"role"] : NSAccessibilityButtonRole;
}

- (id)accessibilityValue
{
	id value = self.descriptor[@"value"];

	return [value isKindOfClass:NSString.class] ||
	    [value isKindOfClass:NSNumber.class] ? value : nil;
}

- (NSString *)accessibilityLabel
{
	return self.descriptor[@"label"];
}

- (BOOL)isAccessibilityEnabled
{
	return self.slot.accessibilityEnabled &&
	    [self.descriptor[@"enabled"] boolValue];
}

- (NSRect)accessibilityFrame
{
	MAK4TrayAccessibleView *slot = self.slot;
	NSArray *rect = self.descriptor[@"frame"];
	NSArray *size = self.descriptor[@"size"];
	NSRect frame;

	if (!slot)
		return NSZeroRect;
	frame = NSMakeRect([rect[0] doubleValue], [rect[1] doubleValue],
	    [rect[2] doubleValue], [rect[3] doubleValue]);
	frame.origin.x += (NSWidth(slot.bounds) - [size[0] doubleValue]) / 2;
	frame.origin.y += (NSHeight(slot.bounds) - [size[1] doubleValue]) / 2;
	frame = NSIntersectionRect(frame, slot.bounds);
	if (NSIsEmptyRect(frame))
		return NSZeroRect;
	return [slot.window convertRectToScreen:
	    [slot convertRect:frame toView:nil]];
}

- (BOOL)accessibilityPerformPress
{
	MAK4TrayAccessibleView *slot = self.slot;

	return self.isAccessibilityElement && self.isAccessibilityEnabled &&
	    slot.trayControlRequest && slot.trayControlRequest(self.descriptor[@"id"]);
}

- (BOOL)isAccessibilitySelectorAllowed:(SEL)selector
{
	NSString *role;

	if (selector == @selector(accessibilityPerformIncrement) ||
	    selector == @selector(accessibilityPerformDecrement)) {
		role = self.accessibilityRole;
		return [role isEqual:NSAccessibilitySliderRole] ||
		    [role isEqual:NSAccessibilityIncrementorRole];
	}
	return [super isAccessibilitySelectorAllowed:selector];
}

- (BOOL)adjust:(NSString *)action
{
	MAK4TrayAccessibleView *slot = self.slot;

	return self.isAccessibilityElement && self.isAccessibilityEnabled &&
	    [self isAccessibilitySelectorAllowed:
	    @selector(accessibilityPerformIncrement)] &&
	    slot.trayControlRequest && slot.trayControlRequest(
	    [NSString stringWithFormat:@"%@ %@", self.descriptor[@"id"], action]);
}

- (BOOL)accessibilityPerformIncrement { return [self adjust:@"increment"]; }
- (BOOL)accessibilityPerformDecrement { return [self adjust:@"decrement"]; }
@end

@implementation MAK4TrayAccessibleView {
	NSArray *_controls;
}
@synthesize trayControls = _trayControls;

- (void)setTrayControls:(NSArray *)controls
{
	NSMutableArray *next;
	MAK4TrayControl *element;

	if ([_trayControls isEqual:controls])
		return;
	_trayControls = [controls copy];
	next = [NSMutableArray new];
	for (NSDictionary *descriptor in controls) {
		element = nil;
		for (MAK4TrayControl *old in _controls)
			if ([old.descriptor[@"id"] isEqual:descriptor[@"id"]]) {
				element = old;
				break;
			}
		if (!element)
			element = [MAK4TrayControl new];
		element.slot = self;
		element.descriptor = descriptor;
		[next addObject:element];
	}
	_controls = next;
}

- (NSArray *)accessibilityChildren
{
	return shown(self) && self.trayControlRequest ? _controls : @[];
}

- (BOOL)isAccessibilityElement
{
	return (self.trayPress || (_controls.count && self.trayControlRequest)) &&
	    self.accessibilityLabel.length && shown(self);
}

- (NSString *)accessibilityRole
{
	return _controls.count ? NSAccessibilityGroupRole :
	    NSAccessibilityButtonRole;
}

- (BOOL)accessibilityPerformPress
{
	BOOL (^press)(void) = self.trayPress;

	return !_controls.count && self.isAccessibilityElement &&
	    self.accessibilityEnabled &&
	    press && press();
}
@end
