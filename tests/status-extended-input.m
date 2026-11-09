#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/status-pixels.h"

#define CHECK(x) check(!!(x), __LINE__, #x)

static void
check(int ok, int line, const char *expr)
{
	if (ok)
		return;
	fprintf(stderr, "%s:%d: %s\n", __FILE__, line, expr);
	exit(1);
}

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
	self.rightDown++;
	self.lastClicks = e.clickCount;
	self.lastFlags = e.modifierFlags;
}
- (void)rightMouseUp:(NSEvent *)e { (void)e; self.rightUp++; }
- (void)rightMouseDragged:(NSEvent *)e { (void)e; self.rightDragged++; }
- (void)otherMouseDown:(NSEvent *)e {
	self.otherDown++;
	self.lastButton = e.buttonNumber;
	self.lastClicks = e.clickCount;
	self.lastFlags = e.modifierFlags;
}
- (void)otherMouseUp:(NSEvent *)e { (void)e; self.otherUp++; }
- (void)otherMouseDragged:(NSEvent *)e { (void)e; self.otherDragged++; }
- (void)scrollWheel:(NSEvent *)e {
	self.scrolls++;
	self.lastDeltaY = e.deltaY;
	self.lastDeltaX = e.deltaX;
}
- (void)keyDown:(NSEvent *)e {
	self.keyDowns++;
	self.lastKeyCode = e.keyCode;
	self.lastChars = e.characters;
	self.lastFlags = e.modifierFlags;
}
- (void)keyUp:(NSEvent *)e {
	self.keyUps++;
	self.lastKeyCode = e.keyCode;
}
- (void)flagsChanged:(NSEvent *)e {
	self.flagsChanges++;
	self.lastKeyCode = e.keyCode;
	self.lastFlags = e.modifierFlags;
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
		a = [NSButton buttonWithTitle:@"Alpha" target:self
		    action:@selector(hitA:)];
		a.frame = NSMakeRect(0, 0, 30, 22);
		b = [NSButton buttonWithTitle:@"Beta" target:self
		    action:@selector(hitB:)];
		b.buttonType = NSButtonTypeSwitch;
		b.frame = NSMakeRect(30, 0, 30, 22);
		_menuControl = [[MultiMenuControl alloc]
		    initWithFrame:NSMakeRect(60, 0, 30, 22)];
		[self addSubview:a];
		[self addSubview:b];
		[self addSubview:_menuControl];
	}
	return self;
}
- (void)hitA:(id)sender { (void)sender; self.aCount++; }
- (void)hitB:(id)sender { (void)sender; self.bCount++; }
@end

int
main(int argc, char **argv)
{
	@autoreleasepool {
		void *handle;
		char dir[] = "/private/tmp/mak4-extinput.XXXXXX";
		NSString *cfgpath;
		NSStatusItem *evitem, *multiitem;
		ExtendedInputView *evview;
		MultiControlContainer *multiview;
		NSDictionary *evrec, *multirec, *axdesc;
		uint64_t evid = 0, multiid = 0;
		NSArray *controls;
		NSString *layout, *msg, *service;
		const char *reply, *ch;
		mach_port_t receiver = MACH_PORT_NULL;

		if (argc != 2) {
			fputs("usage: status-extended-input-test STATUS.dylib\n",
			    stderr);
			return 2;
		}
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:
		    NSApplicationActivationPolicyProhibited];
		ch = getenv("MAK4_PANEL_CHANNEL");
		service = ch && *ch ?
		    [@"org.mak4.panel.status-pixels."
		    stringByAppendingString:@(ch)] :
		    @"org.mak4.panel.status-pixels";
		CHECK(mak4_status_pixels_listen(service.UTF8String,
		    &receiver) == KERN_SUCCESS);
		CHECK(mkdtemp(dir));
		cfgpath = [@(dir) stringByAppendingPathComponent:@"bar.json"];
		CHECK([@"{\"location\":\"top\",\"integrated\":true,"
		    @"\"thickness\":48,\"customViews\":true}"
		    writeToFile:cfgpath atomically:YES
		    encoding:NSUTF8StringEncoding error:nil]);
		handle = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
		CHECK(handle);
		call_fn = (Call)dlsym(handle, "mak4_menubar_status_call");
		state_fn = (StateFn)dlsym(handle, "mak4_status_lifecycle_state");
		ax_fn = (AxFn)dlsym(handle, "mak4_status_accessibility");
		CHECK(call_fn && state_fn && ax_fn);
		reply = call_fn("set", dir);
		CHECK(reply && !strncmp(reply, "PASS:", 5));

		evitem = [NSStatusBar.systemStatusBar statusItemWithLength:40];
		evview = [[ExtendedInputView alloc]
		    initWithFrame:NSMakeRect(0, 0, 40, 22)];
		multiitem = [NSStatusBar.systemStatusBar
		    statusItemWithLength:90];
		multiview = [[MultiControlContainer alloc]
		    initWithFrame:NSMakeRect(0, 0, 90, 22)];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
		evitem.view = evview;
		multiitem.view = multiview;
#pragma clang diagnostic pop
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
		    [NSString stringWithFormat:@"%d 1000 800 48 1", getpid()]
		    .UTF8String);
		CHECK(reply && !strncmp(reply, "PASS:", 5));
		layout = [NSString stringWithFormat:
		    @"[{\"window\":%llu,\"frame\":\"{{200, 800}, {40, 48}}\","
		    @"\"cell\":\"{40, 48}\",\"visible\":true,\"scale\":2},"
		    @"{\"window\":%llu,\"frame\":\"{{260, 800}, {90, 48}}\","
		    @"\"cell\":\"{90, 48}\",\"visible\":true,\"scale\":2}]",
		    (unsigned long long)evid, (unsigned long long)multiid];
		reply = call_fn("remote-layout", layout.UTF8String);
		CHECK(reply && !strncmp(reply, "PASS:", 5));

		/* Test all extended input event types on evview. */
		for (NSString *packet in @[@"5x 20 24 1 0", @"5 nan 24 1 0",
		    @"23 20 24 1 0", @"10 20 24 1 0 0 1 0 0 49 zz"]) {
			msg = [NSString stringWithFormat:@"%llu %@",
			    (unsigned long long)evid, packet];
			reply = call_fn("remote-input", msg.UTF8String);
			CHECK(reply && !strcmp(reply,
			    "ERROR: malformed remote-input.\n"));
		}
		CHECK(!evview.moved && !evview.keyDowns && !evview.scrolls);
		unsigned long optcmd = NSEventModifierFlagOption |
		    NSEventModifierFlagCommand;
		msg = [NSString stringWithFormat:
		    @"%llu 5 20.0 24.0 1.0 0.0 0.0 1 0 %lu 0 -",
		    (unsigned long long)evid, optcmd];
		CHECK(!strncmp(call_fn("remote-input", msg.UTF8String),
		    "PASS:", 5));
		msg = [NSString stringWithFormat:
		    @"%llu 6 22.0 24.0 1.1 0.0 0.0 1 0 %lu 0 -",
		    (unsigned long long)evid, optcmd];
		CHECK(!strncmp(call_fn("remote-input", msg.UTF8String),
		    "PASS:", 5));
		msg = [NSString stringWithFormat:
		    @"%llu 3 20.0 24.0 1.2 0.0 0.0 2 1 %lu 0 -",
		    (unsigned long long)evid, optcmd];
		CHECK(!strncmp(call_fn("remote-input", msg.UTF8String),
		    "PASS:", 5));
		msg = [NSString stringWithFormat:
		    @"%llu 7 21.0 24.0 1.25 0.0 0.0 1 1 %lu 0 -",
		    (unsigned long long)evid, optcmd];
		CHECK(!strncmp(call_fn("remote-input", msg.UTF8String),
		    "PASS:", 5));
		msg = [NSString stringWithFormat:
		    @"%llu 4 21.0 24.0 1.3 0.0 0.0 2 1 %lu 0 -",
		    (unsigned long long)evid, optcmd];
		CHECK(!strncmp(call_fn("remote-input", msg.UTF8String),
		    "PASS:", 5));
		msg = [NSString stringWithFormat:
		    @"%llu 25 20.0 24.0 1.4 0.0 0.0 1 2 %lu 0 -",
		    (unsigned long long)evid, optcmd];
		CHECK(!strncmp(call_fn("remote-input", msg.UTF8String),
		    "PASS:", 5));
		msg = [NSString stringWithFormat:
		    @"%llu 27 21.0 24.0 1.45 0.0 0.0 1 2 %lu 0 -",
		    (unsigned long long)evid, optcmd];
		CHECK(!strncmp(call_fn("remote-input", msg.UTF8String),
		    "PASS:", 5));
		msg = [NSString stringWithFormat:
		    @"%llu 26 21.0 24.0 1.5 0.0 0.0 1 2 %lu 0 -",
		    (unsigned long long)evid, optcmd];
		CHECK(!strncmp(call_fn("remote-input", msg.UTF8String),
		    "PASS:", 5));
		msg = [NSString stringWithFormat:
		    @"%llu 22 20.0 24.0 1.6 3.500 -2.250 1 0 0 0 -",
		    (unsigned long long)evid];
		CHECK(!strncmp(call_fn("remote-input", msg.UTF8String),
		    "PASS:", 5));
		msg = [NSString stringWithFormat:
		    @"%llu 10 20.0 24.0 1.7 0.0 0.0 1 0 %lu 12 71",
		    (unsigned long long)evid, optcmd];
		CHECK(!strncmp(call_fn("remote-input", msg.UTF8String),
		    "PASS:", 5));
		msg = [NSString stringWithFormat:
		    @"%llu 11 20.0 24.0 1.75 0.0 0.0 1 0 %lu 12 71",
		    (unsigned long long)evid, optcmd];
		CHECK(!strncmp(call_fn("remote-input", msg.UTF8String),
		    "PASS:", 5));
		msg = [NSString stringWithFormat:
		    @"%llu 12 20.0 24.0 1.8 0.0 0.0 1 0 %lu 55 -",
		    (unsigned long long)evid, optcmd];
		CHECK(!strncmp(call_fn("remote-input", msg.UTF8String),
		    "PASS:", 5));

		CHECK(evview.moved == 1 && evview.dragged == 1);
		CHECK(evview.rightDown == 1 && evview.rightUp == 1 &&
		    evview.rightDragged == 1);
		CHECK(evview.otherDown == 1 && evview.otherUp == 1 &&
		    evview.otherDragged == 1 && evview.lastClicks == 1);
		CHECK(evview.scrolls == 1 && evview.lastDeltaY > 3.0 &&
		    evview.lastDeltaX < -2.0);
		CHECK(evview.keyDowns == 1 && evview.keyUps == 1 &&
		    [evview.lastChars isEqual:@"q"]);
		CHECK(evview.flagsChanges == 1 && evview.lastKeyCode == 55 &&
		    (evview.lastFlags & optcmd) == optcmd);

		/* Test multi-control AX activation (including MenuButton showMenu). */
		for (NSDictionary *ctrl in controls) {
			NSString *cmd = [NSString stringWithFormat:@"%llu %@",
			    (unsigned long long)multiid, ctrl[@"id"]];
			reply = call_fn("remote-ax", cmd.UTF8String);
			if (!reply || strncmp(reply, "PASS:", 5))
				fprintf(stderr, "remote-ax (%s) ctrl=%s: %s\n",
				    cmd.UTF8String,
				    [ctrl description].UTF8String,
				    reply ? reply : "(null)");
			CHECK(reply && !strncmp(reply, "PASS:", 5));
		}
		CHECK(multiview.aCount == 1 && multiview.bCount == 1 &&
		    multiview.menuControl.shown == 1);

		/* Test Tab / Shift-Tab / Space multi-control keyboard navigation. */
		/* Tab -> focus 0 (Alpha), Space -> hitA */
		msg = [NSString stringWithFormat:
		    @"%llu 10 10.0 24.0 2.0 0.0 0.0 1 0 0 48 09",
		    (unsigned long long)multiid];
		CHECK(!strncmp(call_fn("remote-input", msg.UTF8String),
		    "PASS:", 5));
		msg = [NSString stringWithFormat:
		    @"%llu 10 10.0 24.0 2.1 0.0 0.0 1 0 0 49 20",
		    (unsigned long long)multiid];
		CHECK(!strncmp(call_fn("remote-input", msg.UTF8String),
		    "PASS:", 5));
		/* Tab -> focus 1 (Beta), Return -> hitB */
		msg = [NSString stringWithFormat:
		    @"%llu 10 10.0 24.0 2.2 0.0 0.0 1 0 0 48 09",
		    (unsigned long long)multiid];
		CHECK(!strncmp(call_fn("remote-input", msg.UTF8String),
		    "PASS:", 5));
		msg = [NSString stringWithFormat:
		    @"%llu 10 10.0 24.0 2.3 0.0 0.0 1 0 0 36 0d",
		    (unsigned long long)multiid];
		CHECK(!strncmp(call_fn("remote-input", msg.UTF8String),
		    "PASS:", 5));
		/* Right arrow -> focus 2 (MenuControl), Space -> showMenu */
		msg = [NSString stringWithFormat:
		    @"%llu 10 10.0 24.0 2.4 0.0 0.0 1 0 0 124 -",
		    (unsigned long long)multiid];
		CHECK(!strncmp(call_fn("remote-input", msg.UTF8String),
		    "PASS:", 5));
		msg = [NSString stringWithFormat:
		    @"%llu 10 10.0 24.0 2.5 0.0 0.0 1 0 0 49 20",
		    (unsigned long long)multiid];
		CHECK(!strncmp(call_fn("remote-input", msg.UTF8String),
		    "PASS:", 5));
		CHECK(multiview.aCount == 2 && multiview.bCount == 2 &&
		    multiview.menuControl.shown == 2);

		reply = call_fn("restore", "");
		CHECK(reply && !strncmp(reply, "PASS:", 5));
		[NSStatusBar.systemStatusBar removeStatusItem:evitem];
		[NSStatusBar.systemStatusBar removeStatusItem:multiitem];
		unlink(cfgpath.fileSystemRepresentation);
		rmdir(dir);
		mak4_status_pixels_close(receiver);
		puts("PASS: extended mouse/drag/move/2D-scroll/key/modifier "
		    "input and multi-control AX + keyboard navigation");
	}
	return 0;
}
