#import <AppKit/AppKit.h>
#import <objc/runtime.h>

#include "status-accessibility.h"

static int
enabled(NSView *view)
{
	return view && (![view isKindOfClass:NSControl.class] ||
	    [(NSControl *)view isEnabled]);
}

NSDictionary *
mak4_status_accessibility(NSView *view, int menu)
{
	NSString *label;
	int actionable;

	@try {
		label = view.accessibilityLabel;
		if (!label.length && [view isKindOfClass:NSButton.class])
			label = [(NSButton *)view title];
		if (!label.length)
			label = view.toolTip;
		if (!label.length)
			label = NSProcessInfo.processInfo.processName;
		actionable = menu || ([view isKindOfClass:NSButton.class] ?
		    [(NSButton *)view action] != NULL :
		    class_getMethodImplementation(view.class,
		    @selector(accessibilityPerformPress)) !=
		    class_getMethodImplementation(NSView.class,
		    @selector(accessibilityPerformPress)));
		return @{ @"axLabel": label ?: @"",
		    @"axEnabled": @(enabled(view) && actionable) };
	} @catch (NSException *exception) {
		(void)exception;
		return @{ @"axLabel": @"", @"axEnabled": @NO };
	}
}

int
mak4_status_accessibility_press(NSView *view)
{
	NSButton *button;

	@try {
		if (!enabled(view))
			return 0;
		/* AppKit refuses AX press on a windowless NSStatusBarButton. */
		if ([view isKindOfClass:NSButton.class]) {
			button = (NSButton *)view;
			return button.action && [button sendAction:button.action
			    to:button.target];
		}
		return [view accessibilityPerformPress];
	} @catch (NSException *exception) {
		(void)exception;
		return 0;
	}
}

int
mak4_status_accessibility_activate(NSView *view, int menu,
    BOOL (^present)(void))
{
	@try {
		if (![mak4_status_accessibility(view, menu)[@"axEnabled"] boolValue])
			return 0;
		return (menu && present && present()) ||
		    mak4_status_accessibility_press(view);
	} @catch (NSException *exception) {
		(void)exception;
		return 0;
	}
}

int
mak4_status_accessibility_activate_context(NSView *view, int menu,
    NSInteger window, void (^set_event)(NSEvent *), BOOL (^present)(void))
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
		return mak4_status_accessibility_activate(view, menu, present);
	} @finally {
		set_event(previous);
	}
}
