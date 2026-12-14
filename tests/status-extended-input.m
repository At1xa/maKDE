#define TEST_APPKIT
#define TEST_MACH
#include "helpers.h"
#include <IOSurface/IOSurfaceRef.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>

#include "../src/menubar/status-pixels.h"

typedef const char *(*Call)(const char *, const char *);
typedef NSDictionary *(*StateFn)(NSStatusItem *);
typedef NSDictionary *(*AxFn)(NSView *, int);
static Call call_fn;
static StateFn state_fn;
static AxFn ax_fn;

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
send_packets(uint64_t item_id, NSArray<NSString *> *packets, unsigned long optcmd)
{
	NSString *msg;
	const char *reply;

	for (NSString *pkt in packets) {
		msg = [NSString stringWithFormat:@"%llu %@",
		    (unsigned long long)item_id,
		    [pkt stringByReplacingOccurrencesOfString:@"{M}"
		        withString:[NSString stringWithFormat:@"%lu", optcmd]]];
		reply = call_fn("remote-input", msg.UTF8String);
		CHECK(reply && !strncmp(reply, "PASS:", 5));
	}
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		void *handle;
		char dir[PATH_MAX];
		NSStatusItem *evitem, *multiitem;
		ExtendedInputView *evview;
		MultiControlContainer *multiview;
		NSDictionary *evrec, *multirec, *axdesc;
		uint64_t evid = 0, multiid = 0;
		NSArray *controls;
		NSString *layout, *msg, *service;
		const char *reply, *ch;
		mach_port_t receiver = MACH_PORT_NULL;
		unsigned long optcmd = NSEventModifierFlagOption |
		    NSEventModifierFlagCommand;

		if (argc != 2) {
			fputs("usage: status-extended-input-test STATUS.dylib\n", stderr);
			return 2;
		}
		test_app_init(0);
		ch = getenv("MAK4_PANEL_CHANNEL");
		service = ch && *ch ?
		    [@"org.mak4.panel.status-pixels." stringByAppendingString:@(ch)] :
		    @"org.mak4.panel.status-pixels";
		CHECK(mak4_status_pixels_listen(service.UTF8String, &receiver) ==
		    KERN_SUCCESS);
		test_mkdtemp(dir, sizeof(dir), "mak4-extinput");
		test_write_bar_json(@(dir), @{
			@"location": @"top", @"integrated": @YES,
			@"thickness": @48, @"customViews": @YES
		});
		handle = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
		CHECK(handle);
		call_fn = (Call)dlsym(handle, "mak4_menubar_status_call");
		state_fn = (StateFn)dlsym(handle, "mak4_status_lifecycle_state");
		ax_fn = (AxFn)dlsym(handle, "mak4_status_accessibility");
		CHECK(call_fn && state_fn && ax_fn);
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
		send_packets(evid, @[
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
			if (!reply || strncmp(reply, "PASS:", 5))
				fprintf(stderr, "remote-ax (%s) ctrl=%s: %s\n", cmd.UTF8String,
				    [ctrl description].UTF8String, reply ? reply : "(null)");
			CHECK(reply && !strncmp(reply, "PASS:", 5));
		}
		CHECK(multiview.aCount == 1 && multiview.bCount == 1 &&
		    multiview.menuControl.shown == 1);

		/* Tab/Space -> hitA, Tab/Return -> hitB, Right/Space -> showMenu */
		send_packets(multiid, @[
			@"10 10.0 24.0 2.0 0.0 0.0 1 0 0 48 09",
			@"10 10.0 24.0 2.1 0.0 0.0 1 0 0 49 20",
			@"10 10.0 24.0 2.2 0.0 0.0 1 0 0 48 09",
			@"10 10.0 24.0 2.3 0.0 0.0 1 0 0 36 0d",
			@"10 10.0 24.0 2.4 0.0 0.0 1 0 0 124 -",
			@"10 10.0 24.0 2.5 0.0 0.0 1 0 0 49 20"
		], 0);
		CHECK(multiview.aCount == 2 && multiview.bCount == 2 &&
		    multiview.menuControl.shown == 2);

		/* Shift-Tab skips disabled Beta. Left wraps from Alpha to Menu. */
		[(NSButton *)multiview.subviews[1] setEnabled:NO];
		send_packets(multiid, @[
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
		test_rmtree(dir);
		mak4_status_pixels_close(receiver);
		puts("PASS: extended mouse/drag/move/2D-scroll/key/modifier "
		    "input and multi-control AX + keyboard navigation");
	}
	return 0;
}
