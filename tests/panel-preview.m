#import "../src/panel/preview.h"
#import "../src/menubar/panel-background.h"
#include "../src/menubar/surface.h"
#include "check.h"

@interface PreviewFixture : MAK4DockItems
@property(nonatomic, copy) NSArray *fixture;
@end

@implementation PreviewFixture
- (NSArray *)snapshot { return self.fixture; }
@end

static NSDictionary *
item(NSString *url)
{
	return @{
		@"id": url, @"url": url, @"role": @"application",
		@"label": @"Fixture app", @"active": @YES, @"running": @YES
	};
}

static void
pump(BOOL (^ready)(void))
{
	NSDate *end = [NSDate dateWithTimeIntervalSinceNow:3];
	while (!ready() && end.timeIntervalSinceNow > 0)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, true);
	if (!ready())
		[NSException raise:NSGenericException
		            format:@"panel preview did not publish its expected items"];
}

static void
drain_main(void)
{
	__block BOOL done = NO;
	dispatch_async(dispatch_get_main_queue(), ^{
		dispatch_async(dispatch_get_main_queue(), ^{ done = YES; });
	});
	pump(^BOOL { return done; });
}

static NSData *
capture(NSView *view)
{
	NSBitmapImageRep *bitmap =
	    [view bitmapImageRepForCachingDisplayInRect:view.bounds];
	[view cacheDisplayInRect:view.bounds toBitmapImageRep:bitmap];
	return [bitmap representationUsingType:NSBitmapImageFileTypePNG
	                            properties:@{}];
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		@try {
			__weak MAK4PanelPreview *weak = nil;

			if (argc != 2)
				return 2;
			[NSApplication sharedApplication];
			[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];

			@autoreleasepool {
				PreviewFixture *model = [PreviewFixture new];
				NSString *root = [NSString stringWithUTF8String:argv[1]];
				MAK4PanelPreview *view;
				NSWindow *window;
				NSString *themeRoot;
				NSFileManager *files = NSFileManager.defaultManager;
				NSSize required, floatingRequired;
				NSArray *children;
				NSRect originalClock, shifted, clock, taskIcon, integratedTasks;
				NSPoint origin;
				NSData *pixels, *transparent, *thick;
				NSArray *stopped;
				int gaps[] = {8, 7, 4, 1, 0, 2, 6, 8};

				model.fixture = @[item(@"file:///Applications/PreviewFixture.app")];
				[model refresh];
				view = [[MAK4PanelPreview alloc] initWithRoot:root model:model];
				window = [[NSWindow alloc]
				    initWithContentRect:NSMakeRect(0, 0, 800, 24)
				              styleMask:NSWindowStyleMaskBorderless
				                backing:NSBackingStoreBuffered
				                  defer:YES];
				window.releasedWhenClosed = NO;
				window.contentView = view;
				[view layoutSubtreeIfNeeded];
				check_that(view.contentFits &&
				    view.taskApplet.taskButtons.count == 1 && !window.visible,
				    "Shared preview adopts a preloaded model without displaying a window");

				themeRoot = [NSTemporaryDirectory()
				    stringByAppendingPathComponent:[@"mak4 alternate theme "
				    stringByAppendingString:NSUUID.UUID.UUIDString]];
				[files createDirectoryAtPath:themeRoot
				    withIntermediateDirectories:YES attributes:nil error:nil];
				@try {
					NSString *panel = [themeRoot stringByAppendingPathComponent:@"panel"];
					NSString *tasks = [themeRoot stringByAppendingPathComponent:@"tasks"];
					BOOL rejected = NO;

					check_that([files copyItemAtPath:[root stringByAppendingPathComponent:@"assets/panel"]
					                          toPath:panel error:nil] &&
					    [files copyItemAtPath:[root stringByAppendingPathComponent:@"assets/tasks"]
					                   toPath:tasks error:nil],
					    "Prepared an external theme bundle whose path contains spaces");
					view.surfaceConfiguration = @{@"panelAssets": panel, @"taskAssets": tasks};
					[view layoutSubtreeIfNeeded];
					check_that([view.taskApplet.assetsDirectory isEqual:tasks] &&
					    capture(view).length > 0,
					    "Custom panel and task assets render from outside the installation");
					@try {
						view.surfaceConfiguration = @{
							@"panelAssets": [themeRoot stringByAppendingPathComponent:@"missing"]
						};
					} @catch (NSException *) {
						rejected = YES;
					}
					check_that(rejected,
					    "A missing selected theme reports failure instead of silently drawing fallback");
					view.surfaceConfiguration = @{};
					[view layoutSubtreeIfNeeded];
				} @finally {
					[files removeItemAtPath:themeRoot error:nil];
				}

				required = view.intrinsicContentSize;
				check_that(required.width > NSWidth(view.taskApplet.frame) &&
				    required.width < 800 && required.height == 24,
				    "Intrinsic width includes real task/clock metrics and theme insets");
				children = view.accessibilityChildren;
				check_that(children.count == 2 &&
				    [[children[1] accessibilityRole] isEqual:NSAccessibilityStaticTextRole] &&
				    [[children[1] accessibilityValue] length] > 0,
				    "Clock exposes readable static text without a press action");
				originalClock = [children[1] accessibilityFrame];
				origin = window.frame.origin;
				[window setFrameOrigin:NSMakePoint(origin.x + 30, origin.y + 40)];
				shifted = [children[1] accessibilityFrame];
				check_that(NSMinX(shifted) == NSMinX(originalClock) + 30 &&
				    NSMinY(shifted) == NSMinY(originalClock) + 40,
				    "Clock accessibility frame follows window movement without a layout pass");
				clock = [window convertRectFromScreen:[children[1] accessibilityFrame]];
				check_that(NSMaxX(view.taskApplet.frame) + 4 <= NSMinX(clock) &&
				    NSMaxX(clock) <= 800,
				    "Interactive clock and tasks occupy disjoint allocator slots");
				view.renderingScale = 2;
				[view layoutSubtreeIfNeeded];
				check_that(view.taskApplet.renderingScale == 2,
				    "Forced offscreen resolution reaches both panel and task artwork");
				check_that([view.taskApplet.taskButtons[0] acceptsFirstMouse:nil],
				    "Nonactivating task buttons accept the first mouse click");
				pixels = capture(view);
				check_that(pixels.length > 0 && [pixels isEqual:capture(view)],
				    "Shared view renders stable cached panel pixels");

				[window setContentSize:NSMakeSize(required.width, 24)];
				[view layoutSubtreeIfNeeded];
				check_that(view.contentFits &&
				    view.intrinsicContentSize.width == required.width,
				    "Offscreen export's intrinsic width fits the interactive composition exactly");

				[window setContentSize:NSMakeSize(20, 24)];
				[view layoutSubtreeIfNeeded];
				check_that(!view.contentFits && !view.taskApplet.superview &&
				    view.accessibilityChildren.count == 0,
				    "Overflow hides non-fitting controls from drawing and AX without overlap");

				[window setContentSize:NSMakeSize(800, 48)];
				[view layoutSubtreeIfNeeded];
				check_that(view.contentFits && view.taskApplet.superview &&
				    NSHeight(view.taskApplet.frame) > 24 && capture(view).length > 0,
				    "Thick layout restores controls and shared stacked clock rendering");

				[window setContentSize:NSMakeSize(800, 44)];
				[view layoutSubtreeIfNeeded];
				taskIcon = [[view.taskApplet.taskButtons.firstObject valueForKey:@"iconRect"] rectValue];
				check_that(NSHeight(view.tasksFrame) == 44 &&
				    NSMinY(view.tasksFrame) == 0 && taskIcon.size.width == 32,
				    "CanFillArea gives a 44 pt panel full-height task hitboxes, edge glows and 32 pt icons");

				view.surfaceConfiguration = @{@"floating": @YES};
				[window setContentSize:NSMakeSize(800, 72)];
				[view layoutSubtreeIfNeeded];
				taskIcon = [[view.taskApplet.taskButtons.firstObject valueForKey:@"iconRect"] rectValue];
				check_that(NSHeight(view.tasksFrame) == 56 &&
				    NSMinY(view.tasksFrame) == 8 && taskIcon.size.width == 48,
				    "Floating 56 pt body keeps 8 pt gaps and paints 48 pt application icons");

				floatingRequired = view.intrinsicContentSize;
				for (size_t i = 0; i < sizeof(gaps) / sizeof(gaps[0]); i++) {
					int gap = gaps[i];
					NSRect clockFrame;
					struct mak4_panel_config config;
					struct mak4_panel_geometry geometry;

					view.surfaceConfiguration = @{
						@"floating": @YES,
						@"floatingness": @(gap / 8.0)
					};
					[window setContentSize:NSMakeSize(800, 56 + 2 * gap)];
					[view layoutSubtreeIfNeeded];
					clockFrame = [window convertRectFromScreen:
					    [view.accessibilityChildren[1] accessibilityFrame]];
					config = mak4_surface_config(view.surfaceConfiguration);
					config.thickness = 56;
					geometry = mak4_panel_layout(config,
					    (struct mak4_panel_rect){0, 0, 800, 900}, 0,
					    (struct mak4_panel_insets){6, 6, 6, 6}, 0);
					check_that(NSMinY(clockFrame) == geometry.content.bottom &&
					    NSHeight(clockFrame) == 56 - 12 &&
					    NSHeight(view.tasksFrame) == 56,
					    "Clock drawing and accessibility follow animated padding at constant content height in both directions");
				}

				[window setContentSize:NSMakeSize(floatingRequired.width - 8, 72)];
				[view layoutSubtreeIfNeeded];
				taskIcon = [[view.taskApplet.taskButtons.firstObject valueForKey:@"iconRect"] rectValue];
				check_that(view.contentFits && view.taskApplet.superview &&
				    taskIcon.size.width == 48,
				    "Task Manager uses its upstream flexible width before hiding controls, retaining a 48 pt icon");

				view.surfaceConfiguration = @{@"floating": @NO};
				[window setContentSize:NSMakeSize(800, 48)];
				[view layoutSubtreeIfNeeded];
				view.drawsChrome = NO;
				view.menuEnd = 180;
				view.statusStart = 650;
				[view layoutSubtreeIfNeeded];
				integratedTasks = view.tasksFrame;
				transparent = capture(view);
				view.drawsBackground = YES;
				[view layoutSubtreeIfNeeded];
				thick = capture(view);
				check_that(view.contentFits &&
				    NSEqualRects(integratedTasks, view.tasksFrame) &&
				    NSMinX(view.tasksFrame) < 184 &&
				    view.menuStart >= NSMaxX(view.tasksFrame) + 4 &&
				    view.menuStart + 180 <= 650,
				    "Thick host background preserves measured menu/task/status allocation");
				check_that(view.accessibilityChildren.count == 1 &&
				    !view.drawsChrome && view.drawsBackground,
				    "Thick host exposes tasks without adding a duplicate native-slot clock");
				check_that(thick.length > 0 && ![thick isEqual:transparent] &&
				    [thick isEqual:capture(view)],
				    "Thick integrated host draws stable panel pixels independently of its clock");
				view.drawsBackground = NO;
				[view layoutSubtreeIfNeeded];
				check_that([transparent isEqual:capture(view)],
				    "Disabling host background clears cached artwork exactly");

				{
					NSValue *displays[] = {
						[NSValue valueWithRect:NSMakeRect(0, 0, 1440, 900)],
						[NSValue valueWithRect:NSMakeRect(-1920, -180, 1920, 1080)]
					};
					for (size_t i = 0; i < 2; i++) {
						NSScreen *dummy = nil;
						NSRect screen = displays[i].rectValue;
						struct mak4_surface surface = mak4_surface_layout(
						    @{@"thickness": @48}, screen,
						    (struct mak4_panel_insets){0});
						(void)dummy;
						check_that(NSMaxY(surface.window) == NSMaxY(screen) &&
						    NSHeight(surface.window) == 48 &&
						    NSMinX(surface.window) == NSMinX(screen) &&
						    NSWidth(surface.window) == NSWidth(screen) &&
						    surface.borders == MAK4_PANEL_BOTTOM,
						    "Thick attached placement uses the display top and only the desktop-facing border");
					}
				}

				view.menuEnd = 0;
				view.statusStart = 0;
				view.drawsChrome = YES;
				[view layoutSubtreeIfNeeded];
				[view start];
				[view start];
				check_that(view.taskApplet.taskButtons.count == 1,
				    "Repeated preview start keeps one visible task");

				model.fixture = @[item(@"file:///Applications/OtherFixture.app")];
				[NSWorkspace.sharedWorkspace.notificationCenter
				    postNotificationName:NSWorkspaceDidLaunchApplicationNotification
				                  object:nil];
				pump(^BOOL { return [view.taskApplet.items isEqual:model.fixture]; });
				[view layoutSubtreeIfNeeded];
				check_that([view.taskApplet.items isEqual:model.fixture] &&
				    view.taskApplet.taskButtons.count == 1,
				    "Running preview publishes the exact application snapshot");

				[view stop];
				[view stop];
				stopped = [view.taskApplet.items copy];
				model.fixture = @[item(@"file:///Applications/StoppedFixture.app")];
				[NSWorkspace.sharedWorkspace.notificationCenter
				    postNotificationName:NSWorkspaceDidLaunchApplicationNotification
				                  object:nil];
				drain_main();
				check_that([view.taskApplet.items isEqual:stopped],
				    "Stopped preview rejects later application snapshots");

				weak = view;
				window.contentView = nil;
				view = nil;
				[window close];
			}
			check_that(weak == nil,
			    "Stopped preview releases its view and clock observers without retention");
			return check_finish("Panel content view");
		} @catch (NSException *error) {
			fprintf(stderr, "%s\n", error.reason.UTF8String);
			return 1;
		}
	}
}
