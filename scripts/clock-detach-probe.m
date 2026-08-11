/*
 * Loaded into Control Centre: detaches the clock status item from its window
 * for 20 s: both native item fields cleared, the view taken out of the
 * window (a width change would otherwise resize the terminated window, whose
 * frame-change handler in Control Centre then locks focus on the view and
 * raises), the window closed and its backing terminated with the admitted
 * _termWindowIfOwner, and AppKit's automatic termination disabled meanwhile.
 * A forced frame change on the old window stands in for a width change. Then restores with a
 * fresh NSStatusBarWindow holding the same view and _wakeStatusItem, as the
 * status bar creates one. Reports to /private/tmp/mak4-clock-detach.txt where
 * the clock is before and after, and each exception.
 * Usage: mak4-inject CONTROLCENTRE_PID build/clock-detach-probe.dylib
 */
#import <AppKit/AppKit.h>
#include <CommonCrypto/CommonDigest.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <string.h>
#include <stdio.h>

static FILE *report;
static NSStatusItem *item;
static NSWindow *window;
static id registration;
static BOOL visible;
static Ivar windowfield, cgsfield;

static int
listed(long number)
{
	CFArrayRef list;
	CFIndex i;
	long value;
	int found = 0;

	list = CGWindowListCopyWindowInfo(kCGWindowListOptionAll,
	    kCGNullWindowID);
	for (i = 0; list && i < CFArrayGetCount(list); i++) {
		CFNumberRef n = CFDictionaryGetValue(
		    CFArrayGetValueAtIndex(list, i), kCGWindowNumber);
		if (n && CFNumberGetValue(n, kCFNumberLongType, &value) &&
		    value == number)
			found = 1;
	}
	if (list)
		CFRelease(list);
	return found;
}

/* Whether NAME's code on the window's class hashes to EXPECTED (SIZE bytes). */
static int
admitted(const char *name, size_t size, const char *expected)
{
	unsigned char digest[CC_SHA256_DIGEST_LENGTH];
	char text[sizeof(digest) * 2 + 1];
	Method method;
	const void *code;
	size_t i;

	method = class_getInstanceMethod(object_getClass(window),
	    sel_registerName(name));
	if (!method || strcmp(method_getTypeEncoding(method), "v16@0:8"))
		return 0;
	code = ptrauth_strip((void *)method_getImplementation(method),
	    ptrauth_key_function_pointer);
	CC_SHA256(code, (CC_LONG)size, digest);
	for (i = 0; i < sizeof(digest); i++)
		snprintf(text + 2 * i, 3, "%02x", digest[i]);
	return !strcmp(text, expected);
}

static void
say(NSString *text)
{
	fprintf(report, "%.1f %s\n", NSProcessInfo.processInfo.systemUptime,
	    text.UTF8String);
	fflush(report);
}

static void
uncaught(NSException *exception)
{
	say([NSString stringWithFormat:@"EXCEPTION %@: %@", exception.name,
	    exception.reason]);
}

static NSString *
place(NSWindow *w)
{
	return [NSString stringWithFormat:@"window %ld listed=%d frame=%@ "
	    "visible=%d", (long)w.windowNumber, listed(w.windowNumber),
	    NSStringFromRect(w.frame), w.visible];
}

static NSView *view;

static void
restore(long number)
{
	NSWindow *fresh;

	@try {
		fresh = [[NSClassFromString(@"NSStatusBarWindow") alloc]
		    performSelector:sel_registerName("initForStatusItem:")
		    withObject:item];
		object_setIvarWithStrongDefault(item, windowfield, fresh);
		[fresh performSelector:sel_registerName("setStatusBarView:") withObject:view];
		[item performSelector:sel_registerName("_wakeStatusItem")];
		[NSProcessInfo.processInfo
		    enableAutomaticTermination:@"mak4 clock probe"];
		say([NSString stringWithFormat:@"restored fresh: %@ viewWindow=%d "
		    "registration=%d old=%ld", place(fresh), view.window == fresh,
		    object_getIvar(item, cgsfield) != nil, number]);
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC),
		    dispatch_get_main_queue(), ^{
			say([NSString stringWithFormat:@"3 s later: %@",
			    place(fresh)]);
			say(@"DONE");
			fclose(report);
		});
	} @catch (NSException *exception) {
		uncaught(exception);
		say(@"DONE");
		fclose(report);
	}
}

static void
detach(void)
{
	long number;

	for (NSWindow *w in NSApp.windows) {
		if (![w isKindOfClass:objc_getClass("NSStatusBarWindow")] ||
		    ![w respondsToSelector:@selector(statusItem)])
			continue;
		NSStatusItem *s = [w performSelector:@selector(statusItem)];
		if ([s.autosaveName isEqual:@"Clock"]) {
			item = s;
			window = w;
		}
	}
	if (!item) {
		say(@"FAIL: no Clock status item");
		fclose(report);
		return;
	}
	windowfield = class_getInstanceVariable(NSStatusItem.class, "_fWindow");
	cgsfield = class_getInstanceVariable(NSStatusItem.class, "_cgsItem");
	if (!windowfield || !cgsfield || object_getIvar(item, windowfield) !=
	    window) {
		say(@"FAIL: unexpected NSStatusItem fields");
		fclose(report);
		return;
	}
	registration = object_getIvar(item, cgsfield);
	number = window.windowNumber;
	visible = window.visible;
	say([NSString stringWithFormat:@"clock %@ %@", item.className,
	    place(window)]);
	[NSProcessInfo.processInfo disableAutomaticTermination:@"mak4 clock probe"];
	@try {
		window.releasedWhenClosed = NO;
		object_setIvarWithStrongDefault(item, windowfield, nil);
		object_setIvarWithStrongDefault(item, cgsfield, nil);
		view = item.view;
		[window performSelector:sel_registerName("setStatusBarView:")
		    withObject:nil];
		[window close];
		if (!window.visible && admitted("_termWindowIfOwner", 0x10c,
		    "013562d2e3c61db3f58413a03c52f60b3"
		    "d71bd5057fe93a78fb00ed74a192b22"))
			[window performSelector:sel_registerName(
			    "_termWindowIfOwner")];
		else
			say(@"FAIL: backing not terminated");
	} @catch (NSException *exception) {
		uncaught(exception);
	}
	say([NSString stringWithFormat:@"detached: listed=%d windowNumber=%ld "
	    "viewWindow=%@", listed(number), (long)window.windowNumber,
	    item.view.window]);
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC),
	    dispatch_get_main_queue(), ^{
		@try {
			NSRect frame = window.frame;
			frame.size.width += 20;
			[window setFrame:frame display:NO];
			say(@"forced a frame change on the old window");
		} @catch (NSException *exception) {
			uncaught(exception);
		}
	});
	for (int t = 10; t <= 20; t += 10)
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW,
		    (int64_t)t * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
			say([NSString stringWithFormat:@"t+%d listed=%d "
			    "viewWindow=%@ itemWindow=%@", t, listed(number),
			    item.view.window, object_getIvar(item,
			    windowfield)]);
			if (t == 20)
				restore(number);
		});
}

__attribute__((constructor)) static void
start(void)
{
	report = fopen("/private/tmp/mak4-clock-detach.txt", "w");
	if (!report)
		return;
	NSSetUncaughtExceptionHandler(uncaught);
	dispatch_async(dispatch_get_main_queue(), ^{ detach(); });
}
