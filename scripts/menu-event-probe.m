/*
 * Verify typed native menu-event hooks in a disposable process, without
 * polling.
 */
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <stdio.h>
#include <string.h>

struct hook_entry {
	SEL selector;
	Method method;
	IMP original;
	unsigned count;
};

static struct hook_entry hooks[4];
static size_t hook_count;

static struct hook_entry *
find_hook(SEL selector)
{
	size_t i;

	for (i = 0; i < hook_count; i++)
		if (sel_isEqual(hooks[i].selector, selector))
			return &hooks[i];
	return NULL;
}

static BOOL
eventHook(id owner, SEL selector, NSEvent *event)
{
	struct hook_entry *hook = find_hook(selector);

	++hook->count;
	return ((BOOL (*)(id, SEL, NSEvent *))hook->original)(owner, selector,
	    event);
}

static BOOL
arrowHook(id owner, SEL selector)
{
	struct hook_entry *hook = find_hook(selector);

	++hook->count;
	return ((BOOL (*)(id, SEL))hook->original)(owner, selector);
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		static const char *const names[] = {
			"_mouseMovedDraggedEventHandler:",
			"_keyDownEventHandler:",
			"_arrowLeftKeyEventHandler",
			"_arrowRightKeyEventHandler"
		};
		Class type;
		size_t i;
		NSMenu *menu;
		NSMenuItem *item;
		NSMutableDictionary *report;
		NSData *data;
		struct hook_entry *keyHook, *mouseHook;

		if (argc != 2) {
			fputs("usage: menu-event-probe OUTPUT.json\n", stderr);
			return 2;
		}
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:
		    NSApplicationActivationPolicyProhibited];
		type = objc_getClass("NSMenuTrackingSession");
		if (!type) {
			fputs("No native menu tracking class\n", stderr);
			return 1;
		}
		for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
			const char *name = names[i];
			SEL selector = sel_registerName(name);
			Method method = class_getInstanceMethod(type, selector);
			const char *encoding;

			if (!method) {
				fprintf(stderr, "Missing %s\n", name);
				return 1;
			}
			encoding = method_getTypeEncoding(method);
			if (encoding[0] != 'B' ||
			    method_getNumberOfArguments(method) !=
			    (strchr(name, ':') ? 3u : 2u)) {
				fprintf(stderr, "Unexpected ABI %s %s\n", name,
				    encoding);
				return 1;
			}
			hooks[hook_count].selector = selector;
			hooks[hook_count].method = method;
			hooks[hook_count].original =
			    method_getImplementation(method);
			hooks[hook_count].count = 0;
			hook_count++;
			method_setImplementation(method,
			    strchr(name, ':') ? (IMP)eventHook : (IMP)arrowHook);
		}
		menu = [NSMenu new];
		item = [menu addItemWithTitle:@"Event routing probe"
		    action:nil keyEquivalent:@""];
		item.submenu = [NSMenu new];
		[item.submenu addItemWithTitle:@"Nested item" action:nil
		    keyEquivalent:@""];
		report = [NSMutableDictionary new];
		@try {
			NSTimer *key = [NSTimer timerWithTimeInterval:0.05
			    repeats:NO block:^(NSTimer *ignored) {
				NSEvent *event;

				(void)ignored;
				event = [NSEvent
				    keyEventWithType:NSEventTypeKeyDown
				    location:NSZeroPoint modifierFlags:0
				    timestamp:NSProcessInfo.processInfo
				    .systemUptime windowNumber:0 context:nil
				    characters:@"\uf703"
				    charactersIgnoringModifiers:@"\uf703"
				    isARepeat:NO keyCode:124];
				[NSApp postEvent:event atStart:NO];
			}];
			NSTimer *mouse = [NSTimer timerWithTimeInterval:0.10
			    repeats:NO block:^(NSTimer *ignored) {
				NSEvent *event;

				(void)ignored;
				event = [NSEvent
				    mouseEventWithType:NSEventTypeMouseMoved
				    location:NSMakePoint(400, 400)
				    modifierFlags:0
				    timestamp:NSProcessInfo.processInfo
				    .systemUptime windowNumber:0 context:nil
				    eventNumber:1 clickCount:0 pressure:0];
				[NSApp postEvent:event atStart:NO];
			}];
			NSTimer *cancel = [NSTimer timerWithTimeInterval:0.20
			    repeats:NO block:^(NSTimer *ignored) {
				(void)ignored;
				[menu cancelTrackingWithoutAnimation];
			}];
			NSTimer *timer;

			for (timer in @[key, mouse, cancel])
				[NSRunLoop.mainRunLoop addTimer:timer
				    forMode:NSRunLoopCommonModes];
			[menu popUpMenuPositioningItem:nil
			    atLocation:NSMakePoint(300, 300) inView:nil];
			for (timer in @[key, mouse, cancel])
				[timer invalidate];
		} @catch (NSException *error) {
			report[@"exception"] = error.reason ?: error.name;
		} @finally {
			for (i = 0; i < hook_count; i++) {
				report[NSStringFromSelector(
				    hooks[i].selector)] = @(hooks[i].count);
				method_setImplementation(hooks[i].method,
				    hooks[i].original);
			}
		}
		data = [NSJSONSerialization dataWithJSONObject:report
		    options:NSJSONWritingPrettyPrinted |
		    NSJSONWritingSortedKeys error:nil];
		if (![data writeToFile:[NSString stringWithUTF8String:argv[1]]
		    atomically:YES])
			return 1;
		keyHook = find_hook(sel_registerName("_keyDownEventHandler:"));
		mouseHook = find_hook(
		    sel_registerName("_mouseMovedDraggedEventHandler:"));
		printf("Menu event probe: key=%u mouse=%u; original methods "
		    "restored.\n", keyHook->count, mouseHook->count);
		return report[@"exception"] ? 1 : 0;
	}
}
