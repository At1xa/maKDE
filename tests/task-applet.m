#import "../src/panel/task-applet.h"
#include <math.h>
#include <string.h>

#include "../src/dock/frame.h"
#include "../src/image.h"
#include "../src/panel/badge-text.h"
#include "../src/panel/icon-highlight.h"
#include "../src/panel/task-geometry.h"
#include "../src/panel/task-badge.h"
#include "../src/panel/task-image.h"
#include "check.h"

static NSDictionary *
item(NSString *identity, BOOL running, BOOL active)
{
	return @{
		@"id": identity, @"url": identity, @"label": identity,
		@"role": @"application", @"running": @(running), @"active": @(active)
	};
}

@interface AppletFixtureModel : MAK4DockItems
@property(nonatomic, copy) NSArray *fixture;
@property(nonatomic) MAK4DockAction lastAction;
@property(nonatomic, copy) NSString *lastTarget;
@end

@implementation AppletFixtureModel
- (NSArray *)snapshot { return self.fixture; }
- (void)performAction:(MAK4DockAction)action
                 item:(NSString *)identity
           completion:(void (^)(NSError *))completion
{
	self.lastAction = action;
	self.lastTarget = identity;
	completion(nil);
}
@end

static void
mouseClick(NSButton *button, NSEventModifierFlags flags)
{
	NSPoint point = [button convertPoint:NSMakePoint(
	    NSMidX(button.bounds), NSMidY(button.bounds)) toView:nil];
	NSEvent *down = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown
	                                   location:point
	                              modifierFlags:flags
	                                  timestamp:NSProcessInfo.processInfo.systemUptime
	                               windowNumber:button.window.windowNumber
	                                    context:nil
	                                eventNumber:1
	                                 clickCount:1
	                                   pressure:1];
	NSEvent *up = [NSEvent mouseEventWithType:NSEventTypeLeftMouseUp
	                                 location:point
	                            modifierFlags:flags
	                                timestamp:down.timestamp + 0.01
	                             windowNumber:button.window.windowNumber
	                                  context:nil
	                              eventNumber:2
	                               clickCount:1
	                                 pressure:0];
	[NSApp postEvent:up atStart:YES];
	[button mouseDown:down];
}

static void
pump(void)
{
	__block BOOL drained = NO;
	CFAbsoluteTime deadline = CFAbsoluteTimeGetCurrent() + 2;

	dispatch_async(dispatch_get_main_queue(), ^{ drained = YES; });
	while (!drained && CFAbsoluteTimeGetCurrent() < deadline)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, false);
	if (!drained)
		[NSException raise:NSGenericException
		            format:@"Task fixture main queue did not drain"];
}

static NSString *
badge_label_text(NSString *label)
{
	struct mak4_badge_text cache = {0};
	CFStringRef text = mak4_badge_text(&cache, (__bridge CFStringRef)label, NULL);
	NSString *result = text ? [(__bridge NSString *)text copy] : nil;

	mak4_badge_text_clear(&cache);
	return result;
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		@try {
			NSString *directory;
			struct mak4_task_art *theme, *sharedTheme;
			int geometry = 1, visible = 1, retained = 1;
			CGImageRef a, b, cold, hot, replaced;
			struct mak4_task_insets margins;
			struct mak4_task_icon icon, thin, wide, badgeIcon;
			struct mak4_task_rect badgeBox;
			struct mak4_task_badge_geometry placed;
			struct mak4_badge_colors colors;
			uint8_t px[8] = {128, 128, 128, 255, 64, 0, 0, 128};
			uint8_t same[8];
			AppletFixtureModel *actions, *shared;
			MAK4TaskApplet *view, *otherSpace, *displayA, *displayB;
			NSDictionary *first, *second;
			NSWindow *window;
			NSButton *firstButton, *secondButton;
			NSMutableDictionary *finder, *grouped, *changedGroup;
			int heights[] = {24, 32, 44, 48, 56, 64, 96, 128, 256};
			NSMenu *(^context)(void);
			NSMenu *menu, *options;
			NSInteger reveal;
			__block NSString *opened = nil;
			BOOL pressed;

			if (argc != 2)
				return 2;
			[NSApplication sharedApplication];
			[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
			directory = [NSString stringWithUTF8String:argv[1]];

			theme = mak4_task_art_open(argv[1]);
			sharedTheme = mak4_task_art_open(argv[1]);
			check_that(theme == sharedTheme,
			    "Displays share one artwork entry for an asset directory");
			mak4_task_art_close(sharedTheme);

			{
				const char *p1 = mak4_task_art_prefix(theme, 1, MAK4_TASK_FOCUS, 0);
				const char *p2 = mak4_task_art_prefix(theme, 0, MAK4_TASK_FOCUS, 0);
				const char *p3 = mak4_task_art_prefix(theme, 1, MAK4_TASK_FOCUS, 1);
				const char *p4 = mak4_task_art_prefix(theme, 1, MAK4_TASK_LAUNCHER, 1);
				check_that(p1 && !strcmp(p1, "north-focus") &&
				    p2 && !strcmp(p2, "focus"),
				    "Directional task frames use KDE's fallback order");
				check_that(p3 && !strcmp(p3, "north-hover") &&
				    p4 && !p4[0],
				    "Hover prefixes fall back to the theme's supplied artwork");
			}
			check_that(mak4_task_art_image(theme, 1, MAK4_TASK_LAUNCHER, 0,
			    28, 24, 2) == NULL,
			    "Idle launcher has no invented frame");

			{
				unsigned states[] = {
					MAK4_TASK_NORMAL, MAK4_TASK_FOCUS,
					MAK4_TASK_MINIMIZED, MAK4_TASK_ATTENTION
				};
				double hs[] = {24.0, 48.0};
				double ss[] = {1.0, 2.0};
				for (int top = 0; top < 2; top++)
				for (size_t si = 0; si < 4; si++)
				for (size_t hi = 0; hi < 2; hi++)
				for (size_t sci = 0; sci < 2; sci++) {
					double height = hs[hi], scale = ss[sci];
					CGImageRef img = mak4_task_art_image(theme, top,
					    states[si], 0, height + 4, height, scale);
					size_t pw = 0, ph = 0;
					unsigned char *pixels = mak4_image_pixels(img, &pw, &ph);
					int alpha = 0;

					geometry &= (CGImageGetWidth(img) == (size_t)((height + 4) * scale) &&
					    CGImageGetHeight(img) == (size_t)(height * scale));
					for (size_t i = 3; i < pw * ph * 4; i += 4)
						alpha |= (pixels[i] != 0);
					visible &= alpha;
					free(pixels);
					CGImageRelease(img);
				}
			}
			check_that(geometry && visible,
			    "All task states render at 24/48 points and 1x/2x");

			a = mak4_task_art_image(theme, 1, MAK4_TASK_FOCUS, 0, 28, 24, 2);
			b = mak4_task_art_image(theme, 1, MAK4_TASK_FOCUS, 0, 28, 24, 2);
			check_that(a == b && mak4_task_art_cached(theme) <= 32,
			    "Repeated frame requests reuse a bounded immutable cache");
			CGImageRelease(a);
			CGImageRelease(b);

			mak4_task_art_clear(theme);
			cold = mak4_task_art_image(theme, 1, MAK4_TASK_FOCUS, 0, 28, 24, 2);
			hot = mak4_task_art_image(theme, 1, MAK4_TASK_FOCUS, 0, 29, 24, 2);
			for (int width = 30; width < 62; width++) {
				CGImageRef frame = mak4_task_art_image(theme, 1,
				    MAK4_TASK_FOCUS, 0, width, 24, 2);
				CGImageRelease(frame);
				frame = mak4_task_art_image(theme, 1,
				    MAK4_TASK_FOCUS, 0, 29, 24, 2);
				retained &= (frame == hot);
				CGImageRelease(frame);
			}
			check_that(retained, "Frequently used task frame survives cache pressure");
			replaced = mak4_task_art_image(theme, 1, MAK4_TASK_FOCUS, 0, 28, 24, 2);
			check_that(replaced != cold && mak4_task_art_cached(theme) == 32,
			    "Cache evicts an unused frame while retaining its 32-frame bound");
			CGImageRelease(replaced);
			CGImageRelease(cold);
			CGImageRelease(hot);

			margins = mak4_task_art_margins(theme, 1);
			icon = mak4_task_icon(28, 24, 28,
			    (struct mak4_task_insets){margins.left, margins.top, margins.right, margins.bottom}, 1);
			check_that(fabs((icon.x + icon.size / 2) - 14) < 1e-9 &&
			    icon.size > 0 && icon.y >= 0 && icon.y + icon.size <= 24,
			    "KDE task margins keep icons centered inside the applet");
			check_that(mak4_task_rounded_icon_size(15) == 15 &&
			    mak4_task_rounded_icon_size(18) == 16 &&
			    mak4_task_rounded_icon_size(31) == 22 &&
			    mak4_task_rounded_icon_size(47) == 32 &&
			    mak4_task_rounded_icon_size(63) == 48 &&
			    mak4_task_rounded_icon_size(70) == 70,
			    "Painted icon sizes follow Kirigami roundedIconSize");
			thin = mak4_task_icon(24, 22, 24,
			    (struct mak4_task_insets){2, 3.01361, 2, 1}, 2);
			check_that(thin.size == 16 && thin.x == 4 &&
			    fabs(thin.y - (3.01361 + (22 - 3.01361 - 1 - 16) / 2)) < 1e-9,
			    "Kirigami centres the rounded icon inside Task.qml's icon box");
			wide = mak4_task_icon(28, 24, 24,
			    (struct mak4_task_insets){4, 0, 4, 0}, 2);
			check_that(wide.size == 16,
			    "Task.qml standalone state subtracts horizontal frame margins before rounding");

			badgeBox = mak4_task_icon_box(48, 48, 48,
			    (struct mak4_task_insets){4, 4, 4, 4});
			badgeIcon = mak4_task_icon(48, 48, 48,
			    (struct mak4_task_insets){4, 4, 4, 4}, 1);
			placed = mak4_task_badge_geometry(badgeBox,
			    mak4_task_badge_height(badgeIcon),
			    mak4_task_badge_width(mak4_task_badge_height(badgeIcon), 5));
			check_that(badgeIcon.size == 32 &&
			    mak4_task_badge_height(badgeIcon) == 14 &&
			    placed.badge.x + placed.badge.width == badgeBox.x + badgeBox.width &&
			    placed.badge.y == badgeBox.y + 2 &&
			    placed.mask.x == placed.badge.x - 2 &&
			    placed.mask.y == badgeBox.y &&
			    placed.mask.width == placed.badge.width + 4 &&
			    placed.mask.height == 18,
			    "Badge geometry follows TaskBadgeOverlay.qml (right edge, offset, grown mask)");
			check_that(mak4_task_badge_width(14, 5) == 14 &&
			    mak4_task_badge_width(14, 30) == 34 &&
			    !mak4_task_badge_visible((struct mak4_task_rect){0, 0, 20, 15}),
			    "Badge width follows Badge.qml implicitWidth; tiny icon boxes show no badge");
			check_that([badge_label_text(@"7") isEqual:@"7"] &&
			    [badge_label_text(@"10000") isEqual:@"9,999+"] &&
			    [badge_label_text(@"-2") isEqual:@"—"] &&
			    [badge_label_text(@"•") isEqual:@"•"] &&
			    !badge_label_text(@"") && !badge_label_text(nil),
			    "Badge text uses Badge.qml number rules and keeps macOS text labels");

			colors = mak4_badge_colors([directory.stringByDeletingLastPathComponent
			    stringByAppendingPathComponent:@"tray/colors"].fileSystemRepresentation);
			check_that(colors.background[0] == 0 &&
			    fabs(colors.highlight[2] - 233 / 255.) < 1e-9 &&
			    fabs(colors.text[0] - 230 / 255.) < 1e-9,
			    "Badge colours come from the Plasma theme");

			memcpy(same, px, 8);
			mak4_icon_highlight(same, 2, 0);
			check_that(!memcmp(same, px, 8),
			    "Zero highlight amount is the shader identity");
			mak4_icon_highlight(px, 2, 0.7);
			{
				double d = 2 * fmax(.25, .7 * 128 / 255.) + .5;
				check_that(px[0] == (uint8_t)lround(pow(128 / 255., 1 / 1.9) * 255) &&
				    px[3] == 255 && px[7] == 128 &&
				    px[4] == (uint8_t)lround(pow(64 / 255., 1 / d) * 255),
				    "Hover highlight matches Kirigami icon.frag per-pixel gamma");
			}

			actions = [AppletFixtureModel new];
			view = [[MAK4TaskApplet alloc] initWithAssets:directory model:actions];
			first = item(@"file:///Applications/First.app", YES, YES);
			second = item(@"file:///Applications/Second.app", NO, NO);
			view.items = @[first, second];
			view.frame = NSMakeRect(0, 0, 56, 24);
			window = [[NSWindow alloc]
			    initWithContentRect:view.frame
			              styleMask:NSWindowStyleMaskBorderless
			                backing:NSBackingStoreBuffered
			                  defer:YES];
			window.releasedWhenClosed = NO;
			window.contentView = view;
			[view layoutSubtreeIfNeeded];
			check_that(view.taskButtons.count == 2 && !window.visible && !window.keyWindow,
			    "Applet builds offscreen without taking focus");
			firstButton = view.taskButtons[0];
			secondButton = view.taskButtons[1];
			finder = [first mutableCopy];
			finder[@"bundleIdentifier"] = @"com.apple.finder";
			view.items = @[finder, second];
			for (size_t hi = 0; hi < sizeof(heights) / sizeof(heights[0]); hi++) {
				int height = heights[hi];
				for (int scale = 1; scale <= 2; scale++) {
					NSRect finderRect, appRect;
					double slot;
					view.renderingScale = scale;
					view.frame = NSMakeRect(0, 0, 600, height);
					[view layoutSubtreeIfNeeded];
					finderRect = [[view.taskButtons[0] valueForKey:@"iconRect"] rectValue];
					appRect = [[view.taskButtons[1] valueForKey:@"iconRect"] rectValue];
					check_that(NSEqualSizes(finderRect.size, appRect.size) &&
					    NSMinY(finderRect) == NSMinY(appRect),
					    "Finder and application icons share size and vertical geometry at every panel size and scale");
					slot = NSWidth([view.taskButtons[0] frame]);
					check_that(slot >= mak4_task_launcher_width(height, view.launcherInset) &&
					    slot < NSWidth([view.taskButtons[1] frame]),
					    "The launcher slot is the Kickoff width, not a task width");
					check_that(NSMinX([view.taskButtons[1] frame]) ==
					    slot + MAK4_TASK_APPLET_SPACING,
					    "The launcher keeps its Kickoff slot width before the first task");
					check_that(NSMinX(finderRect) >= 0 && NSMaxX(finderRect) <= slot,
					    "The Finder icon stays inside its launcher slot");
				}
			}

			view.items = @[first, second];
			view.frame = NSMakeRect(0, 0, 56, 24);
			[view layoutSubtreeIfNeeded];
			grouped = [second mutableCopy];
			grouped[@"pids"] = @[@41, @42];
			view.activePID = @42;
			view.items = @[first, grouped];
			[view layoutSubtreeIfNeeded];
			check_that(!firstButton.accessibilitySelected && secondButton.accessibilitySelected,
			    "Space front selects a grouped task before Workspace activation");
			changedGroup = [grouped mutableCopy];
			changedGroup[@"badge"] = @"2";
			view.items = @[first, changedGroup];
			check_that(secondButton.accessibilitySelected,
			    "Workspace model updates preserve the Space front");
			otherSpace = [[MAK4TaskApplet alloc] initWithAssets:directory model:actions];
			otherSpace.items = view.items;
			otherSpace.activePID = @0;
			check_that(!otherSpace.taskButtons[1].accessibilitySelected &&
			    secondButton.accessibilitySelected,
			    "Panels sharing a model retain independent Space selections");
			view.activePID = @0;
			[view layoutSubtreeIfNeeded];
			check_that(!firstButton.accessibilitySelected && !secondButton.accessibilitySelected,
			    "An empty Space front clears task selection");
			view.activePID = nil;
			view.items = @[first, second];
			[view layoutSubtreeIfNeeded];
			check_that(firstButton.accessibilitySelected && !secondButton.accessibilitySelected,
			    "Standalone tasks follow Workspace when the override is cleared");

			actions.fixture = view.items;
			[actions refresh];
			context = [secondButton valueForKey:@"contextMenu"];
			menu = context ? context() : nil;
			options = [menu itemWithTitle:@"Options"].submenu;
			reveal = [options indexOfItemWithTitle:@"Show in Finder"];
			check_that(options && reveal >= 0 &&
			    [options itemWithTitle:@"Keep in Panel"] &&
			    [options itemWithTitle:@"Open at Login"] &&
			    [menu.itemArray.lastObject.title isEqual:@"Open"] &&
			    ![menu itemWithTitle:@"Quit"],
			    "A task that is not running offers the Dock's options and Open");
			[options performActionForItemAtIndex:reveal];
			check_that(actions.lastAction == MAK4DockActionReveal &&
			    [actions.lastTarget isEqual:second[@"id"]],
			    "Context reveal dispatches through the exact task model identity");
			actions.fixture = @[first];
			[actions refresh];
			actions.lastTarget = nil;
			[menu performActionForItemAtIndex:menu.numberOfItems - 1];
			check_that(!actions.lastTarget && !context(),
			    "Stale context menus cannot act on a removed target");

			actions.fixture = view.items;
			[actions refresh];
			check_that([firstButton.accessibilityLabel isEqual:first[@"label"]] &&
			    firstButton.isAccessibilitySelected,
			    "Task buttons expose native accessibility labels and selection");
			view.activateItem = ^(NSString *identity) { opened = identity; };
			[secondButton performClick:nil];
			check_that([opened isEqual:second[@"id"]],
			    "Control activation routes the item's stable identity");
			opened = nil;
			pressed = [firstButton accessibilityPerformPress];
			check_that(pressed && [opened isEqual:first[@"id"]],
			    "Accessibility press reaches the same native activation path");
			mouseClick(secondButton, NSEventModifierFlagCommand);
			check_that(actions.lastAction == MAK4DockActionReveal &&
			    [actions.lastTarget isEqual:second[@"id"]],
			    "Command-click reveals the exact task through the model");
			actions.lastTarget = nil;
			opened = nil;
			[secondButton accessibilityPerformPress];
			check_that(!actions.lastTarget && [opened isEqual:second[@"id"]],
			    "AX press after Command-click performs ordinary activation");
			actions.lastTarget = nil;
			opened = nil;
			[secondButton performClick:nil];
			check_that(!actions.lastTarget && [opened isEqual:second[@"id"]],
			    "Programmatic click cannot reuse mouse modifiers");
			actions.lastTarget = nil;
			opened = nil;
			mouseClick(secondButton, 0);
			check_that(!actions.lastTarget && [opened isEqual:second[@"id"]],
			    "Unmodified mouse click keeps the primary activation path");

			view.items = @[second, first];
			[view layoutSubtreeIfNeeded];
			check_that(view.taskButtons[0] == secondButton &&
			    view.taskButtons[1] == firstButton &&
			    [view.accessibilityChildren isEqual:view.taskButtons],
			    "Reordering preserves button and AX identity while updating traversal order");
			check_that(NSMinX(firstButton.frame) > NSMinX(secondButton.frame),
			    "Reordered task geometry matches the model");
			opened = nil;
			[firstButton performClick:nil];
			check_that([opened isEqual:first[@"id"]],
			    "Reordering cannot redirect an existing button to another app");

			view.frame = NSMakeRect(0, 0, 104, 48);
			[view layoutSubtreeIfNeeded];
			view.items = @[second];
			[view layoutSubtreeIfNeeded];
			check_that(view.taskButtons.count == 1 && firstButton.superview == nil,
			    "Terminated/removed tasks release their view and icon slot");
			opened = nil;
			check_that(![firstButton accessibilityPerformPress] && !opened,
			    "Retained removed AX buttons cannot activate a stale target");
			view.frame = NSMakeRect(0, 0, 52, 48);
			[view layoutSubtreeIfNeeded];
			check_that(view.intrinsicContentSize.width == 52 &&
			    NSHeight(secondButton.frame) == 48,
			    "Thick panels resolve task geometry from their actual height");

			shared = [AppletFixtureModel new];
			shared.fixture = @[first];
			displayA = [[MAK4TaskApplet alloc] initWithAssets:directory model:shared];
			displayB = [[MAK4TaskApplet alloc] initWithAssets:directory model:shared];
			[displayA start];
			[displayB start];
			check_that([displayA.items isEqual:@[first]] &&
			    [displayB.items isEqual:@[first]],
			    "Both displays receive the initial task snapshot");
			shared.fixture = @[second];
			for (int i = 0; i < 4; i++)
				[NSWorkspace.sharedWorkspace.notificationCenter
				    postNotificationName:NSWorkspaceDidLaunchApplicationNotification
				                  object:nil];
			pump();
			check_that([displayA.items isEqual:@[second]] &&
			    [displayB.items isEqual:@[second]],
			    "Workspace event bursts publish the changed tasks to both displays");
			[displayA stop];
			shared.fixture = @[first, second];
			[NSWorkspace.sharedWorkspace.notificationCenter
			    postNotificationName:NSWorkspaceDidLaunchApplicationNotification
			                  object:nil];
			pump();
			check_that(displayA.items.count == 1 && displayB.items.count == 2,
			    "Stopping one display preserves collection for another");
			[displayB stop];
			shared.fixture = @[];
			[NSWorkspace.sharedWorkspace.notificationCenter
			    postNotificationName:NSWorkspaceDidTerminateApplicationNotification
			                  object:nil];
			pump();
			check_that([displayA.items isEqual:@[second]] &&
			    [displayB.items isEqual:@[first, second]],
			    "Stopped displays receive no later task publications");
			[window close];
			mak4_task_art_close(theme);
			return check_finish("Task applet");
		} @catch (NSException *error) {
			fprintf(stderr, "%s\n", error.reason.UTF8String);
			return 1;
		}
	}
}
