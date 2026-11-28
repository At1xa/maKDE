#import <AppKit/AppKit.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static NSWindow *window;
static FILE *report;

static int onscreen(void) {
	CFArrayRef list = CGWindowListCopyWindowInfo(kCGWindowListOptionIncludingWindow, (CGWindowID)window.windowNumber);
	int result = 0;
	if (list && CFArrayGetCount(list)) {
		CFBooleanRef v = CFDictionaryGetValue(CFArrayGetValueAtIndex(list, 0), kCGWindowIsOnscreen);
		result = v && CFBooleanGetValue(v);
	}
	if (list) CFRelease(list);
	return result;
}

static void at(double sec, void (^fn)(void)) {
	[NSTimer scheduledTimerWithTimeInterval:sec repeats:NO block:^(NSTimer *t) { (void)t; fn(); fflush(report); }];
}

int main(int argc, char **argv) {
	@autoreleasepool {
		NSRunningApplication *foreground;
		int minimizeonly;

		if (argc == 2 && !strcmp(argv[1], "--foreground")) {
			printf("%d\n", NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier);
			return 0;
		}
		minimizeonly = (argc == 3 || argc == 4) && !strcmp(argv[2], "--minimize-only");
		if ((argc != 2 && !minimizeonly) || !(report = fopen(argv[1], "w"))) return 2;
		[NSApplication sharedApplication];
		foreground = argc == 4
		    ? [NSRunningApplication runningApplicationWithProcessIdentifier:atoi(argv[3])]
		    : NSWorkspace.sharedWorkspace.frontmostApplication;
		[NSApp setActivationPolicy:minimizeonly ? NSApplicationActivationPolicyAccessory : NSApplicationActivationPolicyRegular];
		[NSApp finishLaunching];
		window = [[NSWindow alloc] initWithContentRect:NSMakeRect(80, 80, 240, 100)
		    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
		    backing:NSBackingStoreBuffered defer:NO];
		window.collectionBehavior = minimizeonly
		    ? NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary
		    : NSWindowCollectionBehaviorFullScreenPrimary;
		window.releasedWhenClosed = NO;
		window.title = @"Dock retirement fixture";
		[window makeKeyAndOrderFront:nil];
		[NSApp activate];
		NSApp.dockTile.badgeLabel = @"probe";
		at(1, ^{
			fprintf(report, "started_onscreen=%d\nstarted_active=%d\nstarted_hidden=%d\n", onscreen(), NSApp.active, NSApp.hidden);
			[window miniaturize:nil];
			fprintf(report, "minimize_requested=1\n");
		});
		at(2, ^{ fprintf(report, "minimized=%d\nminimized_onscreen=%d\n", window.miniaturized, onscreen()); [window deminiaturize:nil]; });
		at(3, ^{
			fprintf(report, "restored=%d\nrestored_onscreen=%d\nrestored_buttons=%d\n", !window.miniaturized, onscreen(),
			    ![window standardWindowButton:NSWindowMiniaturizeButton].hiddenOrHasHiddenAncestor);
		});
		if (!minimizeonly) {
			at(4, ^{ [window toggleFullScreen:nil]; });
			at(6, ^{ fprintf(report, "fullscreen=%d\n", (window.styleMask & NSWindowStyleMaskFullScreen) != 0); [window toggleFullScreen:nil]; });
			at(8, ^{ fprintf(report, "windowed=%d\n", !(window.styleMask & NSWindowStyleMaskFullScreen)); });
		}
		at(minimizeonly ? 4 : 14, ^{
			[window close]; [NSApp stop:nil];
			[NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint
			    modifierFlags:0 timestamp:0 windowNumber:0 context:nil subtype:0 data1:0 data2:0] atStart:NO];
		});
		fprintf(report, "pid=%d\n", getpid()); fflush(report);
		[NSApp run];
		[foreground activateWithOptions:0];
		NSApp.dockTile.badgeLabel = nil;
		fclose(report);
	}
	return 0;
}
