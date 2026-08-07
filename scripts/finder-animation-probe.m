#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#include <stdio.h>
#include <unistd.h>

static void
pump(double seconds)
{
	NSDate *end = [NSDate dateWithTimeIntervalSinceNow:seconds];

	while (end.timeIntervalSinceNow > 0)
		[NSRunLoop.mainRunLoop runUntilDate:
		    [NSDate dateWithTimeIntervalSinceNow:0.01]];
}

int
main(void)
{
	@autoreleasepool {
		NSRunningApplication *front, *finder;
		NSString *path;
		AXUIElementRef app, window = NULL;
		CFArrayRef windows = NULL;
		CFTypeRef title = NULL, minimized = NULL, close = NULL;
		CFIndex i;
		int attempt, ok = 0;

		[NSApplication sharedApplication];
		front = NSWorkspace.sharedWorkspace.frontmostApplication;
		finder = [NSRunningApplication runningApplicationsWithBundleIdentifier:
		    @"com.apple.finder"].firstObject;
		if (!finder)
			return 2;
		path = [NSTemporaryDirectory() stringByAppendingPathComponent:
		    [NSString stringWithFormat:@"mak4-animation-%d", getpid()]];
		if (![NSFileManager.defaultManager createDirectoryAtPath:path
		    withIntermediateDirectories:NO attributes:nil error:nil])
			return 2;
		[NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:path]];
		app = AXUIElementCreateApplication(finder.processIdentifier);
		for (attempt = 0; attempt < 100 && !window; attempt++) {
			pump(0.05);
			if (AXUIElementCopyAttributeValue(app, kAXWindowsAttribute,
			    (CFTypeRef *)&windows) != kAXErrorSuccess)
				continue;
			for (i = 0; i < CFArrayGetCount(windows); i++) {
				AXUIElementRef candidate = (AXUIElementRef)CFArrayGetValueAtIndex(windows, i);
				if (AXUIElementCopyAttributeValue(candidate,
				    kAXTitleAttribute, &title) == kAXErrorSuccess) {
					if (CFEqual(title, (__bridge CFStringRef)path.lastPathComponent))
						window = (AXUIElementRef)CFRetain(candidate);
					CFRelease(title);
				}
			}
			CFRelease(windows);
		}
		if (window) {
			ok = AXUIElementSetAttributeValue(window, kAXMinimizedAttribute,
			    kCFBooleanTrue) == kAXErrorSuccess;
			pump(0.8);
			ok &= AXUIElementCopyAttributeValue(window, kAXMinimizedAttribute,
			    &minimized) == kAXErrorSuccess;
			ok &= minimized == kCFBooleanTrue;
			if (minimized)
				CFRelease(minimized);
			minimized = NULL;
			ok &= AXUIElementSetAttributeValue(window, kAXMinimizedAttribute,
			    kCFBooleanFalse) == kAXErrorSuccess;
			pump(0.8);
			ok &= AXUIElementCopyAttributeValue(window, kAXMinimizedAttribute,
			    &minimized) == kAXErrorSuccess;
			ok &= minimized == kCFBooleanFalse;
			if (minimized)
				CFRelease(minimized);
			if (AXUIElementCopyAttributeValue(window, kAXCloseButtonAttribute,
			    &close) == kAXErrorSuccess) {
				AXUIElementPerformAction((AXUIElementRef)close, kAXPressAction);
				CFRelease(close);
			}
			CFRelease(window);
		}
		CFRelease(app);
		[NSFileManager.defaultManager removeItemAtPath:path error:nil];
		[front activateWithOptions:0];
		printf("%s: disposable Finder window minimizes and restores\n",
		    ok ? "PASS" : "FAIL");
		return !ok;
	}
}
