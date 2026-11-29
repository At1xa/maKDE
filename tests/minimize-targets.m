#define TEST_APPKIT
#include "helpers.h"
#include <ApplicationServices/ApplicationServices.h>
#include <dlfcn.h>

#include "../src/dock/minimize-target.h"
#include "../src/panel/minimize-targets.h"

@interface TargetButton : NSObject
@property NSRect iconRect;
@end
@implementation TargetButton
- (NSRect)convertRect:(NSRect)rect toView:(NSView *)view { (void)view; return rect; }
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

@interface TargetScreen : NSObject
@property NSRect frame;
@end
@implementation TargetScreen
@end

@interface TargetBackground : NSObject
@property NSRect baseFrame;
@end
@implementation TargetBackground
- (NSRect)baseFrameAtIndex:(NSUInteger)index { (void)index; return _baseFrame; }
@end

@interface TargetWindow : NSObject
@property NSRect frame;
@property id screen;
@property TargetView *view;
@property BOOL active;
@property BOOL visible;
@end
@implementation TargetWindow
- (instancetype)init { if ((self = [super init])) _visible = YES; return self; }
- (BOOL)isOnActiveSpace { return _active; }
- (BOOL)isVisible { return _visible; }
- (NSRect)convertRectToScreen:(NSRect)rect { rect.origin.x += _frame.origin.x; rect.origin.y += _frame.origin.y; return rect; }
@end

@interface TargetHost : NSObject {
	TargetBackground *_background;
}
@property NSArray *windows;
- (void)setBackground:(TargetBackground *)bg;
@end
@implementation TargetHost
- (void)setBackground:(TargetBackground *)bg { _background = bg; }
- (TargetView *)viewIn:(TargetWindow *)window { return window.view; }
@end

int
main(void)
{
	@autoreleasepool {
		TargetHost *host = [TargetHost new];
		TargetWindow *window = [TargetWindow new];
		TargetWindow *window2 = [TargetWindow new];
		TargetButton *button = [TargetButton new];
		TargetButton *button2 = [TargetButton new];
		TargetApplet *applet = [TargetApplet new];
		TargetApplet *applet2 = [TargetApplet new];
		TargetView *view = [TargetView new];
		TargetView *view2 = [TargetView new];
		const struct Mak4MinimizeTarget *target;
		struct Mak4MinimizeQuery query;
		ProcessSerialNumber psn;
		int (*resolve)(int, void *);
		CFDataRef data, req;
		double top;

		[NSApplication sharedApplication];
		resolve = dlsym(RTLD_DEFAULT, "GetProcessForPID");
		CHECK(resolve && !resolve(getpid(), &psn));
		NSScreen *mainScreen = NSScreen.screens.firstObject;
		CHECK(mainScreen);
		window.screen = mainScreen;
		window.frame = NSMakeRect(100, 200, 400, 48);
		window.active = YES;
		button.iconRect = NSMakeRect(3, 4, 20, 20);
		applet.items = @[@{@"pids": @[@(getpid()), @2147483647]}];
		applet.taskButtons = @[button];
		view.taskApplet = applet;
		window.view = view;
		host.windows = @[window];
		top = NSMaxY(mainScreen.frame);
		data = mak4_minimize_targets((__bridge void *)host);
		CHECK(data && CFDataGetLength(data) == sizeof(*target));
		target = (const void *)CFDataGetBytePtr(data);
		CHECK(target->icon.origin.x == 103 &&
		    target->icon.origin.y == top - 224 &&
		    target->icon.size.width == 20 &&
		    target->icon.size.height == 20 &&
		    target->screen.origin.x == mainScreen.frame.origin.x &&
		    target->screen.origin.y ==
		        top - NSMaxY(mainScreen.frame) &&
		    target->psn[0] == psn.highLongOfPSN &&
		    target->psn[1] == psn.lowLongOfPSN &&
		    applet.layouts == 1);
		CFRelease(data);

		/* Query with NULL or empty data returns full list */
		data = mak4_minimize_targets_query((__bridge void *)host, NULL);
		CHECK(data && CFDataGetLength(data) == sizeof(*target));
		CFRelease(data);

		/* Targeted query picks matching screen & skips spacer items */
		TargetScreen *screen2 = [TargetScreen new];
		screen2.frame = NSMakeRect(mainScreen.frame.origin.x - 1200,
		    mainScreen.frame.origin.y, 1200, 800);
		window2.screen = screen2;
		window2.frame = NSMakeRect(mainScreen.frame.origin.x - 500,
		    mainScreen.frame.origin.y + 300, 400, 48);
		window2.active = YES;
		button2.iconRect = NSMakeRect(8, 6, 22, 22);
		applet2.items = @[
			@{@"role": @"spacer"},
			@{@"pids": @[@(getpid())]},
		];
		applet2.taskButtons = @[button2];
		view2.taskApplet = applet2;
		window2.view = view2;
		host.windows = @[window, window2];

		data = mak4_minimize_targets_query((__bridge void *)host, NULL);
		CHECK(data && CFDataGetLength(data) == 2 * sizeof(*target));
		CFRelease(data);

		query.psn[0] = psn.highLongOfPSN;
		query.psn[1] = psn.lowLongOfPSN;
		query.bounds = NSMakeRect(screen2.frame.origin.x + 100,
		    top - NSMaxY(screen2.frame) + 100, 300, 200);
		req = CFDataCreate(NULL, (const UInt8 *)&query, sizeof(query));
		CHECK(req);
		data = mak4_minimize_targets_query((__bridge void *)host, req);
		CHECK(data && CFDataGetLength(data) == sizeof(*target));
		target = (const void *)CFDataGetBytePtr(data);
		CHECK(target->icon.origin.x ==
		    screen2.frame.origin.x + 708);
		CFRelease(data);
		CFRelease(req);

		query.bounds = mainScreen.frame;
		query.bounds.origin.y = top - NSMaxY(mainScreen.frame);
		req = CFDataCreate(NULL, (const UInt8 *)&query, sizeof(query));
		CHECK(req);
		data = mak4_minimize_targets_query((__bridge void *)host, req);
		CHECK(data && CFDataGetLength(data) == sizeof(*target));
		target = (const void *)CFDataGetBytePtr(data);
		CHECK(target->icon.origin.x == 103);
		CFRelease(data);
		CFRelease(req);

		/* Unmatched PSN and malformed query return empty data */
		query.psn[0] ^= 1;
		req = CFDataCreate(NULL, (const UInt8 *)&query, sizeof(query));
		data = mak4_minimize_targets_query((__bridge void *)host, req);
		CHECK(data && !CFDataGetLength(data));
		CFRelease(data);
		CFRelease(req);
		req = CFDataCreate(NULL, (const UInt8 *)"bad", 3);
		data = mak4_minimize_targets_query((__bridge void *)host, req);
		CHECK(data && !CFDataGetLength(data));
		CFRelease(data);
		CFRelease(req);

		host.windows = @[window];
		unsigned layouts = applet.layouts;
		window.active = NO;
		data = mak4_minimize_targets((__bridge void *)host);
		CHECK(data && !CFDataGetLength(data) && applet.layouts == layouts);
		CFRelease(data);
		window.active = YES;
		button.iconRect = NSZeroRect;
		data = mak4_minimize_targets((__bridge void *)host);
		CHECK(data && !CFDataGetLength(data) && applet.layouts == layouts + 1);
		CFRelease(data);

		/* Unrevealed fullscreen top panel uses baseFrame and clamps inside screen */
		TargetBackground *bg = [TargetBackground new];
		bg.baseFrame = NSMakeRect(0, top - 56, 400, 56);
		[host setBackground:bg];
		window.visible = NO;
		window.frame = NSMakeRect(0, top - 8, 400, 56);
		button.iconRect = NSMakeRect(20, 17, 32, 32);
		data = mak4_minimize_targets_query((__bridge void *)host, NULL);
		CHECK(data && CFDataGetLength(data) == sizeof(*target));
		target = (const void *)CFDataGetBytePtr(data);
		CHECK(target->icon.origin.x == 20 &&
		    target->icon.origin.y >= target->screen.origin.y &&
		    CGRectGetMaxY(target->icon) <= CGRectGetMaxY(target->screen) &&
		    fabs(target->icon.origin.y - 7.0) < 0.01);
		CFRelease(data);

		/* Without baseFrame, an offscreen window icon clamps inside screen bounds */
		[host setBackground:nil];
		window.frame = NSMakeRect(-100, top + 20, 400, 56);
		data = mak4_minimize_targets_query((__bridge void *)host, NULL);
		CHECK(data && CFDataGetLength(data) == sizeof(*target));
		target = (const void *)CFDataGetBytePtr(data);
		CHECK(target->icon.origin.x >= target->screen.origin.x &&
		    target->icon.origin.y >= target->screen.origin.y &&
		    CGRectGetMaxY(target->icon) <= CGRectGetMaxY(target->screen));
		CFRelease(data);
	}
	puts("PASS: minimize target coordinates, query filtering, inactive windows and empty icons");
	return 0;
}
