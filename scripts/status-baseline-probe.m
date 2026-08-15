#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <ptrauth.h>

static void
require(BOOL value, NSString *message)
{
	if (!value)
		@throw [NSException exceptionWithName:@"StatusBaseline"
		    reason:message userInfo:nil];
}

static void
settle(void)
{
	[NSRunLoop.mainRunLoop runUntilDate:
	    [NSDate dateWithTimeIntervalSinceNow:0.2]];
}

static void
checkAppKit(void)
{
	Method method;
	const void *address;
	Dl_info info;
	const struct mach_header_64 *header;
	const struct load_command *command;
	const struct uuid_command *uuid = NULL;
	const unsigned char expected[] = {
		0x61, 0xf7, 0x10, 0xbe, 0x91, 0x32, 0x3c, 0xc2,
		0x88, 0x3d, 0x06, 0x63, 0x65, 0xfb, 0xa1, 0xad
	};
	const uint32_t words[] = {0xf9401000, 0xd65f03c0};
	uint32_t i;

	method = class_getInstanceMethod(NSStatusItem.class,
	    sel_registerName("_window"));
	require(method && !strcmp(method_getTypeEncoding(method), "@16@0:8"),
	    @"unsupported status window method encoding");
	address = ptrauth_strip((void *)method_getImplementation(method),
	    ptrauth_key_function_pointer);
	require(dladdr(address, &info) != 0, @"cannot locate AppKit image");
	header = info.dli_fbase;
	require(header && header->magic == MH_MAGIC_64, @"unsupported AppKit image");
	command = (const struct load_command *)(header + 1);
	for (i = 0; i < header->ncmds; i++) {
		if (command->cmd == LC_UUID)
			uuid = (const struct uuid_command *)command;
		command = (const struct load_command *)
		    ((const char *)command + command->cmdsize);
	}
	require(uuid && !memcmp(uuid->uuid, expected, sizeof(expected)),
	    @"AppKit UUID differs from recovered build");
	require(!memcmp(address, words, sizeof(words)),
	    @"status window instructions differ from recovered contract");
}

static NSDictionary *
windowState(NSWindow *window)
{
	if (!window)
		return @{@"present": @NO};
	return @{@"class": NSStringFromClass(window.class),
	    @"number": @(window.windowNumber),
	    @"frame": NSStringFromRect(window.frame),
	    @"visible": @(window.visible)};
}

static id
itemWindow(NSStatusItem *item)
{
	Ivar field;

	field = class_getInstanceVariable(NSStatusItem.class, "_fWindow");
	require(field && ivar_getOffset(field) == 0x20,
	    @"status window ivar differs from recovered contract");
	return object_getIvar(item, field);
}

@interface StatusBaseline : NSObject <NSMenuDelegate, NSPopoverDelegate>
@property NSUInteger actions;
@property BOOL menuOpened;
@property BOOL menuClosed;
@property BOOL popoverOpened;
@property BOOL popoverClosed;
@property NSMutableDictionary *report;
@end

@implementation StatusBaseline
- (void)press:(id)sender
{
	(void)sender;
	self.actions++;
}
- (void)menuWillOpen:(NSMenu *)menu
{
	self.menuOpened = YES;
	(void)menu;
}
- (void)menuDidClose:(NSMenu *)menu
{
	self.menuClosed = YES;
	(void)menu;
}
- (void)popoverDidShow:(NSNotification *)note
{
	NSPopover *popover;

	popover = note.object;
	self.popoverOpened = YES;
	self.report[@"popoverWindow"] = windowState(popover.contentViewController.view.window);
}
- (void)popoverDidClose:(NSNotification *)note
{
	(void)note;
	self.popoverClosed = YES;
}
@end

int
main(int argc, char **argv)
{
	@autoreleasepool {
		NSStatusItem *item = nil;
		NSPopover *popover = nil;
		NSMenu *menu = nil;
		NSTimer *timer = nil;
		NSWindow *window;
		NSStatusBarButton *button;
		StatusBaseline *target = [StatusBaseline new];
		NSData *data;
		NSError *error = nil;
		int result = 1;

		if (argc != 2) {
			fputs("usage: status-baseline-probe OUTPUT.json\n", stderr);
			return 2;
		}
		target.report = [NSMutableDictionary new];
		@try {
			require(getenv("MAK4_PANEL_CHANNEL") && *getenv("MAK4_PANEL_CHANNEL"),
			    @"launch with MAK4_PANEL_CHANNEL=status-baseline to isolate the owner");
			checkAppKit();
			[NSApplication sharedApplication];
			[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
			[NSApp finishLaunching];
			target.report[@"appKitUUID"] = @"61f710be91323cc2883d066365fba1ad";
			item = [NSStatusBar.systemStatusBar statusItemWithLength:48];
			window = itemWindow(item);
			require(window != nil, @"creation did not allocate native window");
			target.report[@"beforeButton"] = windowState(window);
			button = item.button;
			require(button.window == window && item.button == button,
			    @"button does not retain native window and identity");
			button.title = @"MAK4";
			button.target = target;
			button.action = @selector(press:);
			settle();
			target.report[@"afterSettle"] = windowState(button.window);
			target.report[@"button"] = @{
			    @"class": NSStringFromClass(button.class),
			    @"frame": NSStringFromRect(button.frame),
			    @"screenRect": NSStringFromRect([window convertRectToScreen:
			    [button convertRect:button.bounds toView:nil]]),
			    @"window": windowState(window)};
			require(NSHeight(window.frame) > 0 && NSWidth(window.frame) > 0,
			    @"native status window has no area; restore native bar before baseline");
			[button performClick:nil];
			target.report[@"afterAction"] = windowState(button.window);
			require(target.actions == 1, @"native target/action failed");
			menu = [NSMenu new];
			menu.delegate = target;
			[menu addItemWithTitle:@"Baseline fixture" action:nil keyEquivalent:@""];
			item.menu = menu;
			timer = [NSTimer timerWithTimeInterval:0.3 repeats:NO
			    block:^(NSTimer *unused) {
				(void)unused;
				[menu cancelTrackingWithoutAnimation];
			    }];
			[NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
			[button performClick:nil];
			[timer invalidate];
			target.report[@"afterMenu"] = windowState(button.window);
			require(target.menuOpened && target.menuClosed,
			    @"native menu did not open and close");
			item.menu = nil;
			popover = [NSPopover new];
			popover.animates = NO;
			popover.delegate = target;
			popover.contentViewController = [NSViewController new];
			popover.contentViewController.view = [[NSView alloc]
			    initWithFrame:NSMakeRect(0, 0, 160, 60)];
			[popover showRelativeToRect:button.bounds ofView:button
			    preferredEdge:NSRectEdgeMinY];
			settle();
			require(popover.shown && target.popoverOpened,
			    @"native popover did not show");
			[popover close];
			settle();
			require(target.popoverClosed && !popover.shown,
			    @"native popover did not close");
			target.report[@"afterPopover"] = windowState(button.window);
			target.report[@"itemWindowAfterPopover"] = windowState(itemWindow(item));
			target.report[@"itemWindowPreserved"] = @(itemWindow(item) == window);
			target.report[@"buttonWindowPreserved"] = @(button.window == window);
			require(itemWindow(item) == window && button.window == window,
			    @"native status window changed across menu/popover");
			target.report[@"nativeWindowPreserved"] = @YES;
			result = 0;
		} @catch (NSException *exception) {
			target.report[@"error"] = exception.reason ?: exception.name;
			fprintf(stderr, "%s: %s\n", exception.name.UTF8String,
			    exception.reason.UTF8String);
		} @finally {
			[timer invalidate];
			[menu cancelTrackingWithoutAnimation];
			[popover close];
			if (item)
				[NSStatusBar.systemStatusBar removeStatusItem:item];
		}
		target.report[@"actions"] = @(target.actions);
		target.report[@"menuOpened"] = @(target.menuOpened);
		target.report[@"menuClosed"] = @(target.menuClosed);
		target.report[@"popoverOpened"] = @(target.popoverOpened);
		target.report[@"popoverClosed"] = @(target.popoverClosed);
		target.report[@"passed"] = @(result == 0);
		data = [NSJSONSerialization dataWithJSONObject:target.report
		    options:NSJSONWritingPrettyPrinted | NSJSONWritingSortedKeys
		    error:&error];
		if (!data || ![data writeToFile:[NSString stringWithUTF8String:argv[1]]
		    options:NSDataWritingAtomic error:&error]) {
			fprintf(stderr, "cannot write report: %s\n",
			    error.localizedDescription.UTF8String);
			result = 1;
		}
		return result;
	}
}
