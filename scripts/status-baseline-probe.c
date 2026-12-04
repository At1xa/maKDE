#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/objc.h"

extern id NSStringFromRect(CGRect rect);

enum {
	POLICY_ACCESSORY = 1L,
	EDGE_MIN_Y = 1UL,
	JSON_WRITE_PRETTY_SORTED = 3UL,
	DATA_WRITE_ATOMIC = 1UL
};

static unsigned long baseline_actions;
static int menu_opened, menu_closed, popover_opened, popover_closed;
static id baseline_report;
static id baseline_menu;

static void
settle(void)
{
	MSG1(void, MSG(id, CLS("NSRunLoop"), "mainRunLoop"),
	     "runUntilDate:", id,
	     MSG1(id, CLS("NSDate"), "dateWithTimeIntervalSinceNow:", double,
	          0.2));
}

static const char *
check_appkit(void)
{
	static const unsigned char expected[] = { 0x61, 0xf7, 0x10, 0xbe,
	                                          0x91, 0x32, 0x3c, 0xc2,
	                                          0x88, 0x3d, 0x06, 0x63,
	                                          0x65, 0xfb, 0xa1, 0xad };
	static const uint32_t words[] = { 0xf9401000, 0xd65f03c0 };
	Method method = class_getInstanceMethod(objc_getClass("NSStatusItem"),
	                                        sel_registerName("_window"));
	const void *address;
	Dl_info info;
	const struct mach_header_64 *header;
	const struct load_command *command;
	const struct uuid_command *uuid = NULL;
	uint32_t i;

	if (!method || strcmp(method_getTypeEncoding(method), "@16@0:8"))
		return "unsupported status window method encoding";
	address = ptrauth_strip((void *)method_getImplementation(method),
	                        ptrauth_key_function_pointer);
	if (dladdr(address, &info) == 0)
		return "cannot locate AppKit image";
	header = info.dli_fbase;
	if (!header || header->magic != MH_MAGIC_64)
		return "unsupported AppKit image";
	command = (const struct load_command *)(header + 1);
	for (i = 0; i < header->ncmds; i++) {
		if (command->cmd == LC_UUID)
			uuid = (const struct uuid_command *)command;
		command = (const struct load_command *)((const char *)command +
		                                        command->cmdsize);
	}
	if (!uuid || memcmp(uuid->uuid, expected, sizeof(expected)))
		return "AppKit UUID differs from recovered build";
	if (memcmp(address, words, sizeof(words)))
		return "status window instructions differ from recovered "
		       "contract";
	return NULL;
}

static id
window_state(id window)
{
	id dict = MSG(id, CLS("NSMutableDictionary"), "dictionary");

	if (!window) {
		mak4_put(dict, "present", mak4_boolean(0));
		return dict;
	}
	mak4_put(dict, "class", STR(class_getName(object_getClass(window))));
	mak4_put(dict, "number",
	         mak4_integer(MSG(long, window, "windowNumber")));
	mak4_put(dict, "frame",
	         NSStringFromRect(MSG(CGRect, window, "frame")));
	mak4_put(dict, "visible",
	         mak4_boolean(MSG(BOOL, window, "isVisible")));
	return dict;
}

static id
item_window(id item, const char **err_out)
{
	Ivar field = class_getInstanceVariable(objc_getClass("NSStatusItem"),
	                                       "_fWindow");

	if (!field || ivar_getOffset(field) != 0x20) {
		*err_out = "status window ivar differs from recovered "
			   "contract";
		return nil;
	}
	return object_getIvar(item, field);
}

static void
press_imp(id self, SEL sel, id sender)
{
	(void)self;
	(void)sel;
	(void)sender;
	baseline_actions++;
}

static void
menu_will_open_imp(id self, SEL sel, id menu)
{
	(void)self;
	(void)sel;
	(void)menu;
	menu_opened = 1;
}

static void
menu_did_close_imp(id self, SEL sel, id menu)
{
	(void)self;
	(void)sel;
	(void)menu;
	menu_closed = 1;
}

static void
popover_did_show_imp(id self, SEL sel, id note)
{
	id pop = MSG(id, note, "object");
	id vc = MSG(id, pop, "contentViewController");
	id view = MSG(id, vc, "view");

	(void)self;
	(void)sel;
	popover_opened = 1;
	mak4_put(baseline_report, "popoverWindow",
	         window_state(MSG(id, view, "window")));
}

static void
popover_did_close_imp(id self, SEL sel, id note)
{
	(void)self;
	(void)sel;
	(void)note;
	popover_closed = 1;
}

static void
cancel_menu_imp(id self, SEL sel, id timer)
{
	(void)self;
	(void)sel;
	(void)timer;
	if (baseline_menu)
		MSG(void, baseline_menu, "cancelTrackingWithoutAnimation");
}

#define REQUIRE_OR(cond, msg)            \
        do {                             \
                if (!(cond)) {           \
                        err_msg = (msg); \
                        goto fail;       \
                }                        \
        } while (0)

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	Class cls;
	id app, bar, item = nil, popover = nil, menu = nil, timer = nil;
	id window, button, target, btn_dict, vc, view, data, error = nil;
	id after_win;
	CGRect wframe, bbounds, bwin_rect, screen_rect;
	const char *channel, *err_msg = NULL;
	int result = 1;

	if (argc != 2) {
		fputs("usage: status-baseline-probe OUTPUT.json\n", stderr);
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	cls = objc_allocateClassPair(objc_getClass("NSObject"),
	                             "StatusBaseline", 0);
	class_addMethod(cls, sel_registerName("press:"), (IMP)press_imp,
	                "v24@0:8@16");
	class_addMethod(cls, sel_registerName("menuWillOpen:"),
	                (IMP)menu_will_open_imp, "v24@0:8@16");
	class_addMethod(cls, sel_registerName("menuDidClose:"),
	                (IMP)menu_did_close_imp, "v24@0:8@16");
	class_addMethod(cls, sel_registerName("popoverDidShow:"),
	                (IMP)popover_did_show_imp, "v24@0:8@16");
	class_addMethod(cls, sel_registerName("popoverDidClose:"),
	                (IMP)popover_did_close_imp, "v24@0:8@16");
	class_addMethod(cls, sel_registerName("cancelMenu:"),
	                (IMP)cancel_menu_imp, "v24@0:8@16");
	objc_registerClassPair(cls);
	target = MSG(id, MSG(id, (id)cls, "new"), "autorelease");
	baseline_report = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	channel = getenv("MAK4_PANEL_CHANNEL");
	REQUIRE_OR(channel && *channel,
	           "launch with MAK4_PANEL_CHANNEL=status-baseline to isolate "
	           "the owner");
	err_msg = check_appkit();
	if (err_msg)
		goto fail;
	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(BOOL, app, "setActivationPolicy:", long, POLICY_ACCESSORY);
	MSG(void, app, "finishLaunching");
	mak4_put(baseline_report, "appKitUUID",
	         STR("61f710be91323cc2883d066365fba1ad"));
	bar = MSG(id, CLS("NSStatusBar"), "systemStatusBar");
	item = MSG1(id, bar, "statusItemWithLength:", CGFloat, 48.0);
	window = item_window(item, &err_msg);
	if (err_msg)
		goto fail;
	REQUIRE_OR(window != nil, "creation did not allocate native window");
	mak4_put(baseline_report, "beforeButton", window_state(window));
	button = MSG(id, item, "button");
	REQUIRE_OR(MSG(id, button, "window") == window &&
	                   MSG(id, item, "button") == button,
	           "button does not retain native window and identity");
	MSG1(void, button, "setTitle:", id, STR("MAK4"));
	MSG1(void, button, "setTarget:", id, target);
	MSG1(void, button, "setAction:", SEL, sel_registerName("press:"));
	settle();
	mak4_put(baseline_report, "afterSettle",
	         window_state(MSG(id, button, "window")));
	bbounds = MSG(CGRect, button, "bounds");
	bwin_rect = MSG2(CGRect, button, "convertRect:toView:", CGRect,
	                 bbounds, id, nil);
	screen_rect = MSG1(CGRect, window, "convertRectToScreen:", CGRect,
	                   bwin_rect);
	btn_dict = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(btn_dict, "class",
	         STR(class_getName(object_getClass(button))));
	mak4_put(btn_dict, "frame",
	         NSStringFromRect(MSG(CGRect, button, "frame")));
	mak4_put(btn_dict, "screenRect", NSStringFromRect(screen_rect));
	mak4_put(btn_dict, "window", window_state(window));
	mak4_put(baseline_report, "button", btn_dict);
	wframe = MSG(CGRect, window, "frame");
	REQUIRE_OR(wframe.size.height > 0 && wframe.size.width > 0,
	           "native status window has no area; restore native bar "
	           "before baseline");
	MSG1(void, button, "performClick:", id, nil);
	mak4_put(baseline_report, "afterAction",
	         window_state(MSG(id, button, "window")));
	REQUIRE_OR(baseline_actions == 1, "native target/action failed");
	menu = MSG(id, MSG(id, CLS("NSMenu"), "new"), "autorelease");
	baseline_menu = menu;
	MSG1(void, menu, "setDelegate:", id, target);
	MSG3(id, menu, "addItemWithTitle:action:keyEquivalent:", id,
	     STR("Baseline fixture"), SEL, (SEL)0, id, STR(""));
	MSG1(void, item, "setMenu:", id, menu);
	timer = ((id (*)(id, SEL, double, id, SEL, id, BOOL))objc_msgSend)(
		CLS("NSTimer"),
		sel_registerName("timerWithTimeInterval:target:selector:"
		                 "userInfo:repeats:"),
		0.3, target, sel_registerName("cancelMenu:"), nil, NO);
	MSG2(void, MSG(id, CLS("NSRunLoop"), "mainRunLoop"),
	     "addTimer:forMode:", id, timer, id, (id)kCFRunLoopCommonModes);
	MSG1(void, button, "performClick:", id, nil);
	MSG(void, timer, "invalidate");
	mak4_put(baseline_report, "afterMenu",
	         window_state(MSG(id, button, "window")));
	REQUIRE_OR(menu_opened && menu_closed,
	           "native menu did not open and close");
	MSG1(void, item, "setMenu:", id, nil);
	popover = MSG(id, MSG(id, CLS("NSPopover"), "new"), "autorelease");
	MSG1(void, popover, "setAnimates:", BOOL, NO);
	MSG1(void, popover, "setDelegate:", id, target);
	vc = MSG(id, MSG(id, CLS("NSViewController"), "new"), "autorelease");
	view = MSG1(id, MSG(id, CLS("NSView"), "alloc"),
	            "initWithFrame:", CGRect, CGRectMake(0, 0, 160, 60));
	view = MSG(id, view, "autorelease");
	MSG1(void, vc, "setView:", id, view);
	MSG1(void, popover, "setContentViewController:", id, vc);
	MSG3(void, popover, "showRelativeToRect:ofView:preferredEdge:", CGRect,
	     MSG(CGRect, button, "bounds"), id, button, unsigned long,
	     EDGE_MIN_Y);
	settle();
	REQUIRE_OR(MSG(BOOL, popover, "isShown") && popover_opened,
	           "native popover did not show");
	MSG(void, popover, "close");
	settle();
	REQUIRE_OR(popover_closed && !MSG(BOOL, popover, "isShown"),
	           "native popover did not close");
	mak4_put(baseline_report, "afterPopover",
	         window_state(MSG(id, button, "window")));
	after_win = item_window(item, &err_msg);
	if (err_msg)
		goto fail;
	mak4_put(baseline_report, "itemWindowAfterPopover",
	         window_state(after_win));
	mak4_put(baseline_report, "itemWindowPreserved",
	         mak4_boolean(after_win == window));
	mak4_put(baseline_report, "buttonWindowPreserved",
	         mak4_boolean(MSG(id, button, "window") == window));
	REQUIRE_OR(after_win == window && MSG(id, button, "window") == window,
	           "native status window changed across menu/popover");
	mak4_put(baseline_report, "nativeWindowPreserved", mak4_boolean(1));
	result = 0;
fail:
	if (err_msg) {
		mak4_put(baseline_report, "error", STR(err_msg));
		fprintf(stderr, "StatusBaseline: %s\n", err_msg);
	}
	if (timer)
		MSG(void, timer, "invalidate");
	if (menu)
		MSG(void, menu, "cancelTrackingWithoutAnimation");
	if (popover)
		MSG(void, popover, "close");
	if (item)
		MSG1(void, MSG(id, CLS("NSStatusBar"), "systemStatusBar"),
		     "removeStatusItem:", id, item);
	mak4_put(baseline_report, "actions",
	         MSG1(id, CLS("NSNumber"), "numberWithUnsignedLong:",
	              unsigned long, baseline_actions));
	mak4_put(baseline_report, "menuOpened", mak4_boolean(menu_opened));
	mak4_put(baseline_report, "menuClosed", mak4_boolean(menu_closed));
	mak4_put(baseline_report, "popoverOpened",
	         mak4_boolean(popover_opened));
	mak4_put(baseline_report, "popoverClosed",
	         mak4_boolean(popover_closed));
	mak4_put(baseline_report, "passed", mak4_boolean(result == 0));
	data = MSG3(id, CLS("NSJSONSerialization"),
	            "dataWithJSONObject:options:error:", id, baseline_report,
	            unsigned long, JSON_WRITE_PRETTY_SORTED, id *, &error);
	if (!data ||
	    !MSG3(BOOL, data, "writeToFile:options:error:", id, STR(argv[1]),
	          unsigned long, DATA_WRITE_ATOMIC, id *, &error)) {
		id desc = error ? MSG(id, error, "localizedDescription") : nil;

		fprintf(stderr, "cannot write report: %s\n",
		        desc ? MSG(const char *, desc, "UTF8String") :
		               "unknown");
		result = 1;
	}
	objc_autoreleasePoolPop(pool);
	return result;
}
