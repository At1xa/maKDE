#import <AppKit/AppKit.h>
#include <ApplicationServices/ApplicationServices.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "../src/dock/minimize-target.h"
#include "../src/panel/minimize-targets.h"

#define CHECK(e) do { \
	if (!(e)) { \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
		exit(1); \
	} \
} while (0)

@interface TargetButton : NSObject
@property NSRect iconRect;
@end
@implementation TargetButton
- (NSRect)convertRect:(NSRect)rect toView:(NSView *)view
{
	(void)view;
	return rect;
}
@end

@interface TargetApplet : NSObject
@property NSArray *items, *taskButtons;
@property unsigned layouts;
@end
@implementation TargetApplet
- (void)layoutSubtreeIfNeeded { ++_layouts; }
@end

@interface TargetView : NSObject
@property TargetApplet *taskApplet;
@end
@implementation TargetView
@end

@interface TargetWindow : NSObject
@property NSRect frame;
@property NSScreen *screen;
@property TargetView *view;
@property BOOL active;
@end
@implementation TargetWindow
- (BOOL)isOnActiveSpace { return _active; }
- (NSRect)convertRectToScreen:(NSRect)rect
{
	rect.origin.x += _frame.origin.x;
	rect.origin.y += _frame.origin.y;
	return rect;
}
@end

@interface TargetHost : NSObject
@property NSArray *windows;
@end
@implementation TargetHost
- (TargetView *)viewIn:(TargetWindow *)window { return window.view; }
@end

int
main(void)
{
	@autoreleasepool {
		TargetHost *host = [TargetHost new];
		TargetWindow *window = [TargetWindow new];
		TargetButton *button = [TargetButton new];
		TargetApplet *applet = [TargetApplet new];
		TargetView *view = [TargetView new];
		const struct Mak4MinimizeTarget *target;
		ProcessSerialNumber psn;
		int (*resolve)(int, void *);
		CFDataRef data;
		double top;

		[NSApplication sharedApplication];
		resolve = dlsym(RTLD_DEFAULT, "GetProcessForPID");
		CHECK(resolve && !resolve(getpid(), &psn));
		window.screen = NSScreen.screens.firstObject;
		CHECK(window.screen);
		window.frame = NSMakeRect(100, 200, 400, 48);
		window.active = YES;
		button.iconRect = NSMakeRect(3, 4, 20, 20);
		applet.items = @[@{@"pids": @[@(getpid()), @2147483647]}];
		applet.taskButtons = @[button];
		view.taskApplet = applet;
		window.view = view;
		host.windows = @[window];
		top = NSMaxY(window.screen.frame);
		data = mak4_minimize_targets((__bridge void *)host);
		CHECK(data && CFDataGetLength(data) == sizeof(*target));
		target = (const void *)CFDataGetBytePtr(data);
		CHECK(target->icon.origin.x == 103);
		CHECK(target->icon.origin.y == top - 224);
		CHECK(target->icon.size.width == 20);
		CHECK(target->icon.size.height == 20);
		CHECK(target->screen.origin.x == window.screen.frame.origin.x);
		CHECK(target->screen.origin.y == top - NSMaxY(window.screen.frame));
		CHECK(target->psn[0] == psn.highLongOfPSN);
		CHECK(target->psn[1] == psn.lowLongOfPSN);
		CHECK(applet.layouts == 1);
		CFRelease(data);
		window.active = NO;
		data = mak4_minimize_targets((__bridge void *)host);
		CHECK(data && !CFDataGetLength(data));
		CHECK(applet.layouts == 1);
		CFRelease(data);
		window.active = YES;
		button.iconRect = NSZeroRect;
		data = mak4_minimize_targets((__bridge void *)host);
		CHECK(data && !CFDataGetLength(data));
		CHECK(applet.layouts == 2);
		CFRelease(data);
	}
	puts("PASS: minimize target coordinates, owner identity, "
	    "inactive windows and empty icons");
	return 0;
}
