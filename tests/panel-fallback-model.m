#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#import <mach/mach.h>
#include <math.h>
#include <stdlib.h>
#include <unistd.h>

#import "../src/panel/ax-menu-view.h"
#import "../src/panel/panel-host.h"
#import "../src/panel/remote-view.h"
#import "../src/panel/tray-layout.h"
#include "../src/menubar/remote.h"
#include "../src/menubar/status-pixels.h"
#include "../src/panel/menu-query.h"
#include "check.h"

static NSArray *fixtureItems;
static unsigned titleReads, enabledReads, geometryReads;

@interface RevealNoticeFixture : MAK4PanelHost
@property NSUInteger measures, signals;
@property uint64_t signaledSpace;
@end

@implementation RevealNoticeFixture
- (void)scheduleRevealMeasure { _measures++; }
- (void)revealSpace:(uint64_t)space { _signals++; _signaledSpace = space; }
@end

static AXError
fixtureAttribute(AXUIElementRef element, CFStringRef attribute, CFTypeRef *value)
{
	id result = nil;

	if (CFEqual(attribute, kAXMenuBarAttribute))
		result = @{};
	else if (CFEqual(attribute, kAXChildrenAttribute))
		result = fixtureItems;
	else if (CFEqual(attribute, kAXTitleAttribute)) {
		titleReads++;
		result = [(__bridge NSDictionary *)element objectForKey:@"title"];
	} else if (CFEqual(attribute, kAXEnabledAttribute)) {
		enabledReads++;
		result = [(__bridge NSDictionary *)element objectForKey:@"enabled"];
	} else if (CFEqual(attribute, kAXPositionAttribute) ||
	    CFEqual(attribute, kAXSizeAttribute))
		geometryReads++;
	*value = result ? CFRetain((__bridge CFTypeRef)result) : NULL;
	return result ? kAXErrorSuccess : kAXErrorAttributeUnsupported;
}

int
main(void)
{
	@autoreleasepool {
		RevealNoticeFixture *notices;
		pid_t front;
		double width = 0;
		NSArray *ordered, *windows, *queried, *items, *copies;
		NSMutableArray *keyboardGroups;
		MAK4AXMenuView *view, *other;
		AXUIElementRef app;
		NSRect first, second, copied;
		MAK4PanelHost *host;
		NSNumber *pid;
		NSString *metadata;
		mach_port_t port = MACH_PORT_NULL;
		IOSurfaceRef surface;
		NSDictionary *cache;
		id pixels;
		MAK4RemoteSurfaceView *slot;
		NSTask *background;
		BOOL launched;
		BOOL stops[] = {NO, YES};

		mak4_panel_host_ax_copy = fixtureAttribute;
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];

		notices = [[RevealNoticeFixture alloc] initWithRoot:@"/tmp"
		    configuration:@{@"integrated": @YES}];
		front = NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier;
		[notices menuChanged:[NSString stringWithFormat:@"%d 400", front]];
		[notices menuChanged:[NSString stringWithFormat:@"%d 400", front]];
		check_that(notices.measures == 1,
		    "Unchanged menu bounds do not schedule a full measure");
		[notices menuChanged:[NSString stringWithFormat:@"%d 400 0.37 716", front]];
		check_that(notices.signals == 0,
		    "Obsolete reveal amounts are rejected");
		[notices menuChanged:[NSString stringWithFormat:@"%d r717", front]];
		check_that(notices.measures == 1 && notices.signals == 0,
		    "Retired owner reveal notices cannot wake the host");
		[notices menuChanged:[NSString stringWithFormat:@"%d r718", front]];
		check_that(notices.measures == 1 && notices.signals == 0,
		    "Retired owner wake-ups cannot change menu bounds or measure layout");
		[notices menuChanged:[NSString stringWithFormat:@"%d r-1", front]];
		check_that(notices.signals == 0,
		    "Malformed reveal identity cannot wake the host");
		[notices menuChanged:[NSString stringWithFormat:@"%d 410", front]];
		check_that(notices.measures == 2,
		    "A changed title width still schedules layout");

		ordered = mak4_tray_layout(@[
			@{@"pid": @10, @"surfaces": @[@{@"window": @1, @"x": @-20, @"width": @20, @"height": @48, @"length": @20}]},
			@{@"pid": @20, @"surfaces": @[
				@{@"window": @2, @"x": @-30, @"width": @30, @"height": @48, @"length": @22, @"applet": @"wifi"},
				@{@"window": @3, @"x": @-60, @"width": @30, @"height": @48, @"length": @22, @"applet": @"controlcenter", @"port": @"fixture"},
				@"malformed"]}], 48, &width);
		check_that(ordered.count == 3 && width == 86 &&
		    [ordered[2][@"x"] doubleValue] == -22 &&
		    [ordered[2][@"width"] doubleValue] == 22 &&
		    [ordered[0][@"x"] doubleValue] == -54 &&
		    [ordered[1][@"x"] doubleValue] == -84 &&
		    [ordered[0][@"width"] doubleValue] == 30 &&
		    [ordered[1][@"width"] doubleValue] == 30,
		    "Every owner's items take Plasma's tray cells; Control Centre's expander is nearest the clock");
		check_that([ordered[2][@"pid"] intValue] == 20 &&
		    [ordered[2][@"window"] intValue] == 3 &&
		    [ordered[2][@"port"] isEqual:@"fixture"],
		    "Reordered slots retain their owner and input destination");

		ordered = mak4_tray_layout(@[@{@"pid": @20,
		    @"surfaces": @[@{@"window": @4, @"length": @38, @"height": @48}]}],
		    48, &width);
		check_that(width == 42 && [ordered[0][@"width"] doubleValue] == 38,
		    "Content wider than a cell expands its column");

		ordered = mak4_tray_layout(@[
			@{@"pid": @10, @"surfaces": @[
				@{@"window": @50, @"length": @22},
				@{@"window": @7, @"length": @22, @"position": @300},
				@{@"window": @60, @"sequence": @5, @"length": @22}]},
			@{@"pid": @20, @"surfaces": @[
				@{@"window": @8, @"length": @22, @"position": @451},
				@{@"window": @9, @"length": @22, @"position": @158},
				@{@"window": @40, @"length": @22}]}], 48, &width);
		windows = [ordered valueForKey:@"window"];
		check_that([windows isEqual:@[@9, @7, @8, @60, @40, @50]] &&
		    [ordered[0][@"x"] doubleValue] == -32 &&
		    [ordered[5][@"x"] doubleValue] == -182,
		    "Items of every owner follow Apple's saved positions, then unsaved items oldest first, a hosted one by its own identity");

		ordered = mak4_tray_layout(@[], 48, &width);
		check_that(ordered.count == 0 && width == 0,
		    "An empty tray takes no width");
		ordered = mak4_tray_layout(@[
			@{@"pid": @20, @"surfaces": @[@{@"window": @8, @"length": @22}]},
			@{@"pid": @10, @"surfaces": @[@{@"window": @8, @"length": @22}]}],
		    48, &width);
		check_that([ordered[0][@"pid"] intValue] == 20 &&
		    [ordered[1][@"pid"] intValue] == 10,
		    "Equal unsaved identities retain owner arrival order");
		ordered = mak4_tray_layout(@[@{@"pid": @20,
		    @"surfaces": @[@{@"window": @4, @"width": @38}]}], 48, &width);
		check_that(!ordered.count && !width,
		    "Obsolete metadata without content length is rejected");

		keyboardGroups = [NSMutableArray new];
		mak4_tray_add_keyboard(keyboardGroups, 0);
		check_that(!keyboardGroups.count,
		    "Keyboard tray item is not produced when only one layout is available");
		mak4_tray_add_keyboard(keyboardGroups, 1);
		check_that(keyboardGroups.count == 1 &&
		    [keyboardGroups[0][@"surfaces"][0][@"applet"] isEqual:@"keyboard"],
		    "Keyboard tray item is produced when multiple layouts are available");
		mak4_tray_add_keyboard(keyboardGroups, 1);
		check_that(keyboardGroups.count == 1,
		    "Keyboard tray item is not duplicated when already present");

		fixtureItems = @[
			@{@"title": @"Apple", @"enabled": @YES},
			@{@"title": @"File", @"enabled": @YES},
			@{@"title": @"Edit", @"enabled": @NO}
		];
		view = [[MAK4AXMenuView alloc] initWithFrame:NSMakeRect(0, 0, 800, 48)];
		view.font = [NSFont menuBarFontOfSize:14];
		view.contentLeft = 10;
		app = AXUIElementCreateApplication(getpid());
		queried = CFBridgingRelease(mak4_menu_query_items(app, fixtureAttribute));
		CFRelease(app);
		[view showItems:queried];
		items = [view valueForKey:@"_items"];
		check_that(items.count == 2 &&
		    [items[0][@"title"] isEqual:@"File"] &&
		    [items[1][@"title"] isEqual:@"Edit"],
		    "Fallback keeps application menu order and excludes the Apple menu");
		check_that([items[0][@"enabled"] boolValue] &&
		    ![items[1][@"enabled"] boolValue],
		    "Fallback preserves native enabled states");
		first = [items[0][@"rect"] rectValue];
		second = [items[1][@"rect"] rectValue];
		check_that(first.origin.x == 10 && first.size.height == 48 &&
		    first.size.width == ceil([@"File" sizeWithAttributes:@{NSFontAttributeName: view.font}].width) + 12 &&
		    second.origin.x == NSMaxX(first) && view.menuEnd == NSMaxX(second),
		    "Fallback uses its own font metrics, margins and contiguous hitboxes");
		check_that(titleReads == 3 && enabledReads == 3 && geometryReads == 0,
		    "Fallback reads title and state without native geometry IPC");

		other = [[MAK4AXMenuView alloc] initWithFrame:NSMakeRect(0, 0, 800, 32)];
		other.font = [NSFont menuBarFontOfSize:18];
		other.contentLeft = 24;
		[other showItems:view.menuItems];
		copies = other.menuItems;
		copied = [copies[0][@"rect"] rectValue];
		check_that(titleReads == 3 && enabledReads == 3 &&
		    copied.origin.x == 24 && copied.size.height == 32 &&
		    copied.size.width == ceil([@"File" sizeWithAttributes:@{NSFontAttributeName: other.font}].width) + 12,
		    "Another Space reuses native items without AX reads and computes its own geometry");
		check_that(copies[0][@"element"] == items[0][@"element"] &&
		    ![copies[1][@"enabled"] boolValue],
		    "Space copies retain the exact action target and disabled state");
		[view clear];
		check_that(view.menuEnd == 0 && !view.trackingAreas.count,
		    "Clearing the fallback releases its menu slots and tracking areas");
		check_that(other.menuItems.count == 2 && other.menuEnd > 24,
		    "Clearing one Space preserves another Space's menu snapshot");
		[other showItems:other.menuItems];
		check_that(other.menuItems.count == 2,
		    "Relayout can safely reuse the same view's snapshot");

		host = [[MAK4PanelHost alloc]
		    initWithRoot:NSFileManager.defaultManager.currentDirectoryPath
		   configuration:@{}];
		pid = @(getpid());
		[host statusChanged:[NSString stringWithFormat:@"%@ 30", pid]];
		metadata = mak4_remote_encode(@{@"pid": pid,
		    @"surfaces": @[@{@"window": @4321, @"raster": @YES}]});
		[host remoteChanged:metadata kind:@"tray"];
		check_that(mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &port) == KERN_SUCCESS &&
		    mach_port_insert_right(mach_task_self(), port, port, MACH_MSG_TYPE_MAKE_SEND) == KERN_SUCCESS,
		    "Own receive port is available for panel pixel delivery");
		[host setValue:@(port) forKey:@"_trayPixelPort"];
		surface = mak4_status_pixels_create(44, 96);
		check_that(surface &&
		    mak4_status_send_pixels(port, 4321, surface, MACH_PORT_NULL) == KERN_SUCCESS,
		    "Changed frame reaches the panel's C transport");
		[host readTrayPixels];
		cache = [host valueForKey:@"_trayPixels"];
		pixels = cache[pid][@4321];
		check_that(pixels &&
		    CFGetTypeID((__bridge CFTypeRef)pixels) == IOSurfaceGetTypeID(),
		    "Panel admits pixels only for an announced raster item");
		slot = [[MAK4RemoteSurfaceView alloc] initWithFrame:NSMakeRect(0, 0, 22, 48)];
		slot.pixels = pixels;
		slot.pixelsScale = 2;
		slot.pixels = pixels;
		check_that(slot.window == nil && slot.layer.contents == pixels &&
		    slot.layer.contentsScale == 2,
		    "Panel slot uses IOSurface layer contents without a source window");
		[host remoteChanged:mak4_remote_encode(@{@"pid": pid, @"surfaces": @[]})
		               kind:@"tray"];
		check_that([cache[pid] count] == 0,
		    "Retiring item metadata releases its cached surface");
		check_that(mak4_status_send_pixels(port, 4321, surface, MACH_PORT_NULL) == KERN_SUCCESS,
		    "Late frame queued for retired item");
		[host readTrayPixels];
		check_that([cache[pid] count] == 0,
		    "Late frame cannot resurrect a retired item");
		[host statusChanged:[NSString stringWithFormat:@"%@ -1", pid]];
		check_that(cache[pid] == nil,
		    "Owner retirement releases its raster cache");
		slot.pixels = nil;
		CFRelease(surface);
		mak4_status_pixels_close(port);
		[host setValue:@0 forKey:@"_trayPixelPort"];

		background = [MAK4PanelHost class] ? [NSTask new] : nil;
		background.executableURL = [NSURL fileURLWithPath:@"/bin/sleep"];
		background.arguments = @[@"1"];
		launched = [background launchAndReturnError:nil];
		check_that(launched,
		    "Background-process exit fixture launches without an app or status window");
		if (launched) {
			NSDate *deadline;
			[host statusChanged:[NSString stringWithFormat:@"%d 180",
			    background.processIdentifier]];
			[background waitUntilExit];
			deadline = [NSDate dateWithTimeIntervalSinceNow:2];
			while ([host statusTotal] > 0 && deadline.timeIntervalSinceNow > 0)
				[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.02]];
			check_that([host statusTotal] == 0 &&
			    ![[host valueForKey:@"_ownerExits"] count],
			    "Kernel process-exit notification removes phantom tray widths and releases its watcher");
		}

		setenv("MAK4_PANEL_CHANNEL",
		    [NSString stringWithFormat:@"cancel-%d", getpid()].UTF8String, 1);
		for (size_t si = 0; si < 2; si++) {
			BOOL doStop = stops[si];
			@autoreleasepool {
				MAK4PanelHost *receiver = [[MAK4PanelHost alloc]
				    initWithRoot:NSFileManager.defaultManager.currentDirectoryPath
				   configuration:@{}];
				mach_port_t receive;
				mach_port_type_t type = 0;
				NSDate *deadline;

				[receiver startTrayPixels];
				receive = [[receiver valueForKey:@"_trayPixelPort"] unsignedIntValue];
				if (doStop)
					[receiver stop];
				receiver = nil;
				check_that(mach_port_type(mach_task_self(), receive, &type) == KERN_SUCCESS &&
				    (type & MACH_PORT_TYPE_RECEIVE),
				    "Cancel leaves the receive right alive until dispatch unregisters it");
				deadline = [NSDate dateWithTimeIntervalSinceNow:2];
				while (mach_port_type(mach_task_self(), receive, &type) == KERN_SUCCESS &&
				    deadline.timeIntervalSinceNow > 0)
					[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.01]];
				check_that(mach_port_type(mach_task_self(), receive, &type) != KERN_SUCCESS,
				    "Cancel handler closes the status-pixel port after stop or deallocation");
			}
		}
		return check_finish("Fallback menu model");
	}
}
