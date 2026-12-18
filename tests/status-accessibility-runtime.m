#define TEST_APPKIT
#include "helpers.h"
#include <IOSurface/IOSurfaceRef.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <objc/runtime.h>
#include "../src/menubar/status-pixels.h"
#include "../src/panel/tray-accessibility.h"

typedef const char *(*Call)(const char *, const char *);

@interface ControlHost : NSWindow
@end
@implementation ControlHost
- (BOOL)isVisible { return YES; }
- (BOOL)isOnActiveSpace { return YES; }
@end

@interface ControlGroup : NSView
@property(nonatomic, copy) NSArray *controls;
@property(nonatomic) unsigned first, second;
@property(nonatomic) unsigned labelReads;
@end
@implementation ControlGroup
- (NSString *)accessibilityLabel { ++_labelReads; return @"Controls"; }
- (NSArray *)accessibilityChildren { return self.controls; }
- (void)press:(NSButton *)sender {
	CHECK(NSApp.currentEvent.type == NSEventTypeLeftMouseDown);
	if (sender.tag) ++_second; else ++_first;
}
@end

@interface CountingButton : NSButton
@property(nonatomic) unsigned labelReads, enabledReads;
@end
@implementation CountingButton
- (NSString *)accessibilityLabel { ++_labelReads; return nil; }
- (BOOL)isEnabled { ++_enabledReads; return [super isEnabled]; }
@end

static void
check_button(NSDictionary *(*metadata)(NSView *, int), ControlGroup *group)
{
	CountingButton *button = [CountingButton new];
	NSDictionary *description;

	button.target = group;
	button.action = @selector(press:);
	button.title = @"Start";
	button.labelReads = button.enabledReads = 0;
	description = metadata(button, 0);
	CHECK([description[@"axLabel"] isEqual:@"Start"] && [description[@"axEnabled"] boolValue]);
	CHECK(button.labelReads == 1 && button.enabledReads == 1);
	button.title = @"Stop";
	button.enabled = NO;
	description = metadata(button, 0);
	CHECK([description[@"axLabel"] isEqual:@"Stop"] && ![description[@"axEnabled"] boolValue]);
}

@interface AdjustableControl : NSAccessibilityElement
@property(nonatomic) NSInteger value;
@property(nonatomic) BOOL disabled;
@end
@implementation AdjustableControl
- (NSString *)accessibilityRole { return NSAccessibilitySliderRole; }
- (NSString *)accessibilityLabel { return @"Level"; }
- (id)accessibilityValue { return @(self.value); }
- (NSRect)accessibilityFrame { return NSMakeRect(0, 0, 80, 22); }
- (BOOL)isAccessibilityEnabled { return !self.disabled; }
- (BOOL)accessibilityPerformIncrement {
	CHECK(NSApp.currentEvent.type == NSEventTypeLeftMouseDown);
	++self.value; return YES;
}
- (BOOL)accessibilityPerformDecrement {
	CHECK(NSApp.currentEvent.type == NSEventTypeLeftMouseDown);
	--self.value; return YES;
}
@end

static unsigned
sources(void)
{
	NSArray *windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
	    kCGWindowListOptionAll, kCGNullWindowID));
	unsigned count = 0;

	for (NSDictionary *w in windows)
		if ([w[(id)kCGWindowOwnerPID] intValue] == getpid() && [w[(id)kCGWindowLayer] intValue] == 25)
			++count;
	return count;
}

@interface ExtendedInputView : NSView
@property unsigned moved, dragged, rightDown, rightUp, rightDragged;
@property unsigned otherDown, otherUp, otherDragged;
@property unsigned scrolls, keyDowns, keyUps, flagsChanges;
@property NSInteger lastClicks, lastButton;
@property NSEventModifierFlags lastFlags;
@property double lastDeltaX, lastDeltaY;
@property unsigned short lastKeyCode;
@property(copy) NSString *lastChars;
@end

@implementation ExtendedInputView
- (void)mouseMoved:(NSEvent *)e { self.moved++; self.lastFlags = e.modifierFlags; }
- (void)mouseDragged:(NSEvent *)e { self.dragged++; self.lastFlags = e.modifierFlags; }
- (void)rightMouseDown:(NSEvent *)e {
	self.rightDown++; self.lastClicks = e.clickCount; self.lastFlags = e.modifierFlags;
}
- (void)rightMouseUp:(NSEvent *)e { (void)e; self.rightUp++; }
- (void)rightMouseDragged:(NSEvent *)e { (void)e; self.rightDragged++; }
- (void)otherMouseDown:(NSEvent *)e {
	self.otherDown++; self.lastButton = e.buttonNumber;
	self.lastClicks = e.clickCount; self.lastFlags = e.modifierFlags;
}
- (void)otherMouseUp:(NSEvent *)e { (void)e; self.otherUp++; }
- (void)otherMouseDragged:(NSEvent *)e { (void)e; self.otherDragged++; }
- (void)scrollWheel:(NSEvent *)e {
	self.scrolls++; self.lastDeltaY = e.deltaY; self.lastDeltaX = e.deltaX;
}
- (void)keyDown:(NSEvent *)e {
	self.keyDowns++; self.lastKeyCode = e.keyCode;
	self.lastChars = e.characters; self.lastFlags = e.modifierFlags;
}
- (void)keyUp:(NSEvent *)e { self.keyUps++; self.lastKeyCode = e.keyCode; }
- (void)flagsChanged:(NSEvent *)e {
	self.flagsChanges++; self.lastKeyCode = e.keyCode; self.lastFlags = e.modifierFlags;
}
@end

@interface MultiMenuControl : NSView
@property unsigned shown;
@end
@implementation MultiMenuControl
- (NSAccessibilityRole)accessibilityRole { return NSAccessibilityMenuButtonRole; }
- (NSString *)accessibilityLabel { return @"MenuControl"; }
- (BOOL)isAccessibilityElement { return YES; }
- (BOOL)accessibilityPerformShowMenu { self.shown++; return YES; }
@end

@interface MultiControlContainer : NSView
@property unsigned aCount, bCount;
@property(strong) MultiMenuControl *menuControl;
@end
@implementation MultiControlContainer
- (instancetype)initWithFrame:(NSRect)frame
{
	NSButton *a, *b;

	if ((self = [super initWithFrame:frame])) {
		a = [NSButton buttonWithTitle:@"Alpha" target:self action:@selector(hitA:)];
		a.frame = NSMakeRect(0, 0, 30, 22);
		b = [NSButton buttonWithTitle:@"Beta" target:self action:@selector(hitB:)];
		b.buttonType = NSButtonTypeSwitch;
		b.frame = NSMakeRect(30, 0, 30, 22);
		_menuControl = [[MultiMenuControl alloc] initWithFrame:NSMakeRect(60, 0, 30, 22)];
		[self addSubview:a];
		[self addSubview:b];
		[self addSubview:_menuControl];
	}
	return self;
}
- (void)hitA:(id)sender { (void)sender; self.aCount++; }
- (void)hitB:(id)sender { (void)sender; self.bCount++; }
@end

static void
send_ext_packets(Call call_fn, uint64_t item_id, NSArray<NSString *> *packets,
                 unsigned long optcmd)
{
	for (NSString *pkt in packets) {
		NSString *msg = [NSString stringWithFormat:@"%llu %@",
		    (unsigned long long)item_id,
		    [pkt stringByReplacingOccurrencesOfString:@"{M}"
		        withString:[NSString stringWithFormat:@"%lu", optcmd]]];
		const char *reply = call_fn("remote-input", msg.UTF8String);
		CHECK(reply && !strncmp(reply, "PASS:", 5));
	}
}

static void
check_extended_input(const char *dir, Call call_fn,
                     NSDictionary *(*state_fn)(NSStatusItem *),
                     NSDictionary *(*ax_fn)(NSView *, int))
{
	NSStatusItem *evitem, *multiitem;
	ExtendedInputView *evview;
	MultiControlContainer *multiview;
	NSDictionary *evrec, *multirec, *axdesc;
	uint64_t evid, multiid;
	NSArray *controls;
	NSString *layout, *msg;
	const char *reply;
	unsigned long optcmd = NSEventModifierFlagOption |
	                       NSEventModifierFlagCommand;

	reply = call_fn("set", dir);
	CHECK(reply && !strncmp(reply, "PASS:", 5));
	evitem = [NSStatusBar.systemStatusBar statusItemWithLength:40];
	evview = [[ExtendedInputView alloc] initWithFrame:NSMakeRect(0, 0, 40, 22)];
	multiitem = [NSStatusBar.systemStatusBar statusItemWithLength:90];
	multiview = [[MultiControlContainer alloc] initWithFrame:NSMakeRect(0, 0, 90, 22)];
	test_status_set_view(evitem, evview);
	test_status_set_view(multiitem, multiview);
	reply = call_fn("set", dir);
	CHECK(reply && !strncmp(reply, "PASS:", 5));
	evrec = state_fn(evitem);
	multirec = state_fn(multiitem);
	CHECK(evrec && multirec);
	evid = [evrec[@"identity"] unsignedLongLongValue];
	multiid = [multirec[@"identity"] unsignedLongLongValue];
	CHECK(evid && multiid);
	axdesc = ax_fn(multiview, 0);
	controls = axdesc[@"axControls"];
	CHECK(controls.count == 3);
	reply = call_fn("remote-status-layout",
	    [NSString stringWithFormat:@"%d 1000 800 48 1", getpid()].UTF8String);
	CHECK(reply && !strncmp(reply, "PASS:", 5));
	layout = test_json_str(@[
		@{@"window": @(evid), @"frame": @"{{200, 800}, {40, 48}}",
		  @"cell": @"{40, 48}", @"visible": @YES, @"scale": @2},
		@{@"window": @(multiid), @"frame": @"{{260, 800}, {90, 48}}",
		  @"cell": @"{90, 48}", @"visible": @YES, @"scale": @2}
	]);
	reply = call_fn("remote-layout", layout.UTF8String);
	CHECK(reply && !strncmp(reply, "PASS:", 5));

	for (NSString *packet in @[@"5x 20 24 1 0", @"5 nan 24 1 0",
	    @"23 20 24 1 0", @"10 20 24 1 0 0 1 0 0 49 zz"]) {
		msg = [NSString stringWithFormat:@"%llu %@",
		    (unsigned long long)evid, packet];
		reply = call_fn("remote-input", msg.UTF8String);
		CHECK(reply && !strcmp(reply, "ERROR: malformed remote-input.\n"));
	}
	CHECK(!evview.moved && !evview.keyDowns && !evview.scrolls);
	send_ext_packets(call_fn, evid, @[
		@"5 20.0 24.0 1.0 0.0 0.0 1 0 {M} 0 -",
		@"6 22.0 24.0 1.1 0.0 0.0 1 0 {M} 0 -",
		@"3 20.0 24.0 1.2 0.0 0.0 2 1 {M} 0 -",
		@"7 21.0 24.0 1.25 0.0 0.0 1 1 {M} 0 -",
		@"4 21.0 24.0 1.3 0.0 0.0 2 1 {M} 0 -",
		@"25 20.0 24.0 1.4 0.0 0.0 1 2 {M} 0 -",
		@"27 21.0 24.0 1.45 0.0 0.0 1 2 {M} 0 -",
		@"26 21.0 24.0 1.5 0.0 0.0 1 2 {M} 0 -",
		@"22 20.0 24.0 1.6 3.500 -2.250 1 0 0 0 -",
		@"10 20.0 24.0 1.7 0.0 0.0 1 0 {M} 12 71",
		@"11 20.0 24.0 1.75 0.0 0.0 1 0 {M} 12 71",
		@"12 20.0 24.0 1.8 0.0 0.0 1 0 {M} 55 -"
	], optcmd);

	CHECK(evview.moved == 1 && evview.dragged == 1);
	CHECK(evview.rightDown == 1 && evview.rightUp == 1 && evview.rightDragged == 1);
	CHECK(evview.otherDown == 1 && evview.otherUp == 1 &&
	    evview.otherDragged == 1 && evview.lastClicks == 1);
	CHECK(evview.scrolls == 1 && evview.lastDeltaY > 3.0 && evview.lastDeltaX < -2.0);
	CHECK(evview.keyDowns == 1 && evview.keyUps == 1 && [evview.lastChars isEqual:@"q"]);
	CHECK(evview.flagsChanges == 1 && evview.lastKeyCode == 55 &&
	    (evview.lastFlags & optcmd) == optcmd);

	for (NSDictionary *ctrl in controls) {
		NSString *cmd = [NSString stringWithFormat:@"%llu %@",
		    (unsigned long long)multiid, ctrl[@"id"]];
		reply = call_fn("remote-ax", cmd.UTF8String);
		CHECK(reply && !strncmp(reply, "PASS:", 5));
	}
	CHECK(multiview.aCount == 1 && multiview.bCount == 1 &&
	    multiview.menuControl.shown == 1);

	send_ext_packets(call_fn, multiid, @[
		@"10 10.0 24.0 2.0 0.0 0.0 1 0 0 48 09",
		@"10 10.0 24.0 2.1 0.0 0.0 1 0 0 49 20",
		@"10 10.0 24.0 2.2 0.0 0.0 1 0 0 48 09",
		@"10 10.0 24.0 2.3 0.0 0.0 1 0 0 36 0d",
		@"10 10.0 24.0 2.4 0.0 0.0 1 0 0 124 -",
		@"10 10.0 24.0 2.5 0.0 0.0 1 0 0 49 20"
	], 0);
	CHECK(multiview.aCount == 2 && multiview.bCount == 2 &&
	    multiview.menuControl.shown == 2);

	[(NSButton *)multiview.subviews[1] setEnabled:NO];
	send_ext_packets(call_fn, multiid, @[
		@"10 10.0 24.0 2.6 0.0 0.0 1 0 {M} 48 09",
		@"10 10.0 24.0 2.7 0.0 0.0 1 0 0 49 20",
		@"10 10.0 24.0 2.8 0.0 0.0 1 0 0 123 -",
		@"10 10.0 24.0 2.9 0.0 0.0 1 0 0 36 0d"
	], NSEventModifierFlagShift);
	CHECK(multiview.aCount == 3 && multiview.bCount == 2 &&
	    multiview.menuControl.shown == 3);

	reply = call_fn("restore", "");
	CHECK(reply && !strncmp(reply, "PASS:", 5));
	[NSStatusBar.systemStatusBar removeStatusItem:evitem];
	[NSStatusBar.systemStatusBar removeStatusItem:multiitem];
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		void *library;
		Call call;
		NSDictionary *(*state)(NSStatusItem *);
		NSDictionary *(*metadata)(NSView *, int);
		ControlGroup *group;
		NSStatusItem *item;
		NSButton *first, *second;
		AdjustableControl *adjustable;
		id proxy;
		NSWindow *native, *host;
		NSView *parent;
		MKDTrayAccessibleView *slot;
		NSDictionary *record, *description;
		char dir[PATH_MAX];
		NSString *channel, *service, *identity, *stale;
		NSEvent *previous;
		mach_port_t receiver = MACH_PORT_NULL;
		NSArray *children;

		CHECK(argc == 2);
		channel = [NSString stringWithFormat:@"controls-%d", getpid()];
		setenv("MKD_PANEL_CHANNEL", channel.UTF8String, 1);
		test_app_init(0);
		service = [@"org.makde.panel.status-pixels." stringByAppendingString:channel];
		CHECK(mkd_status_pixels_listen(service.UTF8String, &receiver) == KERN_SUCCESS);
		library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
		CHECK(library);
		call = dlsym(library, "mkd_menubar_status_call");
		state = dlsym(library, "mkd_status_lifecycle_state");
		metadata = dlsym(library, "mkd_status_accessibility");
		CHECK(call && state && metadata);
		test_mkdtemp(dir, sizeof(dir), "mkd-ctrl-ax");
		test_write_bar_json(@(dir), @{
			@"location": @"top", @"thickness": @48,
			@"integrated": @YES, @"customViews": @YES, @"text": @"#e6e7e8"
		});
		group = [[ControlGroup alloc] initWithFrame:NSMakeRect(0, 0, 80, 22)];
		check_button(metadata, group);
		first = [[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 40, 22)];
		second = [[NSButton alloc] initWithFrame:NSMakeRect(40, 0, 40, 22)];
		first.title = @"First"; second.title = @"Second";
		first.tag = 0; second.tag = 1;
		group.controls = @[first, second];
		for (NSButton *button in group.controls) {
			button.target = group; button.action = @selector(press:);
			[group addSubview:button];
		}
		item = [NSStatusBar.systemStatusBar statusItemWithLength:80];
		test_status_set_view(item, group);
		native = group.window; parent = group.superview;
		CHECK(native && parent);
		@autoreleasepool { CHECK(!strncmp(call("set", dir), "PASS:", 5)); }
		record = state(item);
		CHECK(record && native.windowNumber == -1 && !group.window);
		identity = [record[@"identity"] stringValue];
		CHECK(!strncmp(call("remote-status-layout",
		    [NSString stringWithFormat:@"%d 1000 800 48 1", getpid()].UTF8String), "PASS:", 5));
		CHECK(!strncmp(call("remote-layout", test_json_str(@[@{
		    @"window": record[@"identity"], @"visible": @YES,
		    @"frame": NSStringFromRect(NSMakeRect(200, 500, 100, 48)),
		    @"cell": NSStringFromSize(NSMakeSize(100, 48)), @"scale": @1
		}]).UTF8String), "PASS:", 5));
		CHECK(test_pump_runloop_until(^BOOL {
			return [group.appearance.name isEqual:NSAppearanceNameDarkAqua];
		}, 1));
		group.labelReads = 0;
		description = metadata(group, 0);
		CHECK(group.labelReads == 1 && [description[@"axLabel"] isEqual:@"Controls"]);
		CHECK([description[@"axControls"] count] == 2 && !sources());
		slot = [[MKDTrayAccessibleView alloc] initWithFrame:NSMakeRect(0, 0, 100, 48)];
		slot.trayControlRequest = ^BOOL(NSString *control) {
			const char *response = call("remote-ax",
			    [NSString stringWithFormat:@"%@ %@", identity, control].UTF8String);
			if (strncmp(response, "PASS:", 5)) fprintf(stderr, "%s", response);
			return !strncmp(response, "PASS:", 5);
		};
		host = [[ControlHost alloc] initWithContentRect:NSMakeRect(0, 0, 100, 48)
		    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:YES];
		host.releasedWhenClosed = NO;
		host.contentView = slot;
		mkd_tray_accessibility_metadata(slot, description);
		children = slot.accessibilityChildren;
		CHECK(children.count == 2);
		previous = NSApp.currentEvent;
		CHECK([children[0] accessibilityPerformPress] && group.first == 1);
		CHECK([children[1] accessibilityPerformPress] && group.second == 1);
		CHECK(NSApp.currentEvent == previous && !sources() && host.windowNumber == -1);
		second.enabled = NO;
		CHECK(![children[1] accessibilityPerformPress] && group.second == 1);
		stale = description[@"axControls"][0][@"id"];
		group.controls = @[second];
		CHECK(strncmp(call("remote-ax",
		    [NSString stringWithFormat:@"%@ %@", identity, stale].UTF8String), "PASS:", 5));
		CHECK(group.first == 1 && !sources() &&
		    ![children[0] isAccessibilitySelectorAllowed:@selector(accessibilityPerformIncrement)]);
		adjustable = [AdjustableControl new];
		group.controls = @[adjustable];
		description = metadata(group, 0);
		CHECK([description[@"axControls"] count] == 1);
		mkd_tray_accessibility_metadata(slot, description);
		proxy = slot.accessibilityChildren[0];
		CHECK([[proxy accessibilityRole] isEqual:NSAccessibilitySliderRole] &&
		    [proxy isAccessibilitySelectorAllowed:@selector(accessibilityPerformIncrement)] &&
		    [proxy accessibilityPerformIncrement] && adjustable.value == 1 &&
		    [proxy accessibilityPerformDecrement] && adjustable.value == 0 &&
		    NSApp.currentEvent == previous && !sources());
		adjustable.disabled = YES;
		CHECK(![proxy accessibilityPerformIncrement] && adjustable.value == 0);
		adjustable.disabled = NO;
		group.controls = @[];
		CHECK(![proxy accessibilityPerformDecrement] && adjustable.value == 0 &&
		    NSApp.currentEvent == previous && !sources() &&
		    !strncmp(call("restore", ""), "PASS:", 5));
		CHECK(group.window == native && group.superview == parent);
		[NSStatusBar.systemStatusBar removeStatusItem:item];
		[host close];
		check_extended_input(dir, call, state, metadata);
		CHECK(mkd_status_pixels_close(receiver) == KERN_SUCCESS);
		test_rmtree(dir);
		puts("PASS: runtime multi-control AX, extended input, disabled/stale rejection, "
		    "zero status backings and original model restoration");
	}
	return 0;
}
