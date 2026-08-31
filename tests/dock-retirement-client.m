#import <AppKit/AppKit.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static NSWindow *window;
static FILE *report;

static int
onscreen(void)
{
	CFArrayRef list;
	CFDictionaryRef row;
	CFBooleanRef value;
	int result = 0;

	list = CGWindowListCopyWindowInfo(kCGWindowListOptionIncludingWindow,
	    (CGWindowID)window.windowNumber);
	if (list && CFArrayGetCount(list)) {
		row = CFArrayGetValueAtIndex(list, 0);
		value = CFDictionaryGetValue(row, kCGWindowIsOnscreen);
		result = value && CFBooleanGetValue(value);
	}
	if (list)
		CFRelease(list);
	return result;
}

@interface RetirementFixture : NSObject
- (void)minimize:(NSTimer *)timer;
- (void)restore:(NSTimer *)timer;
- (void)stop:(NSTimer *)timer;
- (void)check:(NSTimer *)timer;
- (void)enter:(NSTimer *)timer;
- (void)leave:(NSTimer *)timer;
- (void)settle:(NSTimer *)timer;
@end

@implementation RetirementFixture
- (void)minimize:(NSTimer *)timer
{
	(void)timer;
	fprintf(report, "started_onscreen=%d\n", onscreen());
	fprintf(report, "started_active=%d\n", NSApp.active);
	fprintf(report, "started_hidden=%d\n", NSApp.hidden);
	[window miniaturize:nil];
	fprintf(report, "minimize_requested=1\n");
	fflush(report);
}
- (void)restore:(NSTimer *)timer
{
	(void)timer;
	fprintf(report, "minimized=%d\n", window.miniaturized);
	fprintf(report, "minimized_onscreen=%d\n", onscreen());
	[window deminiaturize:nil];
	fflush(report);
}
- (void)check:(NSTimer *)timer
{
	(void)timer;
	fprintf(report, "restored=%d\n", !window.miniaturized);
	fprintf(report, "restored_onscreen=%d\n", onscreen());
	fprintf(report, "restored_buttons=%d\n",
	    ![window standardWindowButton:NSWindowMiniaturizeButton]
	    .hiddenOrHasHiddenAncestor);
	fflush(report);
}
- (void)enter:(NSTimer *)timer
{
	(void)timer;
	[window toggleFullScreen:nil];
}
- (void)leave:(NSTimer *)timer
{
	(void)timer;
	fprintf(report, "fullscreen=%d\n",
	    (window.styleMask & NSWindowStyleMaskFullScreen) != 0);
	[window toggleFullScreen:nil];
	fflush(report);
}
- (void)settle:(NSTimer *)timer
{
	(void)timer;
	fprintf(report, "windowed=%d\n",
	    !(window.styleMask & NSWindowStyleMaskFullScreen));
	fflush(report);
}
- (void)stop:(NSTimer *)timer
{
	(void)timer;
	[window close];
	[NSApp stop:nil];
	[NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined
	    location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:0
	    context:nil subtype:0 data1:0 data2:0] atStart:NO];
}
@end

int
main(int argc, char **argv)
{
	@autoreleasepool {
		RetirementFixture *fixture;
		NSRunningApplication *foreground;
		int minimizeonly;

		if (argc == 2 && !strcmp(argv[1], "--foreground")) {
			printf("%d\n", NSWorkspace.sharedWorkspace
			    .frontmostApplication.processIdentifier);
			return 0;
		}
		minimizeonly = (argc == 3 || argc == 4) &&
		    !strcmp(argv[2], "--minimize-only");
		if ((argc != 2 && !minimizeonly) ||
		    !(report = fopen(argv[1], "w")))
			return 2;
		[NSApplication sharedApplication];
		foreground = NSWorkspace.sharedWorkspace.frontmostApplication;
		if (argc == 4)
			foreground = [NSRunningApplication
			    runningApplicationWithProcessIdentifier:atoi(argv[3])];
		[NSApp setActivationPolicy:minimizeonly ?
		    NSApplicationActivationPolicyAccessory :
		    NSApplicationActivationPolicyRegular];
		[NSApp finishLaunching];
		window = [[NSWindow alloc] initWithContentRect:NSMakeRect(80, 80,
		    240, 100) styleMask:NSWindowStyleMaskTitled |
		    NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
		    backing:NSBackingStoreBuffered defer:NO];
		window.collectionBehavior = minimizeonly ?
		    NSWindowCollectionBehaviorCanJoinAllSpaces |
		    NSWindowCollectionBehaviorFullScreenAuxiliary :
		    NSWindowCollectionBehaviorFullScreenPrimary;
		window.releasedWhenClosed = NO;
		window.title = @"Dock retirement fixture";
		[window makeKeyAndOrderFront:nil];
		[NSApp activate];
		NSApp.dockTile.badgeLabel = @"probe";
		fixture = [RetirementFixture new];
		[NSTimer scheduledTimerWithTimeInterval:1 target:fixture
		    selector:@selector(minimize:) userInfo:nil repeats:NO];
		[NSTimer scheduledTimerWithTimeInterval:2 target:fixture
		    selector:@selector(restore:) userInfo:nil repeats:NO];
		[NSTimer scheduledTimerWithTimeInterval:3 target:fixture
		    selector:@selector(check:) userInfo:nil repeats:NO];
		if (!minimizeonly) {
			[NSTimer scheduledTimerWithTimeInterval:4 target:fixture
			    selector:@selector(enter:) userInfo:nil repeats:NO];
			[NSTimer scheduledTimerWithTimeInterval:6 target:fixture
			    selector:@selector(leave:) userInfo:nil repeats:NO];
			[NSTimer scheduledTimerWithTimeInterval:8 target:fixture
			    selector:@selector(settle:) userInfo:nil repeats:NO];
		}
		[NSTimer scheduledTimerWithTimeInterval:minimizeonly ? 4 : 14
		    target:fixture
		    selector:@selector(stop:) userInfo:nil repeats:NO];
		fprintf(report, "pid=%d\n", getpid());
		fflush(report);
		[NSApp run];
		[foreground activateWithOptions:0];
		NSApp.dockTile.badgeLabel = nil;
		fclose(report);
	}
	return 0;
}
