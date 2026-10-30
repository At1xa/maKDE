#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <limits.h>
#include <math.h>

#include "status-accessibility.h"
#include "status-ax-target.h"

static int press(id target);
static int event_context(NSView *view, NSInteger window,
    void (^set_event)(NSEvent *), BOOL (^perform)(void));

static NSMutableDictionary *
controls(NSView *view)
{
	const void *key = sel_registerName("mak4StatusAccessibilityControls");
	NSMutableDictionary *state = objc_getAssociatedObject(view, key);

	if (!state) {
		state = [@{@"targets": [NSMapTable weakToStrongObjectsMapTable],
		    @"next": @1} mutableCopy];
		objc_setAssociatedObject(view, key, state,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	}
	return state;
}

static NSString *
label(NSView *view, id target)
{
	NSString *text = [target accessibilityLabel];

	if (!text.length && [target isKindOfClass:NSButton.class])
		text = [(NSButton *)target title];
	if (!text.length && [target isKindOfClass:NSView.class])
		text = [(NSView *)target toolTip];
	return text.length ? text : view.accessibilityLabel ?: @"";
}

static NSArray *
descriptors(NSView *view, NSArray *targets)
{
	NSMutableDictionary *state = controls(view);
	NSMapTable *map = state[@"targets"];
	NSMutableArray *result = [NSMutableArray new];
	NSString *identity;
	id role, value;
	NSRect frame, root = NSZeroRect;
	BOOL measured = NO;
	NSSize size = view.bounds.size;
	int enabled = mak4_status_ax_enabled((__bridge void *)view);
	unsigned long long next;

	for (id old in map.keyEnumerator.allObjects)
		if ([targets indexOfObjectIdenticalTo:old] == NSNotFound)
			[map removeObjectForKey:old];
	for (id target in targets) {
		identity = [map objectForKey:target];
		if (!identity) {
			next = [state[@"next"] unsignedLongLongValue];
			if (next == ULLONG_MAX)
				return @[];
			identity = [@(next) stringValue];
			state[@"next"] = @(next + 1);
			[map setObject:identity forKey:target];
		}
		if ([target isKindOfClass:NSView.class]) {
			frame = [target convertRect:[target bounds] toView:view];
			if (view.flipped)
				frame.origin.y = NSHeight(view.bounds) - NSMaxY(frame);
		} else {
			if (!measured) {
				root = [view.window convertRectToScreen:
				    [view convertRect:view.bounds toView:nil]];
				measured = YES;
			}
			frame = [target accessibilityFrame];
			frame.origin.x -= NSMinX(root);
			frame.origin.y -= NSMinY(root);
		}
		if (!isfinite(NSMinX(frame)) || !isfinite(NSMinY(frame)) ||
		    !isfinite(NSWidth(frame)) || !isfinite(NSHeight(frame)))
			continue;
		role = [target accessibilityRole];
		value = [target respondsToSelector:@selector(accessibilityValue)] ?
		    [target accessibilityValue] : nil;
		if (![value isKindOfClass:NSString.class] &&
		    ![value isKindOfClass:NSNumber.class])
			value = NSNull.null;
		[result addObject:@{@"id": identity,
		    @"label": label(view, target),
		    @"role": [role isKindOfClass:NSString.class] ? role :
		        NSAccessibilityButtonRole, @"value": value,
		    @"enabled": @(enabled &&
		        mak4_status_ax_enabled((__bridge void *)target)),
		    @"frame": @[@(NSMinX(frame)), @(NSMinY(frame)),
		        @(NSWidth(frame)), @(NSHeight(frame))],
		    @"size": @[@(size.width), @(size.height)]}];
	}
	return result;
}

NSDictionary *
mak4_status_accessibility(NSView *view, int menu)
{
	NSString *label;
	id target;
	__unsafe_unretained id targets[256];
	NSArray *children;
	int count;

	@try {
		count = mak4_status_ax_targets((__bridge void *)view,
		    targets, 256);
		target = count == 1 ? targets[0] : nil;
		children = !menu && count > 1 ? descriptors(view,
		    [NSArray arrayWithObjects:targets count:(NSUInteger)count]) : @[];
		label = view.accessibilityLabel;
		if (!label.length)
			label = [target accessibilityLabel];
		if (!label.length && [view isKindOfClass:NSButton.class])
			label = [(NSButton *)view title];
		if (!label.length)
			label = view.toolTip;
		if (!label.length)
			label = NSProcessInfo.processInfo.processName;
		return @{ @"axLabel": label ?: @"", @"axControls": children,
		    @"axEnabled": @(mak4_status_ax_enabled((__bridge void *)view) &&
		        (menu || children.count || (target && mak4_status_ax_enabled(
		            (__bridge void *)target)))) };
	} @catch (NSException *exception) {
		(void)exception;
		return @{ @"axLabel": @"", @"axEnabled": @NO };
	}
}

int
mak4_status_accessibility_control_context(NSView *view, NSString *identity,
    NSInteger window, void (^set_event)(NSEvent *))
{
	__unsafe_unretained id targets[256];
	NSMapTable *map;
	id target;
	int count, i;

	@try {
		if (!identity.length || !mak4_status_ax_enabled(
		    (__bridge void *)view))
			return 0;
		count = mak4_status_ax_targets((__bridge void *)view,
		    targets, 256);
		map = controls(view)[@"targets"];
		for (i = 0; i < count; i++) {
			target = targets[i];
			if ([[map objectForKey:target] isEqual:identity])
				return event_context(view, window, set_event,
				    ^BOOL { return press(target); });
		}
	} @catch (NSException *exception) {
		(void)exception;
	}
	return 0;
}

int
mak4_status_accessibility_press(NSView *view)
{
	id target;

	@try {
		target = (__bridge id)mak4_status_ax_target((__bridge void *)view);
		if (!mak4_status_ax_enabled((__bridge void *)view))
			return 0;
		return press(target);
	} @catch (NSException *exception) {
		(void)exception;
		return 0;
	}
}

static int
press(id target)
{
	NSButton *button;

	if (!mak4_status_ax_enabled((__bridge void *)target))
		return 0;
	/* AppKit refuses AX press on a windowless NSStatusBarButton. */
	if ([target isKindOfClass:NSButton.class]) {
		button = target;
		return button.action && [button sendAction:button.action
		    to:button.target];
	}
	return [target accessibilityPerformPress];
}

int
mak4_status_accessibility_activate(NSView *view, int menu,
    BOOL (^present)(void))
{
	@try {
		if (!mak4_status_ax_enabled((__bridge void *)view))
			return 0;
		return (menu && present && present()) ||
		    mak4_status_accessibility_press(view);
	} @catch (NSException *exception) {
		(void)exception;
		return 0;
	}
}

static int
event_context(NSView *view, NSInteger window,
    void (^set_event)(NSEvent *), BOOL (^perform)(void))
{
	NSEvent *previous, *event;
	NSPoint point;

	if (!view || !set_event)
		return 0;
	previous = NSApp.currentEvent;
	point = NSMakePoint(NSMidX(view.bounds), NSMidY(view.bounds));
	event = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown
	    location:point modifierFlags:0
	    timestamp:NSProcessInfo.processInfo.systemUptime
	    windowNumber:window
	    context:nil eventNumber:0 clickCount:1 pressure:1];
	@try {
		set_event(event);
		return perform();
	} @finally {
		set_event(previous);
	}
}

int
mak4_status_accessibility_activate_context(NSView *view, int menu,
    NSInteger window, void (^set_event)(NSEvent *), BOOL (^present)(void))
{
	return event_context(view, window, set_event, ^BOOL {
		return mak4_status_accessibility_activate(view, menu, present);
	});
}

NSArray *
mak4_status_accessibility_request(const char *request)
{
	NSString *text = request ? [NSString stringWithUTF8String:request] : nil;
	NSArray *parts = [text componentsSeparatedByString:@" "];

	if (!parts.count || parts.count > 2 || ![parts[0] length] ||
	    (parts.count == 2 && ![parts[1] length]))
		return nil;
	return parts;
}

int
mak4_status_accessibility_request_context(NSView *view, int menu,
    NSArray *request, NSInteger window, void (^set_event)(NSEvent *),
    BOOL (^present)(void))
{
	if (request.count == 2)
		return !menu && mak4_status_accessibility_control_context(view, request[1],
		    window, set_event);
	return mak4_status_accessibility_activate_context(view, menu,
	    window, set_event, present);
}
