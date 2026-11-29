#define TEST_APPKIT
#include "helpers.h"
#include <dlfcn.h>
#include <libgen.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>

#include "../src/menubar/hosted-panel.h"

typedef const char *(*Call)(const char *, const char *);
typedef int (*DisposeFn)(void *, void *);

static unsigned actions;

@interface FallbackTarget : NSObject
@end
@implementation FallbackTarget
- (void)fire:(id)sender { (void)sender; ++actions; }
@end

@interface FallbackPlainView : NSView
@property unsigned clicks;
@end
@implementation FallbackPlainView
- (void)mouseDown:(NSEvent *)e { (void)e; ++self.clicks; }
@end

@interface FallbackWindowView : NSView
@property unsigned clicks;
@end
@implementation FallbackWindowView
- (void)viewDidMoveToWindow { [super viewDidMoveToWindow]; }
- (void)mouseDown:(NSEvent *)e { (void)e; ++self.clicks; }
@end

@interface FallbackMenuDelegate : NSObject <NSMenuDelegate>
@property BOOL opened;
@end
@implementation FallbackMenuDelegate
- (void)menuWillOpen:(NSMenu *)menu
{
	self.opened = YES;
	[menu performSelector:@selector(cancelTrackingWithoutAnimation)
	           withObject:nil afterDelay:0.02 inModes:@[NSRunLoopCommonModes]];
}
@end

static int
count_hosted_classes(void)
{
	int total, i, found = 0;
	Class *classes;

	total = objc_getClassList(NULL, 0);
	if (total <= 0)
		return 0;
	classes = (__unsafe_unretained Class *)calloc((size_t)total, sizeof(*classes));
	CHECK(classes != NULL);
	total = objc_getClassList(classes, total);
	for (i = 0; i < total; i++)
		if (!strncmp(class_getName(classes[i]), "MAK4HostedPanel", 15))
			++found;
	free(classes);
	return found;
}

static void *
load_runtime(const char *argv0)
{
	char copy[PATH_MAX];
	NSString *dir, *cand;
	void *lib;

	snprintf(copy, sizeof(copy), "%s", argv0 ? argv0 : "build/hosted-panel-test");
	dir = @(dirname(copy));
	cand = [dir stringByAppendingPathComponent:@"menubar-status-test.dylib"];
	if ((lib = dlopen(cand.UTF8String, RTLD_NOW | RTLD_LOCAL)))
		return lib;
	cand = [dir stringByAppendingPathComponent:@"menubar-status.dylib"];
	if ((lib = dlopen(cand.UTF8String, RTLD_NOW | RTLD_LOCAL)))
		return lib;
	if ((lib = dlopen("build/menubar-status-test.dylib", RTLD_NOW | RTLD_LOCAL)))
		return lib;
	return dlopen("build/menubar-status.dylib", RTLD_NOW | RTLD_LOCAL);
}

static void
tag_applet(NSView *v, NSString *name)
{
	objc_setAssociatedObject(v, sel_registerName("mak4TrayApplet"), name,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

static NSString *
slot_json(uint64_t wid, NSRect frame)
{
	return test_json_str(@{
		@"window": @(wid),
		@"frame": NSStringFromRect(frame),
		@"cell": NSStringFromSize(frame.size),
		@"visible": @YES,
		@"scale": @1
	});
}

static unsigned long
parse_counter(const char *line, const char *key)
{
	char pat[64];
	const char *p;

	snprintf(pat, sizeof(pat), "%s=", key);
	p = line ? strstr(line, pat) : NULL;
	CHECK(p != NULL);
	return strtoul(p + strlen(pat), NULL, 10);
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		void *lib = NULL;
		Call call = NULL;
		DisposeFn dispose_fn = NULL;
		Ivar fwindow_ivar;
		NSString *channel, *dir = nil, *tray_chan, *layout_cmd, *slots_cmd;
		__block NSMutableDictionary *ids = [NSMutableDictionary dictionary];
		id tray_obs = nil;
		NSStatusItem *plain_item = nil, *custom_item = nil;
		NSStatusItem *win_item = nil, *eph_item = nil;
		NSStatusBarButton *plain_btn = nil;
		NSView *plain_wrap = nil, *plain_parent = nil, *custom_parent = nil;
		FallbackPlainView *custom_view = nil;
		FallbackWindowView *win_view = nil;
		FallbackTarget *target = nil;
		FallbackMenuDelegate *menu_del = nil;
		NSMenu *menu = nil;
		NSWindow *plain_win = nil, *custom_win = nil, *win_win = nil;
		NSInteger plain_num = 0, custom_num = 0, win_num = 0;
		uint64_t plain_id = 0, custom_id = 0, win_id = 0;
		NSScreen *scr;
		NSRect scrf;
		CGFloat sx;
		const char *st, *reply;
		unsigned before_actions;
		NSString *cmd;
		int rc = 1;

		(void)argc;
		CHECK(mak4_hosted_panel_clear() == 1 && count_hosted_classes() == 0);
		test_app_init(1);
		channel = [NSString stringWithFormat:@"hosted-panel-%d", getpid()];
		setenv("MAK4_PANEL_CHANNEL", channel.UTF8String, 1);
		lib = load_runtime(argv[0]);
		CHECK(lib != NULL);
		call = (Call)dlsym(lib, "mak4_menubar_status_call");
		dispose_fn = (DisposeFn)dlsym(lib, "mak4_status_dispose_backings");
		fwindow_ivar = class_getInstanceVariable([NSStatusItem class], "_fWindow");
		CHECK(call != NULL && dispose_fn != NULL && fwindow_ivar != NULL);

		dir = test_mkdtemp_ns();
		test_write_bar_json(dir, @{
			@"location": @"top",
			@"thickness": @48,
			@"integrated": @YES,
			@"customViews": @YES
		});
		tray_chan = [NSString stringWithFormat:@"org.mak4.panel.tray-surfaces.%@",
		    channel];
		tray_obs = [NSDistributedNotificationCenter.defaultCenter
		    addObserverForName:tray_chan object:nil
		    queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note) {
			NSData *d;
			NSDictionary *obj;
			NSArray *surfaces;
			NSUInteger i;

			d = [note.object isKindOfClass:[NSString class]] ?
			    [note.object dataUsingEncoding:NSUTF8StringEncoding] : nil;
			obj = d ? [NSJSONSerialization JSONObjectWithData:d options:0 error:nil] : nil;
			if (![obj isKindOfClass:[NSDictionary class]] ||
			    [obj[@"pid"] intValue] != getpid())
				return;
			surfaces = obj[@"surfaces"];
			for (i = 0; i < surfaces.count; i++) {
				NSDictionary *s = surfaces[i];
				if ([s[@"applet"] isKindOfClass:[NSString class]] &&
				    s[@"window"])
					ids[s[@"applet"]] = s[@"window"];
			}
		}];

		@try {
			target = [FallbackTarget new];
			plain_item = [NSStatusBar.systemStatusBar statusItemWithLength:32];
			plain_item.autosaveName = @"FallbackPlain";
			plain_item.button.title = @"P";
			plain_item.button.target = target;
			plain_item.button.action = @selector(fire:);
			plain_item.visible = YES;
			plain_btn = plain_item.button;
			plain_wrap = plain_btn.superview;
			plain_parent = plain_wrap.superview;
			plain_win = plain_btn.window;
			tag_applet(plain_btn, @"plain");

			custom_item = [NSStatusBar.systemStatusBar statusItemWithLength:30];
			custom_item.autosaveName = @"FallbackCustom";
			custom_view = [[FallbackPlainView alloc]
			    initWithFrame:NSMakeRect(0, 0, 30, 22)];
			tag_applet(custom_view, @"custom");
			test_status_set_view(custom_item, custom_view);

			win_item = [NSStatusBar.systemStatusBar statusItemWithLength:30];
			win_item.autosaveName = @"FallbackWindowed";
			win_view = [[FallbackWindowView alloc]
			    initWithFrame:NSMakeRect(0, 0, 30, 22)];
			tag_applet(win_view, @"windowed");
			test_status_set_view(win_item, win_view);

			eph_item = [NSStatusBar.systemStatusBar statusItemWithLength:24];
			eph_item.autosaveName = @"FallbackEphemeral";
			eph_item.button.title = @"E";
			eph_item.visible = YES;

			test_pump_app_for(0.2);
			custom_parent = custom_view.superview;
			custom_win = custom_view.window;
			win_win = win_view.window;
			CHECK(plain_win && custom_win && win_win && plain_parent && custom_parent);
			plain_num = plain_win.windowNumber;
			custom_num = custom_win.windowNumber;
			win_num = win_win.windowNumber;
			CHECK(plain_num > 0 && custom_num > 0 && win_num > 0);
			CHECK(plain_win.isVisible && custom_win.isVisible && win_win.isVisible);

			reply = call("set", dir.UTF8String);
			CHECK(reply && !strncmp(reply, "PASS:", 5));
			st = call("verify", "");
			CHECK(strstr(st, "restricted=1,") != NULL);
			CHECK(strstr(st, "lifecycleItems=0,") != NULL);
			CHECK(strstr(st, "sourceContexts=0,") != NULL);
			CHECK(strstr(st, "nativeInputs=0,") != NULL);
			CHECK(parse_counter(st, "hosted") == 4);
			CHECK(parse_counter(st, "raster") == 4);
			CHECK(parse_counter(st, "retired") == 4);
			CHECK(mak4_hosted_panel_clear() == 1 && count_hosted_classes() == 0);

			CHECK(plain_win.windowNumber == -1 &&
			    custom_win.windowNumber == -1 && win_win.windowNumber == -1);
			CHECK(!test_server_has_window(plain_num) &&
			    !test_server_has_window(custom_num) &&
			    !test_server_has_window(win_num));
			CHECK(!object_getIvar(plain_item, fwindow_ivar) &&
			    !object_getIvar(custom_item, fwindow_ivar) &&
			    !object_getIvar(win_item, fwindow_ivar));
			CHECK(!plain_win.isVisible && !custom_win.isVisible);
			CHECKF(plain_win.contentView.subviews.count == 0,
			    "plain_win subviews=%s",
			    plain_win.contentView.subviews.description.UTF8String);
			CHECKF(custom_parent.subviews.count == 0,
			    "custom_parent subviews=%s",
			    custom_parent.subviews.description.UTF8String);
			CHECK(!plain_btn.window && !plain_wrap.superview &&
			    !custom_view.window && !custom_view.superview);
			CHECK(dispose_fn((__bridge void *)custom_item,
			    (__bridge void *)custom_win) == 1);
			CHECK(win_view.window == win_win && win_win.windowNumber == -1 &&
			    !test_server_has_window(win_num));

			scr = NSScreen.mainScreen ? NSScreen.mainScreen :
			    NSScreen.screens.firstObject;
			CHECK(scr != nil);
			scrf = scr.frame;
			sx = NSMaxX(scrf) + 4000.0;
			layout_cmd = [NSString stringWithFormat:@"%d %.0f %.0f 48 1",
			    getpid(), sx + 400.0, scrf.origin.y + 100.0];
			reply = call("remote-status-layout", layout_cmd.UTF8String);
			CHECK(reply && !strncmp(reply, "PASS:", 5));
			CHECK(test_pump_app_until(^BOOL {
				return ids[@"plain"] && ids[@"custom"] && ids[@"windowed"];
			}, 3.0));
			plain_id = [ids[@"plain"] unsignedLongLongValue];
			custom_id = [ids[@"custom"] unsignedLongLongValue];
			win_id = [ids[@"windowed"] unsignedLongLongValue];
			CHECK(plain_id && custom_id && win_id);

			slots_cmd = [NSString stringWithFormat:@"[%@,%@,%@]",
			    slot_json(plain_id, NSMakeRect(sx, scrf.origin.y + 100, 32, 48)),
			    slot_json(custom_id, NSMakeRect(sx + 40, scrf.origin.y + 100, 30, 48)),
			    slot_json(win_id, NSMakeRect(sx + 80, scrf.origin.y + 100, 30, 48))];
			reply = call("remote-layout", slots_cmd.UTF8String);
			CHECK(reply && !strncmp(reply, "PASS:", 5));

			before_actions = actions;
			cmd = [NSString stringWithFormat:@"%llu 1 16 24 1 0", plain_id];
			reply = call("remote-input", cmd.UTF8String);
			CHECK(reply && !strncmp(reply, "PASS:", 5) && actions == before_actions);
			CHECK(!plain_btn.isHighlighted && ![plain_btn.cell isHighlighted] &&
			    plain_wrap.layer.sublayers.count <= 1 &&
			    (!plain_wrap.layer.sublayers.count ||
			    plain_wrap.layer.sublayers[0] == plain_btn.layer));
			cmd = [NSString stringWithFormat:@"%llu 2 16 24 1.1 0", plain_id];
			reply = call("remote-input", cmd.UTF8String);
			CHECK(reply && !strncmp(reply, "PASS:", 5) && actions == before_actions + 1);

			menu = [[NSMenu alloc] initWithTitle:@"FallbackMenu"];
			[menu addItemWithTitle:@"One" action:nil keyEquivalent:@""];
			menu_del = [FallbackMenuDelegate new];
			menu.delegate = menu_del;
			plain_item.menu = menu;
			cmd = [NSString stringWithFormat:@"%llu 1 16 24 1.2 0", plain_id];
			reply = call("remote-input", cmd.UTF8String);
			CHECK(reply && !strncmp(reply, "PASS:", 5));
			CHECK(menu_del.opened && parse_counter(call("verify", ""), "presents") == 1);
			CHECK(count_hosted_classes() == 0 && !plain_btn.isHighlighted);
			plain_item.menu = nil;

			cmd = [NSString stringWithFormat:@"%llu 1 15 24 1.3 0", custom_id];
			reply = call("remote-input", cmd.UTF8String);
			CHECK(reply && !strncmp(reply, "PASS:", 5) && custom_view.clicks == 1);
			cmd = [NSString stringWithFormat:@"%llu 1 15 24 1.4 0", win_id];
			reply = call("remote-input", cmd.UTF8String);
			CHECK(reply && !strncmp(reply, "PASS:", 5) && win_view.clicks == 1);

			[NSStatusBar.systemStatusBar removeStatusItem:eph_item];
			eph_item = nil;
			reply = call("refresh", "");
			CHECK(reply && parse_counter(reply, "hosted") == 3 &&
			    parse_counter(reply, "retired") == 3);

			reply = call("restore", "");
			CHECK(reply && !strncmp(reply, "PASS:", 5));
			st = call("verify", "");
			CHECK(parse_counter(st, "hosted") == 0 &&
			    parse_counter(st, "retired") == 0 &&
			    strstr(st, "observers=0,") != NULL);
			CHECK(plain_win.windowNumber > 0 && custom_win.windowNumber > 0 &&
			    win_win.windowNumber > 0);
			CHECK(object_getIvar(plain_item, fwindow_ivar) == plain_win &&
			    object_getIvar(custom_item, fwindow_ivar) == custom_win &&
			    object_getIvar(win_item, fwindow_ivar) == win_win);
			CHECK(plain_btn.window == plain_win &&
			    plain_wrap.superview == plain_parent &&
			    custom_view.window == custom_win &&
			    custom_view.superview == custom_parent &&
			    win_view.window == win_win);

			puts("PASS: windowless status hosting retires fallback owners, "
			     "disposes native backings, dispatches single-highlight input and "
			     "menus, and restores native windows cleanly");
			rc = 0;
		} @finally {
			if (call)
				call("restore", "");
			if (plain_btn)
				tag_applet(plain_btn, nil);
			if (custom_view)
				tag_applet(custom_view, nil);
			if (win_view)
				tag_applet(win_view, nil);
			if (plain_item)
				[NSStatusBar.systemStatusBar removeStatusItem:plain_item];
			if (custom_item)
				[NSStatusBar.systemStatusBar removeStatusItem:custom_item];
			if (win_item)
				[NSStatusBar.systemStatusBar removeStatusItem:win_item];
			if (eph_item)
				[NSStatusBar.systemStatusBar removeStatusItem:eph_item];
			if (tray_obs)
				[NSDistributedNotificationCenter.defaultCenter
				    removeObserver:tray_obs];
			if (dir)
				[NSFileManager.defaultManager removeItemAtPath:dir error:nil];
			if (lib)
				dlclose(lib);
		}
		return rc;
	}
}
