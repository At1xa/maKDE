/*
 * Records how AppKit removes a popup menu's window when its tracking is
 * cancelled and the next popup opens, as the Global Menu switches titles,
 * and checks holding the old window's close until the next popup is on
 * screen. Every close of a popup-level window is logged with its class and
 * identity, so reuse shows, and each pass of the second popup's tracking
 * loop logs which popup windows are visible. An accessory process; it never
 * activates. Usage: menu-window-probe REPORT [hold [still|orderout|alpha|flush|show]]
 */
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>

static FILE *report;
static double started;
static IMP closewindow, setvisible;
static NSHashTable *held;
static int holding, passes;
static const char *variant = "";

static double
now(void)
{
	return (NSProcessInfo.processInfo.systemUptime - started) * 1000;
}

static void
traced_close(NSWindow *self, SEL selector)
{
	if (self.level >= NSPopUpMenuWindowLevel) {
		fprintf(report, "%7.1f ms close %s %p wid=%ld%s\n", now(),
		    object_getClassName(self), (__bridge void *)self,
		    (long)self.windowNumber,
		    holding && held ? " (held)" : "");
		fflush(report);
		if (holding && held) {
			[held addObject:self];
			return;
		}
	}
	((void (*)(id, SEL))closewindow)(self, selector);
}

static void release(void);
static void watch(CGWindowID wid, double from, int appear);

static void
traced_setvisible(NSWindow *self, SEL selector, BOOL visible)
{
	((void (*)(id, SEL, BOOL))setvisible)(self, selector, visible);
	if (!visible || !self.windowNumber)
		return;
	fprintf(report, "%7.1f ms _setVisible:YES %p wid=%ld\n", now(),
	    (__bridge void *)self, (long)self.windowNumber);
	watch((CGWindowID)self.windowNumber, now(), 1);
	if (!strcmp(variant, "show") && held.count && ![held containsObject:self])
		release();
}

/* Whether WindowServer has window WID on screen. */
static int
onscreen(CGWindowID wid)
{
	const void *ids[1] = {(const void *)(uintptr_t)wid};
	CFArrayRef list = CFArrayCreate(NULL, ids, 1, NULL);
	CFArrayRef described = CGWindowListCreateDescriptionFromArray(list);
	CFBooleanRef on = NULL;
	int result = 0;

	if (described && CFArrayGetCount(described))
		on = CFDictionaryGetValue(CFArrayGetValueAtIndex(described, 0),
		    kCGWindowIsOnscreen);
	result = on && CFBooleanGetValue(on);
	if (described)
		CFRelease(described);
	CFRelease(list);
	return result;
}

static void
watch(CGWindowID wid, double from, int appear)
{
	CFRunLoopTimerRef timer;

	timer = CFRunLoopTimerCreateWithHandler(NULL,
	    CFAbsoluteTimeGetCurrent() + 0.0005, 0.0005, 0, 0,
	    ^(CFRunLoopTimerRef t) {
		if (onscreen(wid) != appear && now() - from < 200)
			return;
		fprintf(report, "%7.1f ms wid=%u %s screen after %.1f ms\n",
		    now(), wid, appear ? "on" : "off", now() - from);
		fflush(report);
		CFRunLoopTimerInvalidate(t);
	});
	CFRunLoopAddTimer(CFRunLoopGetMain(), timer, kCFRunLoopCommonModes);
	CFRelease(timer);
}

static void
release(void)
{
	CGWindowID wid;
	double from;

	for (NSWindow *window in held.allObjects) {
		wid = (CGWindowID)window.windowNumber;
		from = now();
		fprintf(report, "%7.1f ms release %p\n", from,
		    (__bridge void *)window);
		if (!strcmp(variant, "still"))
			window.animationBehavior = NSWindowAnimationBehaviorNone;
		if (!strcmp(variant, "orderout"))
			[window orderOut:nil];
		if (!strcmp(variant, "alpha"))
			window.alphaValue = 0;
		((void (*)(id, SEL))closewindow)(window, @selector(close));
		if (!strcmp(variant, "flush"))
			[CATransaction flush];
		/* The order-out commits when the run loop turns: poll from it. */
		watch(wid, from, 0);
	}
	held = nil;
}

static void
visible(const char *when)
{
	fprintf(report, "%7.1f ms %s:", now(), when);
	for (NSWindow *window in NSApp.windows)
		if (window.level >= NSPopUpMenuWindowLevel && window.visible)
			fprintf(report, " %p", (__bridge void *)window);
	fputc('\n', report);
	fflush(report);
}

static NSMenu *
menu(NSString *title)
{
	NSMenu *m = [[NSMenu alloc] initWithTitle:title];
	int i;

	for (i = 0; i < 5; i++)
		[m addItemWithTitle:[NSString stringWithFormat:@"%@ %d", title, i]
		    action:nil keyEquivalent:@""];
	return m;
}

/* A timer that fires during menu tracking, unlike the main queue. */
static void
after(double delay, void (^block)(void))
{
	CFRunLoopTimerRef timer;

	timer = CFRunLoopTimerCreateWithHandler(NULL,
	    CFAbsoluteTimeGetCurrent() + delay, 0, 0, 0,
	    ^(CFRunLoopTimerRef t) { (void)t; block(); });
	CFRunLoopAddTimer(CFRunLoopGetMain(), timer, kCFRunLoopCommonModes);
	CFRelease(timer);
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		NSMenu *first, *second;
		CFRunLoopObserverRef observer;
		Method m;

		if (argc < 2 || !(report = fopen(argv[1], "w")))
			return 2;
		holding = argc > 2 && !strcmp(argv[2], "hold");
		if (argc > 3)
			variant = argv[3];
		started = NSProcessInfo.processInfo.systemUptime;
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
		m = class_getInstanceMethod(NSWindow.class, @selector(close));
		closewindow = method_setImplementation(m, (IMP)traced_close);
		m = class_getInstanceMethod(objc_getClass("NSPopupMenuWindow"),
		    sel_registerName("_setVisible:"));
		setvisible = method_setImplementation(m,
		    (IMP)traced_setvisible);
		first = menu(@"First");
		second = menu(@"Second");
		/* Never leave a menu up: stop everything after two seconds. */
		after(2.0, ^{
			[first cancelTrackingWithoutAnimation];
			[second cancelTrackingWithoutAnimation];
			release();
		});
		observer = CFRunLoopObserverCreateWithHandler(NULL,
		    kCFRunLoopBeforeWaiting, true, 2000001,
		    ^(CFRunLoopObserverRef o, CFRunLoopActivity a) {
			(void)o, (void)a;
			if (passes > 0 && passes < 4) {
				visible("second pass");
				if (++passes == 2 && held)
					release();
			}
		});
		CFRunLoopAddObserver(CFRunLoopGetMain(), observer,
		    kCFRunLoopCommonModes);
		dispatch_async(dispatch_get_main_queue(), ^{
			after(0.3, ^{
				fprintf(report, "%7.1f ms cancel First\n", now());
				if (holding)
					held = [NSHashTable weakObjectsHashTable];
				[first cancelTracking];
			});
			[first popUpMenuPositioningItem:nil
			    atLocation:NSMakePoint(10, 200) inView:nil];
			visible("First returned");
			after(0.3, ^{
				fprintf(report, "%7.1f ms cancel Second\n", now());
				[second cancelTracking];
			});
			passes = 1;
			[second popUpMenuPositioningItem:nil
			    atLocation:NSMakePoint(60, 200) inView:nil];
			passes = 4;
			release();
			visible("Second returned");
			[NSApp stop:nil];
			[NSApp postEvent:[NSEvent otherEventWithType:
			    NSEventTypeApplicationDefined location:NSZeroPoint
			    modifierFlags:0 timestamp:0 windowNumber:0 context:nil
			    subtype:0 data1:0 data2:0] atStart:NO];
		});
		[NSApp run];
		CFRunLoopObserverInvalidate(observer);
		CFRelease(observer);
		fclose(report);
	}
	return 0;
}
