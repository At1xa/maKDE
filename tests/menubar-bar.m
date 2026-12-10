#define TEST_APPKIT
#define CHECK(e) do { if (!(e)) @throw [NSException exceptionWithName:@"test" reason:@#e userInfo:nil]; } while (0)
#include "helpers.h"
#include <dlfcn.h>
#import <QuartzCore/QuartzCore.h>
#include <objc/message.h>

typedef const char *(*Call)(const char *, const char *);
static NSDictionary *publication;
static unsigned actions, sent, delivered, publications;
static id sender;

@interface MenuAction : NSObject
- (void)invoke:(id)item;
@end
@implementation MenuAction
- (void)invoke:(id)item { sender = item; actions++; }
@end

@interface HiddenFirstDelegate : NSObject <NSMenuDelegate>
@property NSUInteger updates;
@end
@implementation HiddenFirstDelegate
- (void)menuNeedsUpdate:(NSMenu *)menu
{
	self.updates++;
	if (menu.numberOfItems > 0)
		[menu itemAtIndex:0].hidden = YES;
}
@end

static CFDataRef
receive(CFMessagePortRef port, SInt32 message, CFDataRef data, void *context)
{
	NSDictionary *envelope;

	(void)port; (void)context;
	if (message == 4) {
		envelope = [NSJSONSerialization JSONObjectWithData:
		    (__bridge NSData *)data options:0 error:nil];
		if ([envelope[@"kind"] isEqual:@"menu"]) {
			publications++;
			publication = [NSJSONSerialization JSONObjectWithData:
			    [envelope[@"message"] dataUsingEncoding:NSUTF8StringEncoding]
			    options:0 error:nil];
		}
	}
	return NULL;
}

static void
drain(void)
{
	__block BOOL done = NO;
	dispatch_async(dispatch_get_main_queue(), ^{ done = YES; });
	CHECK(test_pump_runloop_until(^BOOL { return done; }, 2));
}

static Call
variant(NSString *source, const char *dir, const char *tag)
{
	const char prefix[] = "MAK4MenuView_";
	NSMutableData *bytes = [[NSData dataWithContentsOfFile:source] mutableCopy];
	unsigned char *text = bytes.mutableBytes;
	NSUInteger i, patched = 0;
	NSString *path;
	NSTask *sign;
	void *image;

	CHECK(bytes);
	for (i = 0; i + sizeof(prefix) <= bytes.length; i++)
		if (!memcmp(text + i, prefix, sizeof(prefix) - 1)) {
			memcpy(text + i + sizeof(prefix) - 5, tag, 3);
			patched++;
		}
	CHECK(patched);
	path = [@(dir) stringByAppendingPathComponent:[NSString stringWithFormat:@"%s.dylib", tag]];
	CHECK([bytes writeToFile:path atomically:YES]);
	sign = [NSTask new];
	sign.executableURL = [NSURL fileURLWithPath:@"/usr/bin/codesign"];
	sign.arguments = @[@"--force", @"--sign", @"-", path];
	CHECK([sign launchAndReturnError:nil]);
	[sign waitUntilExit];
	CHECK(sign.terminationStatus == 0);
	image = dlopen(path.fileSystemRepresentation, RTLD_NOW | RTLD_LOCAL);
	CHECK(image);
	return (Call)dlsym(image, "mak4_menubar_bar_call");
}

static void
set(Call call, const char *dir, NSString *stem)
{
	NSString *port = [NSString stringWithFormat:@"org.mak4.menu.%@.%d", stem, getpid()];
	const char *reply;

	CHECK(call);
	reply = call("set", dir);
	if (strncmp(reply, "PASS:", 5))
		fprintf(stderr, "%s set: %s", stem.UTF8String, reply);
	CHECK(!strncmp(reply, "PASS:", 5));
	[NSNotificationCenter.defaultCenter
	    postNotificationName:NSApplicationDidBecomeActiveNotification object:NSApp];
	CHECK(test_pump_runloop_until(^BOOL {
		return [[[publication[@"surfaces"] firstObject] objectForKey:@"port"] isEqual:port];
	}, 2));
	CHECK(strstr(call("verify", ""), "nativeTitlesRetired=1") &&
	    strstr(call("verify", ""), "nativeTitleWindows=0"));
}

static BOOL
layer_has_popup_material(CALayer *layer)
{
	if (!layer)
		return NO;
	if ([layer.name isEqualToString:@"mak4.popup.backdrop"] ||
	    [layer.name isEqualToString:@"mak4.popup.fill"])
		return YES;
	for (CALayer *sub in layer.sublayers)
		if (layer_has_popup_material(sub))
			return YES;
	return NO;
}

static BOOL
view_has_popup_material(NSView *view)
{
	if (!view)
		return NO;
	if (layer_has_popup_material(view.layer))
		return YES;
	for (NSView *sub in view.subviews)
		if (view_has_popup_material(sub))
			return YES;
	return NO;
}

static BOOL
popup_window_has_material(NSWindow *popup)
{
	NSMutableArray<NSWindow *> *wins = [NSMutableArray array];
	Class glassWinCls = NSClassFromString(@"AppKit._NSGlassEffectWindow");
	SEL proxiedSel = sel_registerName("_orderingProxiedWindow");

	if (!popup)
		return NO;
	[wins addObject:popup];
	for (NSWindow *child in popup.childWindows) {
		if (![wins containsObject:child])
			[wins addObject:child];
	}
	for (NSWindow *w in NSApp.windows) {
		if (glassWinCls && [w isKindOfClass:glassWinCls] &&
		    [w respondsToSelector:proxiedSel]) {
			id proxied = ((id (*)(id, SEL))objc_msgSend)(w, proxiedSel);
			if (proxied == popup && ![wins containsObject:w])
				[wins addObject:w];
		}
	}
	for (NSWindow *w in wins) {
		NSView *root = w.contentView.superview ?: w.contentView;
		if (view_has_popup_material(root))
			return YES;
	}
	return NO;
}

static BOOL
open_and_measure_popup(Call call, NSNumber *identity, long index,
    CGFloat *outMaxY, BOOL *outNativeGlass)
{
	__block NSMenu *tracked = nil;
	__block BOOL captured = NO, ended = NO, hasOwnedMaterial = NO;
	__block CGFloat measured = NAN;
	CFAbsoluteTime started = CFAbsoluteTimeGetCurrent();
	id beginObs = nil, endObs = nil;
	NSTimer *timer = nil;
	NSString *command;

	beginObs = [NSNotificationCenter.defaultCenter
	    addObserverForName:NSMenuDidBeginTrackingNotification object:nil
	    queue:nil usingBlock:^(NSNotification *n) {
		tracked = n.object;
	}];
	endObs = [NSNotificationCenter.defaultCenter
	    addObserverForName:NSMenuDidEndTrackingNotification object:nil
	    queue:nil usingBlock:^(NSNotification *n) {
		(void)n;
		ended = YES;
	}];
	@try {
		timer = [NSTimer timerWithTimeInterval:0.02 repeats:YES
		    block:^(NSTimer *t) {
			(void)t;
			if (!captured) {
				for (NSWindow *w in NSApp.windows) {
					if (w.visible &&
					    [NSStringFromClass(w.class)
					        isEqualToString:
					            @"NSPopupMenuWindow"]) {
						measured = NSMaxY(w.frame);
						hasOwnedMaterial =
						    popup_window_has_material(w);
						captured = YES;
						break;
					}
				}
			}
			if (tracked && (captured ||
			    CFAbsoluteTimeGetCurrent() - started > 1.5))
				[tracked cancelTrackingWithoutAnimation];
		}];
		[NSRunLoop.mainRunLoop addTimer:timer
		    forMode:NSRunLoopCommonModes];
		command = [NSString stringWithFormat:@"%@ %ld %.6f", identity,
		    index, NSProcessInfo.processInfo.systemUptime];
		if (strcmp(call("remote-open", command.UTF8String),
		    "PASS: menu opening.\n"))
			return NO;
		if (!test_pump_runloop_until(^BOOL {
			return captured && ended;
		}, 2.0))
			return NO;
	} @finally {
		[timer invalidate];
		[NSNotificationCenter.defaultCenter removeObserver:beginObs];
		[NSNotificationCenter.defaultCenter removeObserver:endObs];
	}
	*outMaxY = measured;
	if (outNativeGlass)
		*outNativeGlass = !hasOwnedMaterial;
	return captured && ended;
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		NSString *channel, *command;
		char dir[PATH_MAX] = "";
		NSMenu *menu;
		NSMenuItem *action, *disabled;
		MenuAction *target;
		NSSet *windows;
		NSDictionary *surface;
		NSArray *titles;
		NSNumber *identity;
		CFMessagePortRef host = NULL;
		CFRunLoopSourceRef source = NULL;
		Call first = NULL, second = NULL, third = NULL;
		id will, did, published;
		int result = 1;

		if (argc != 2) return 2;
		test_app_init(0);
		channel = [NSString stringWithFormat:@"menu-owner-%d", getpid()];
		setenv("MAK4_PANEL_CHANNEL", channel.UTF8String, 1);
		menu = [NSMenu new];
		menu.autoenablesItems = NO;
		target = [MenuAction new];
		[menu addItemWithTitle:@"Application" action:nil keyEquivalent:@""];
		action = [menu addItemWithTitle:@"Action" action:@selector(invoke:) keyEquivalent:@""];
		action.target = target;
		disabled = [menu addItemWithTitle:@"Disabled" action:@selector(invoke:) keyEquivalent:@""];
		disabled.target = target;
		disabled.enabled = NO;
		NSApp.mainMenu = menu;
		windows = [NSSet setWithArray:NSApp.windows];
		will = [NSNotificationCenter.defaultCenter
		    addObserverForName:NSMenuWillSendActionNotification object:nil queue:nil
		    usingBlock:^(NSNotification *n) { (void)n; sent++; }];
		did = [NSNotificationCenter.defaultCenter
		    addObserverForName:NSMenuDidSendActionNotification object:nil queue:nil
		    usingBlock:^(NSNotification *n) { (void)n; delivered++; }];
		published = [NSDistributedNotificationCenter.defaultCenter
		    addObserverForName:[@"org.mak4.panel.menu-surfaces." stringByAppendingString:channel]
		    object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note) {
			publications++;
			publication = [NSJSONSerialization JSONObjectWithData:
			    [note.object dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil];
		}];
		@try {
			host = CFMessagePortCreateLocal(NULL, (__bridge CFStringRef)
			    [@"org.mak4.panel.host." stringByAppendingString:channel], receive, NULL, NULL);
			CHECK(host);
			source = CFMessagePortCreateRunLoopSource(NULL, host, 0);
			CHECK(source);
			CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopDefaultMode);
			test_mkdtemp(dir, sizeof(dir), "mak4-mbar");
			test_write_bar_json(@(dir), @{@"integrated": @YES, @"thickness": @48, @"clock": @NO});
			first = (Call)dlsym(dlopen(argv[1], RTLD_NOW | RTLD_LOCAL), "mak4_menubar_bar_call");
			set(first, dir, @"menubar-bar");
			CHECK([publication[@"pid"] intValue] == getpid());
			surface = [publication[@"surfaces"] firstObject];
			titles = surface[@"titles"];
			CHECK(titles.count == 3 && [titles[1][@"title"] isEqual:@"Action"] &&
			    [titles[2][@"title"] isEqual:@"Disabled"] &&
			    [titles[1][@"enabled"] boolValue] && ![titles[2][@"enabled"] boolValue] &&
			    [surface[@"height"] doubleValue] == 48 && [surface[@"open"] intValue] == -1 &&
			    [surface[@"window"] unsignedIntValue] > 0);
			identity = surface[@"window"];
			CHECK([[NSSet setWithArray:NSApp.windows] isSubsetOfSet:windows]);
			CHECK(!strncmp(first("remote-layout", test_json_str(@[@{@"window": identity,
			    @"frame": @"{{0, 852}, {300, 48}}", @"popup": @852}]).UTF8String), "PASS:", 5));
			command = [NSString stringWithFormat:@"%@ 1 %.6f", identity,
			    NSProcessInfo.processInfo.systemUptime];
			CHECK(!strcmp(first("remote-open", command.UTF8String), "PASS: menu opening.\n"));
			CHECK(test_pump_runloop_until(^BOOL { return actions == 1; }, 2));
			CHECK(sender == action && sent == 1 && delivered == 1);
			command = [NSString stringWithFormat:@"%@ 2 %.6f", identity,
			    NSProcessInfo.processInfo.systemUptime];
			first("remote-open", command.UTF8String);
			drain();
			CHECK(actions == 1 && !strcmp(first("remote-open", "0 1 0"),
			    "ERROR: no such menu source.\n"));
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
			drain();
			publications = 0;
			action.title = @"Changed";
			CHECK(test_pump_runloop_until(^BOOL {
				return [[publication[@"surfaces"] firstObject][@"titles"][1][@"title"]
				    isEqual:@"Changed"];
			}, 2));
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
			drain();
			CHECK(publications == 1);
			CHECK([[[publication[@"surfaces"] firstObject] objectForKey:@"window"] isEqual:identity]);
			[NSDistributedNotificationCenter.defaultCenter
			    postNotificationName:@"org.mak4.panel.overview"
			    object:@"1" userInfo:nil deliverImmediately:YES];
			CHECK(test_pump_runloop_until(^BOOL {
				return strstr(first("verify", ""), "overview=1") != NULL;
			}, 2));
			[NSDistributedNotificationCenter.defaultCenter
			    postNotificationName:@"org.mak4.panel.overview"
			    object:@"0" userInfo:nil deliverImmediately:YES];
			CHECK(test_pump_runloop_until(^BOOL {
				return strstr(first("verify", ""), "overview=0") != NULL;
			}, 2));
			CHECK(strstr(first("verify", ""), "nativeTitlesRetired=1") &&
			    strstr(first("verify", ""), "nativeTitleWindows=0"));
			CHECK([[[publication[@"surfaces"] firstObject]
			    objectForKey:@"titles"] count] == 3);
			publication = nil;
			second = variant(@(argv[1]), dir, "_vB");
			set(second, dir, @"_vB");
			CHECK(!strcmp(first("remote-open", command.UTF8String), "ERROR: no such menu source.\n"));
			publication = nil;
			third = variant(@(argv[1]), dir, "_vC");
			set(third, dir, @"_vC");
			CHECK(!strcmp(second("remote-open", command.UTF8String), "ERROR: no such menu source.\n"));
			CHECK([[NSSet setWithArray:NSApp.windows] isSubsetOfSet:windows]);
			{
				HiddenFirstDelegate *hiddenDelegate =
				    [HiddenFirstDelegate new];
				NSMenu *appSub = [[NSMenu alloc] initWithTitle:@"Application"];
				NSMenu *fileSub = [[NSMenu alloc] initWithTitle:@"File"];
				NSMenuItem *fileItem;
				NSRect scr = NSScreen.mainScreen.frame;
				CGFloat edge = NSMaxY(scr) - 48.0;
				CGFloat appMaxY = NAN, fileMaxY = NAN;
				BOOL appNativeGlass = NO, fileNativeGlass = NO;
				NSString *port = [NSString
				    stringWithFormat:@"org.mak4.menu._vC.%d",
				    getpid()];

				[appSub addItemWithTitle:@"About" action:nil keyEquivalent:@""];
				[appSub addItemWithTitle:@"Quit" action:nil keyEquivalent:@""];
				menu.itemArray[0].submenu = appSub;
				[fileSub addItemWithTitle:@"HiddenHeader" action:nil keyEquivalent:@""];
				[fileSub addItemWithTitle:@"Open" action:nil keyEquivalent:@""];
				fileSub.delegate = hiddenDelegate;
				fileItem = [menu addItemWithTitle:@"File" action:nil keyEquivalent:@""];
				fileItem.submenu = fileSub;
				CHECK(test_pump_runloop_until(^BOOL {
					NSDictionary *s = [publication[@"surfaces"] firstObject];
					NSArray *t = s[@"titles"];
					return [s[@"port"] isEqual:port] &&
					    t.count == 4 &&
					    [t[3][@"title"] isEqual:@"File"];
				}, 2));
				drain();
				identity = [publication[@"surfaces"] firstObject][@"window"];
				CHECK(!strncmp(third("remote-layout",
				    test_json_str(@[@{@"window": identity,
				        @"frame": [NSString stringWithFormat:
				            @"{{%.0f, %.0f}, {300, 48}}",
				            NSMinX(scr), edge],
				        @"popup": @(edge)}]).UTF8String), "PASS:", 5));
				CHECK(open_and_measure_popup(third, identity, 0, &appMaxY,
				    &appNativeGlass));
				CHECK(open_and_measure_popup(third, identity, 3, &fileMaxY,
				    &fileNativeGlass));
				CHECK(appNativeGlass && fileNativeGlass);
				CHECK(fabs(appMaxY - edge) < 0.5 &&
				    fabs(fileMaxY - edge) < 0.5 &&
				    fabs(appMaxY - fileMaxY) < 0.5 &&
				    hiddenDelegate.updates >= 1);
				{
					NSMenu *helpSub = [[NSMenu alloc] initWithTitle:@"Help"];
					NSMenuItem *helpItem;
					CGFloat helpMaxY = NAN, emptyMaxY = NAN;
					__block NSMenu *openedDisplay = nil;
					__block BOOL seenSearchView = NO;
					id helpBeginObs;

					[helpSub addItemWithTitle:@"Guide" action:nil keyEquivalent:@""];
					helpItem = [menu addItemWithTitle:@"Help" action:nil keyEquivalent:@""];
					helpItem.submenu = helpSub;
					NSApp.helpMenu = helpSub;
					CHECK(test_pump_runloop_until(^BOOL {
						NSArray *t = [publication[@"surfaces"] firstObject][@"titles"];
						return t.count == 5 && [t[4][@"title"] isEqual:@"Help"];
					}, 2));
					drain();
					helpBeginObs = [NSNotificationCenter.defaultCenter
					    addObserverForName:NSMenuDidBeginTrackingNotification object:nil
					    queue:nil usingBlock:^(NSNotification *n) {
						NSMenu *m = n.object;
						openedDisplay = m;
						if (m.numberOfItems > 0 && [m itemAtIndex:0].view != nil)
							seenSearchView = YES;
					}];
					@try {
						CHECK(open_and_measure_popup(third, identity, 4, &helpMaxY, NULL));
						CHECK(fabs(helpMaxY - edge) < 0.5);
						CHECK(NSApp.helpMenu == helpSub);
						if ([openedDisplay respondsToSelector:@selector(_nextMenu)]) {
							id nx = ((id (*)(id, SEL))objc_msgSend)(openedDisplay, sel_registerName("_nextMenu"));
							CHECK(!nx || nx == helpSub);
						}
						CHECK(seenSearchView || helpSub.numberOfItems == 1);
						[helpSub removeAllItems];
						openedDisplay = nil;
						CHECK(open_and_measure_popup(third, identity, 4, &emptyMaxY, NULL));
						CHECK(fabs(emptyMaxY - edge) < 0.5);
						CHECK(NSApp.helpMenu == helpSub);
					} @finally {
						[NSNotificationCenter.defaultCenter removeObserver:helpBeginObs];
						[menu removeItem:helpItem];
						NSApp.helpMenu = nil;
					}
				}
			}
			{
				NSMenu *savedMenu = NSApp.mainMenu;
				NSMenu *titleMenu = [NSMenu new];
				NSMenuItem *appItem, *shellItem, *viewItem;
				NSMenuItem *customItem, *attrSubItem;
				NSMenuItem *attrOnlyItem, *attrEmptySubItem;
				NSMenu *appSub, *shellSub, *viewSub, *customSub;
				NSMenu *attrSub, *attrEmptySub, *nestedSub;
				NSString *appName = NSRunningApplication
				    .currentApplication.localizedName;
				NSArray *t;

				if (!appName.length)
					appName = NSProcessInfo.processInfo.processName;
				NSApp.mainMenu = titleMenu;
				appItem = [[NSMenuItem alloc] init];
				appSub = [[NSMenu alloc] initWithTitle:@"Apple"];
				appItem.submenu = appSub;
				[titleMenu addItem:appItem];
				shellItem = [[NSMenuItem alloc] init];
				shellSub = [[NSMenu alloc] initWithTitle:@"Shell"];
				shellItem.submenu = shellSub;
				[titleMenu addItem:shellItem];
				viewItem = [[NSMenuItem alloc]
				    initWithTitle:@"Placeholder"
				    action:nil keyEquivalent:@""];
				viewSub = [[NSMenu alloc] initWithTitle:@"View"];
				viewItem.submenu = viewSub;
				[titleMenu addItem:viewItem];
				customItem = [[NSMenuItem alloc]
				    initWithTitle:@"Custom"
				    action:nil keyEquivalent:@""];
				customSub = [[NSMenu alloc] initWithTitle:@""];
				customItem.submenu = customSub;
				[titleMenu addItem:customItem];
				attrSubItem = [[NSMenuItem alloc]
				    initWithTitle:@"PlaceholderAttr"
				    action:nil keyEquivalent:@""];
				attrSubItem.attributedTitle =
				    [[NSAttributedString alloc]
				        initWithString:@"AttrOverridden"];
				attrSub = [[NSMenu alloc]
				    initWithTitle:@"AttrSubTitle"];
				attrSubItem.submenu = attrSub;
				[titleMenu addItem:attrSubItem];
				attrOnlyItem = [[NSMenuItem alloc]
				    initWithTitle:@"PlainFallback"
				    action:nil keyEquivalent:@""];
				attrOnlyItem.attributedTitle =
				    [[NSAttributedString alloc]
				        initWithString:@"AttrOnly"];
				[titleMenu addItem:attrOnlyItem];
				attrEmptySubItem = [[NSMenuItem alloc]
				    initWithTitle:@"PlainFallback2"
				    action:nil keyEquivalent:@""];
				attrEmptySubItem.attributedTitle =
				    [[NSAttributedString alloc]
				        initWithString:@"AttrEmptySub"];
				attrEmptySub = [[NSMenu alloc] initWithTitle:@""];
				attrEmptySubItem.submenu = attrEmptySub;
				[titleMenu addItem:attrEmptySubItem];
				CHECK(test_pump_runloop_until(^BOOL {
					return [[publication[@"surfaces"] firstObject]
					    [@"titles"] count] == 7;
				}, 2));
				t = [publication[@"surfaces"] firstObject][@"titles"];
				CHECK(![t[0][@"title"] isEqual:@"NSMenuItem"] &&
				    ![t[0][@"title"] isEqual:@"Apple"] &&
				    [t[0][@"title"] isEqual:appName] &&
				    [t[1][@"title"] isEqual:@"Shell"] &&
				    [t[2][@"title"] isEqual:@"View"] &&
				    [t[3][@"title"] isEqual:@"Custom"] &&
				    [t[4][@"title"] isEqual:@"AttrSubTitle"] &&
				    [t[5][@"title"] isEqual:@"AttrOnly"] &&
				    [t[6][@"title"] isEqual:@"AttrEmptySub"]);
				CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
				drain();
				publications = 0;
				shellItem.submenu.title = @"Terminal";
				CHECK(test_pump_runloop_until(^BOOL {
					return [[publication[@"surfaces"] firstObject]
					    [@"titles"][1][@"title"] isEqual:@"Terminal"];
				}, 2));
				CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
				drain();
				CHECK(publications == 1);
				nestedSub = [[NSMenu alloc] initWithTitle:@"Nested"];
				nestedSub.title = @"NestedChanged";
				CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
				drain();
				CHECK(publications == 1);
				appItem.hidden = YES;
				CHECK(test_pump_runloop_until(^BOOL {
					return [[publication[@"surfaces"] firstObject]
					    [@"titles"] count] == 6;
				}, 2));
				t = [publication[@"surfaces"] firstObject][@"titles"];
				CHECK([t[0][@"title"] isEqual:appName] &&
				    [t[1][@"title"] isEqual:@"View"]);
				appItem.hidden = NO;
				CHECK(test_pump_runloop_until(^BOOL {
					return [[publication[@"surfaces"] firstObject]
					    [@"titles"] count] == 7;
				}, 2));
				t = [publication[@"surfaces"] firstObject][@"titles"];
				CHECK([t[0][@"title"] isEqual:appName] &&
				    [t[1][@"title"] isEqual:@"Terminal"]);
				NSApp.mainMenu = savedMenu;
			}
			third("restore", "");
			CHECK(!strcmp(third("remote-open", command.UTF8String), "ERROR: no such menu source.\n"));
			CHECK(test_pump_runloop_until(^BOOL {
				return [publication[@"end"] intValue] == -1 &&
				    [publication[@"surfaces"] count] == 0;
			}, 2));
			CHECK(NSApp.mainMenu == menu && actions == 1);
			for (NSWindow *w in NSApp.windows)
				CHECK([windows containsObject:w] || !w.visible);
			puts("PASS: windowless menu owner publishes titles, routes host actions, rejects disabled/stale sources, handles overview transitions, aligns global submenus and restores cleanly");
			result = 0;
		} @catch (NSException *error) {
			fprintf(stderr, "FAIL: %s\n", error.reason.UTF8String);
		} @finally {
			if (third) third("restore", "");
			if (second) second("restore", "");
			if (first) first("restore", "");
			[NSNotificationCenter.defaultCenter removeObserver:will];
			[NSNotificationCenter.defaultCenter removeObserver:did];
			[NSDistributedNotificationCenter.defaultCenter removeObserver:published];
			if (source) {
				CFRunLoopRemoveSource(CFRunLoopGetMain(), source, kCFRunLoopDefaultMode);
				CFRelease(source);
			}
			if (host) { CFMessagePortInvalidate(host); CFRelease(host); }
			if (dir[0]) test_rmtree(dir);
		}
		return result;
	}
}
