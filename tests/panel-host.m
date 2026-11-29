#define TEST_APPKIT
#include "helpers.h"
#import "../src/panel/panel-host.h"
#import "../src/menubar/panel-background.h"
#include "../src/menubar/panel-geometry.h"
#include "../src/menubar/remote.h"
#include "../src/menubar/spaces.h"
#include "../src/menubar/window-coverage.h"
#include "../src/panel/docking.h"
#include "../src/panel/host-state.h"
#include "../src/panel/window-events.h"
#include "../src/panel/status-discovery.h"
#include "../src/panel/status-record.h"
#include "check.h"
#include <math.h>
#include <notify.h>
#include <objc/runtime.h>
#include <signal.h>

@interface MAK4PanelHost (TestAccess)
- (double *)copyPosesAt:(double)now;
- (BOOL)covers:(NSArray *)list region:(NSRect)region space:(uint64_t)space;
- (BOOL)coverageDirty;
- (NSString *)currentDesktop;
- (void)closeWindows:(NSArray<NSPanel *> *)windows finishMenu:(BOOL)finishMenu;
- (void)updateOcclusionForWindow:(NSPanel *)window;
- (void)handleActiveSpaceDidChange;
- (void)handleApplicationActivated;
- (void)handleWindowEvent:(uint32_t)type;
- (void)animatePanel;
- (void)postSourceLayouts;
- (void)handleApplicationLaunched:(NSRunningApplication *)app;
- (void)handleApplicationTerminated:(pid_t)pid;
@end

@interface UpdateScheduleFixture : MAK4PanelHost
@end
@implementation UpdateScheduleFixture
- (void)buildWindows {}
- (void)layoutPanels {}
- (void)postStatusLayout {}
- (void)updateFallback:(pid_t)pid { (void)pid; }
@end

@interface SourceLayoutFixture : MAK4PanelHost
@property unsigned layoutPosts;
@end
@implementation SourceLayoutFixture
- (void)postSourceLayouts { _layoutPosts++; [super postSourceLayouts]; }
@end

@interface StatusStartupFixture : MAK4PanelHost
@property unsigned completions;
@end
@implementation StatusStartupFixture
- (void)statusItemsChanged { _completions++; }
@end

static NSDictionary *cov_win(CGRect cg, int pid, int num) {
	NSMutableDictionary *d = [@{
		(__bridge NSString *)kCGWindowLayer: @0, (__bridge NSString *)kCGWindowAlpha: @1,
		(__bridge NSString *)kCGWindowBounds: CFBridgingRelease(CGRectCreateDictionaryRepresentation(cg))
	} mutableCopy];
	if (pid >= 0) d[(__bridge NSString *)kCGWindowOwnerPID] = @(pid);
	if (num > 0) d[(__bridge NSString *)kCGWindowNumber] = @(num);
	return d;
}

static NSPanel *make_bg_panel(MAK4PanelBackground *bg, NSRect region, const struct mak4_space_target *t, CALayer **opaqueOut) {
	NSPanel *p = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 64, 24)
	    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:YES];
	NSView *art = [[NSView alloc] initWithFrame:p.contentView.bounds], *ov = [[NSView alloc] initWithFrame:art.bounds];
	NSMutableArray *layers = [NSMutableArray new];
	p.releasedWhenClosed = NO; art.identifier = @"mak4.panel-artwork"; ov.wantsLayer = YES;
	for (unsigned li = 0; li < MAK4_PANEL_BG_SHADOW_LAYERS + 2; li++) [layers addObject:[CALayer layer]];
	ov.layer.sublayers = layers;
	[art addSubview:ov]; [p.contentView addSubview:art];
	[bg.windows addObject:p]; [bg.regions addObject:[NSValue valueWithRect:region]]; [bg addTarget:t];
	if (opaqueOut) *opaqueOut = layers[MAK4_PANEL_BG_SHADOW_LAYERS + 1];
	return p;
}

static int
dockingState(NSString *root)
{
	MAK4PanelHost *host = [[MAK4PanelHost alloc] initWithRoot:root
	    configuration:@{@"integrated": @YES, @"floating": @YES}];
	struct mak4_panel_motion motion;

	[host adoptDesktop:@"desktop-a"];
	[host setTouching:YES];
	check_that([[host valueForKey:@"docked"] boolValue], "A touching window docks its desktop");
	[host adoptDesktop:@""];
	[host updateTouching:@[]];
	[host setTouching:NO];
	[host adoptDesktop:@"desktop-a"];
	check_that([[host valueForKey:@"docked"] boolValue] && mak4_panel_bg_floatingness() == 0,
	    "Returning from fullscreen restores the docked pose immediately");
	[host adoptDesktop:@"desktop-b"];
	check_that(![[host valueForKey:@"docked"] boolValue] && mak4_panel_bg_floatingness() == 1,
	    "A different desktop keeps its independent floating pose");
	[host adoptDesktop:@"desktop-a"];
	check_that([[host valueForKey:@"docked"] boolValue] && mak4_panel_bg_floatingness() == 0,
	    "Switching desktops preserves the saved docked pose");
	[host setTouching:NO];
	check_that(![[host valueForKey:@"docked"] boolValue],
	    "Coverage changes apply without waiting for a timer");
	[host setTouching:YES];
	[host adoptDesktop:@""];
	[host setTouching:NO];
	check_that(![[host valueForKey:@"docked"] boolValue], "Fullscreen has no desktop coverage state");
	[host adoptDesktop:@"desktop-a"];
	check_that([[host valueForKey:@"docked"] boolValue] && mak4_panel_bg_floatingness() == 0,
	    "Fullscreen coverage cannot overwrite the saved desktop pose");
	[host setValue:@YES forKey:@"appearanceSwitch"];
	[host setTouching:NO];
	[[host valueForKey:@"floatingAnimation"] getValue:&motion size:sizeof(motion)];
	check_that(motion.from == 1 && motion.target == 1 &&
	    !mak4_panel_motion_active(motion, CACurrentMediaTime()),
	    "Destination coverage settles the floating pose before its first layout");

	{
		struct mak4_docking d = {0};
		mak4_docking_adopt(&d, "desktop-a");
		check_that(mak4_docking_set(&d, "desktop-c", 1) == 1 &&
		    mak4_docking_saved(&d, "desktop-c") == 1 && !d.docked,
		    "mak4_docking_set updates an inactive Space without altering current desktop");
		check_that(mak4_docking_set(&d, "desktop-c", 1) == 0 &&
		    mak4_docking_set(&d, "", 1) == 0 &&
		    mak4_docking_set(&d, NULL, 1) == 0,
		    "mak4_docking_set returns 0 when unchanged or given empty key");
		check_that(mak4_docking_set(&d, "desktop-a", 1) == 1 && d.docked == 1,
		    "mak4_docking_set updates state->docked when key matches current desktop");
		mak4_docking_clear(&d);
	}

	{
		NSScreen *screen = NSScreen.screens.firstObject;
		NSRect region = NSMakeRect(0, NSMaxY(screen.frame) - 49, 400, 48);
		CGRect cg = CGRectMake(0, 0, 400, 48);
		check_that([host covers:@[cov_win(cg, -1, 0)] region:region space:0],
		    "Synthetic window dicts without owner PID are preserved for unit tests");
		check_that(![host covers:@[cov_win(cg, getpid(), 0)] region:region space:0] &&
		    ![host covers:@[cov_win(cg, 1, 0)] region:region space:0],
		    "Own-process and non-regular owner windows never trigger coverage");
		if (screen) {
			UpdateScheduleFixture *multi = [[UpdateScheduleFixture alloc]
			    initWithRoot:root configuration:@{@"integrated": @YES, @"floating": @YES, @"opacityMode": @"adaptive"}];
			uint32_t disp = mak4_screen_display(screen);
			struct mak4_space_target *targets = calloc(2, sizeof(*targets));
			MAK4PanelBackground *bg = [multi valueForKey:@"_background"];
			NSArray *topo = @[@{@"Display Identifier": @"Main", @"Current Space": @{@"id64": @101, @"type": @0},
			    @"Spaces": @[@{@"id64": @101, @"type": @0}, @{@"id64": @102, @"type": @0}]}];
			Ivar stIvar = class_getInstanceVariable(MAK4PanelHost.class, "_spaceTargets"),
			     cntIvar = class_getInstanceVariable(MAK4PanelHost.class, "_spaceTargetCount"),
			     dockIvar = class_getInstanceVariable(MAK4PanelHost.class, "_docking");
			size_t two = 2;
			NSMutableArray *panels = [NSMutableArray new], *opaqueLayers = [NSMutableArray new];
			double *poses;
			struct mak4_docking dockSnapshot = {0};
			char key101[48], key102[48];
			NSRect covRegion = mak4_panel_bg_coverage_region(@{@"integrated": @YES, @"floating": @YES}, screen, NO);

			targets[0] = (struct mak4_space_target){screen, screen.frame, disp, 101, 101, 0};
			targets[1] = (struct mak4_space_target){screen, screen.frame, disp, 102, 102, 0};
			mak4_space_key(&targets[0], key101); mak4_space_key(&targets[1], key102);
			memcpy((char *)(__bridge void *)multi + ivar_getOffset(stIvar), &targets, sizeof(targets));
			memcpy((char *)(__bridge void *)multi + ivar_getOffset(cntIvar), &two, sizeof(two));
			[multi setValue:topo forKey:@"_spaceTopology"];
			for (size_t si = 0; si < 2; si++) {
				CALayer *op = nil;
				[panels addObject:make_bg_panel(bg, covRegion, &targets[si], &op)];
				[opaqueLayers addObject:op];
			}
			[multi setValue:panels forKey:@"_windows"];
			[multi adoptDesktop:[multi currentDesktop]];
			[multi setValue:[@{@9001: @[@102]} mutableCopy] forKey:@"_coverageSpaces"];
			[multi updateTouching:@[cov_win(CGRectMake(0, 0, 400, 55), -1, 9001)]];
			memcpy(&dockSnapshot, (char *)(__bridge void *)multi + ivar_getOffset(dockIvar), sizeof(dockSnapshot));
			poses = [multi copyPosesAt:CACurrentMediaTime()];
			check_that(mak4_docking_saved(&dockSnapshot, key102) == 1 &&
			    mak4_docking_saved(&dockSnapshot, key101) == 0 &&
			    ![[multi valueForKey:@"docked"] boolValue] && poses && poses[0] == 1.0 && poses[1] == 0.0,
			    "All-Spaces coverage seeds inactive Space docking and poses without disturbing active Space");
			free(poses);

			[multi setValue:@{@"integrated": @YES, @"floating": @YES, @"panelCovered": @YES} forKey:@"_configuration"];
			[multi setValue:@YES forKey:@"running"];
			[opaqueLayers[0] setOpacity:0.5f]; [opaqueLayers[1] setOpacity:0.5f];
			[multi measure];
			check_that([opaqueLayers[0] opacity] == 0.5f && [opaqueLayers[1] opacity] == 0.5f,
			    "Pure Space switch measure never reapplies background opacity");
			[opaqueLayers[0] setOpacity:0.0f]; [opaqueLayers[1] setOpacity:0.0f];
			[multi scheduleMeasure]; [multi measure];
			check_that([opaqueLayers[0] opacity] == 1.0f && [opaqueLayers[1] opacity] == 1.0f &&
			    [opaqueLayers[0] animationForKey:@"panelOpacity"] != nil &&
			    [opaqueLayers[1] animationForKey:@"panelOpacity"] == nil,
			    "Coverage update animates current Space opacity and settles inactive Spaces immediately");
			[opaqueLayers[0] setOpacity:0.0f]; [opaqueLayers[1] setOpacity:0.0f];
			[multi setValue:@YES forKey:@"appearanceSwitch"]; [multi scheduleMeasure]; [multi measure];
			check_that([opaqueLayers[0] opacity] == 1.0f && [opaqueLayers[1] opacity] == 1.0f &&
			    ![opaqueLayers[0] animationForKey:@"panelOpacity"] && ![opaqueLayers[1] animationForKey:@"panelOpacity"],
			    "Appearance switch settles all Spaces without animation");
			[multi stop];
		}
	}
	return check_finish("Panel docking state");
}

static int
updateSchedule(NSString *root)
{
	UpdateScheduleFixture *host = [[UpdateScheduleFixture alloc] initWithRoot:root
	    configuration:@{@"panelCovered": @NO}];

	host.coordinatesStatus = NO;
	[host setValue:@YES forKey:@"running"];
	[host scheduleMeasure];
	[host scheduleFrameRefreshWithCoverage:NO];
	test_pump_app_for(.04);
	check_that([[host valueForKey:@"snapshots"] unsignedLongValue] == 1,
	    "Measure before frame refresh consumes coverage only once");
	[host scheduleFrameRefresh];
	[host scheduleMeasure];
	test_pump_app_for(.04);
	check_that([[host valueForKey:@"snapshots"] unsignedLongValue] == 2,
	    "Frame refresh before measure consumes coverage only once");
	[host scheduleMeasure];
	[host measure];
	[host scheduleFrameRefreshWithCoverage:NO];
	test_pump_app_for(.04);
	check_that([[host valueForKey:@"snapshots"] unsignedLongValue] == 3,
	    "A synchronous Space measurement survives the later frame refresh");
	[host scheduleFrameRefreshWithCoverage:NO];
	[host scheduleFrameRefresh];
	test_pump_app_for(.04);
	check_that([[host valueForKey:@"snapshots"] unsignedLongValue] == 4,
	    "A new window invalidates coverage even with a refresh already queued");

	static const struct { uint32_t ev; unsigned long snaps, notices; int dirty; const char *msg; } evs[] = {
		{0x330, 4, 0, 0, "Space-departure notification 0x330 is ignored"},
		{0x32b, 4, 0, 0, "Window event 0x32b refreshes frames without invalidating coverage"},
		{0x324, 5, 1, 1, "Window event 0x324 schedules and completes coverage update"},
		{0x326, 6, 2, 1, "Window event 0x326 triggers a coverage update"},
	};
	[host handleApplicationActivated]; test_pump_app_for(.04);
	check_that([[host valueForKey:@"snapshots"] unsignedLongValue] == 4 && ![host coverageDirty],
	    "Application activation refreshes front menus without marking coverage dirty");
	for (size_t i = 0; i < TEST_LEN(evs); i++) {
		[host handleWindowEvent:evs[i].ev];
		if (evs[i].dirty) check_that([host coverageDirty], evs[i].msg);
		test_pump_app_for(.04);
		check_that([[host valueForKey:@"snapshots"] unsignedLongValue] == evs[i].snaps &&
		    [[host valueForKey:@"coverageNotices"] unsignedLongValue] == evs[i].notices &&
		    ![host coverageDirty], evs[i].msg);
	}
	[host handleActiveSpaceDidChange];
	check_that(![host coverageDirty], "Active Space change does not mark coverage dirty");
	test_pump_app_for(.04);
	check_that([[host valueForKey:@"snapshots"] unsignedLongValue] == 6,
	    "Active Space change causes zero post-switch coverage snapshots");

	{
		NSPanel *p = [[NSPanel alloc] initWithContentRect:NSMakeRect(-20000, -20000, 40, 20)
		    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
		NSHashTable *unoccluded = [host valueForKey:@"_unoccludedWindows"];
		p.releasedWhenClosed = NO;
		[[host valueForKey:@"_windows"] addObject:p];
		[host updateOcclusionForWindow:p];
		check_that(unoccluded.count == 0, "Hidden panel stays out of unoccluded set");
		[host closeWindows:@[p] finishMenu:NO];
		[[host valueForKey:@"_windows"] removeAllObjects];
		check_that(unoccluded.count == 0, "Closing windows cleans up occlusion state");
	}
	[host setValue:@NO forKey:@"running"];
	{
		SourceLayoutFixture *anim = [[SourceLayoutFixture alloc]
		    initWithRoot:root configuration:@{@"integrated": @YES, @"floating": @YES}
		    menubarOnly:YES];
		Ivar motionIvar = class_getInstanceVariable(MAK4PanelHost.class, "_floatingAnimation");
		struct mak4_panel_motion motion = {0};

		anim.coordinatesStatus = NO;
		[anim setValue:@YES forKey:@"running"];
		[anim adoptDesktop:@"desktop-a"];
		[anim setTouching:YES];
		check_that(motionIvar != NULL, "Floating motion ivar exists");
		[anim layoutPanels];
		check_that(anim.layoutPosts == 0 &&
		    [[anim valueForKey:@"_sourceLayoutsDeferred"] boolValue],
		    "Active floating animation defers postSourceLayouts during layoutPanels");
		[anim animatePanel];
		check_that(anim.layoutPosts == 0 &&
		    [[anim valueForKey:@"_sourceLayoutsDeferred"] boolValue],
		    "Mid-animation frames do not fire postSourceLayouts");
		memcpy(&motion, (char *)(__bridge void *)anim + ivar_getOffset(motionIvar), sizeof(motion));
		motion.started -= 1.0;
		memcpy((char *)(__bridge void *)anim + ivar_getOffset(motionIvar), &motion, sizeof(motion));
		[anim animatePanel];
		check_that(anim.layoutPosts == 1 &&
		    ![[anim valueForKey:@"_sourceLayoutsDeferred"] boolValue],
		    "Settled final frame flushes deferred postSourceLayouts once");
		[anim setValue:@YES forKey:@"_sourceLayoutsDeferred"];
		[anim animatePanel];
		check_that(anim.layoutPosts == 2 &&
		    ![[anim valueForKey:@"_sourceLayoutsDeferred"] boolValue],
		    "Settled frame with unchanged rounded gap flushes deferred postSourceLayouts");
		[anim animatePanel];
		check_that(anim.layoutPosts == 2,
		    "Repeated animatePanel after settle does not repost source layouts");
		[anim layoutPanels];
		check_that(anim.layoutPosts == 3,
		    "Discrete layoutPanels after settle posts source layouts immediately");
		[anim stop];
	}
	return check_finish("Panel update scheduling");
}

static int
ownerWatch(NSString *root)
{
	__weak MAK4PanelHost *released = nil;
	struct mak4_window_events *events;

	@autoreleasepool {
		MAK4PanelHost *host = [[MAK4PanelHost alloc] initWithRoot:root configuration:@{}];
		NSDictionary *watches;
		NSValue *token;
		int same;
		NSMutableDictionary *rebinds;

		released = host;
		[host watchOwner:getpid()];
		watches = [host valueForKey:@"ownerExits"];
		token = watches[@(getpid())];
		same = token.pointerValue != NULL;
		for (unsigned i = 0; i < 1000; i++) {
			[host watchOwner:getpid()];
			same &= (watches[@(getpid())] == token);
		}
		check_that(same && watches.count == 1,
		    "Host announcements retain one watcher and one token for an unchanged process");
		rebinds = [host valueForKey:@"statusRebinds"];
		rebinds[@(getpid())] = @123;
		[host statusChanged:[NSString stringWithFormat:@"%d -1", getpid()]];
		check_that(rebinds.count == 0 && watches.count == 0,
		    "Retired status owners release rebind state and their exit watcher");
		[host statusChanged:[NSString stringWithFormat:@"%d 0", getpid()]];
		check_that(watches.count == 1,
		    "A retired owner can announce a new item and receive a fresh watcher");
		[host statusChanged:[NSString stringWithFormat:@"%d -1", getpid()]];
	}
	@autoreleasepool {
		UpdateScheduleFixture *host = [[UpdateScheduleFixture alloc] initWithRoot:root configuration:@{}];
		NSTask *transient = [NSTask launchedTaskWithLaunchPath:@"/bin/sleep" arguments:@[@"0.2"]];
		pid_t gone = transient.processIdentifier;
		NSDictionary *tray, *menus, *watches;

		host.coordinatesStatus = YES;
		[host remoteChanged:mak4_remote_encode(@{@"pid": @(gone),
		    @"surfaces": @[@{@"window": @125, @"context": @0, @"x": @-32,
		    @"y": @0, @"width": @32, @"height": @48}]}) kind:@"tray"];
		[host remoteChanged:mak4_remote_encode(@{@"pid": @(gone), @"end": @100, @"surfaces": @[]})
		    kind:@"menu"];
		tray = [host valueForKey:@"traySurfaces"];
		menus = [host valueForKey:@"menuSurfaces"];
		watches = [host valueForKey:@"ownerExits"];
		check_that(tray[@(gone)] && menus[@(gone)] && watches[@(gone)],
		    "A publishing owner's tray and menu content is held and watched");
		[transient waitUntilExit];
		test_pump_app_until(^BOOL{ return !tray[@(gone)] && !menus[@(gone)]; }, 2);
		check_that(!tray[@(gone)] && !menus[@(gone)] && !watches[@(gone)],
		    "An owner's tray and menu content leaves with its process");
		host.coordinatesStatus = NO;
	}
	test_pump_app_for(.04);
	check_that(released == nil, "Exit watcher callbacks do not retain the host after teardown");
	@autoreleasepool {
		MAK4PanelHost *host = [[MAK4PanelHost alloc] initWithRoot:root configuration:@{}];
		struct mak4_window_events *ev = mak4_window_events_start(
		    ^(uint32_t type, uint32_t window) { (void)type; (void)window; });
		Ivar field = class_getInstanceVariable(MAK4PanelHost.class, "_windowEvents");
		check_that(ev && field, "Coverage watcher can belong to an unstarted host");
		if (ev && field)
			memcpy((char *)(__bridge void *)host + ivar_getOffset(field), &ev, sizeof(ev));
		else
			mak4_window_events_stop(ev);
	}
	events = mak4_window_events_start(^(uint32_t type, uint32_t window) { (void)type; (void)window; });
	check_that(events != NULL, "Host deallocation releases coverage subscriptions without an explicit stop");
	mak4_window_events_stop(events);
	return check_finish("Panel owner watcher");
}

static int
statusStartup(NSString *root)
{
	check_that(class_getInstanceVariable(MAK4PanelHost.class, "_statusScanTimer") == NULL,
	    "Periodic 5s status scan timer removed");
	{
		NSString *tmpRoot = test_mkdtemp_ns();
		const char *prevTmp = getenv("TMPDIR");
		NSString *savedTmp = prevTmp ? @(prevTmp) : nil;
		setenv("TMPDIR", tmpRoot.fileSystemRepresentation, 1);
		StatusStartupFixture *ev = [[StatusStartupFixture alloc]
		    initWithRoot:root configuration:@{} menubarOnly:YES];
		[ev handleApplicationLaunched:nil];
		[ev handleApplicationTerminated:0];
		check_that(ev.completions == 2,
		    "Launch and termination events trigger status owner discovery");
		MAK4PanelHost *coalesce = [[MAK4PanelHost alloc]
		    initWithRoot:root configuration:@{} menubarOnly:YES];
		coalesce.ownsSessionEndpoint = YES;
		coalesce.coordinatesStatus = YES;
		[coalesce setValue:@YES forKey:@"_running"];
		[coalesce setValue:@YES forKey:@"_statusScanPending"];
		[coalesce statusItemsChanged];
		check_that([[coalesce valueForKey:@"_statusScanQueued"] boolValue],
		    "In-flight status discovery coalesces subsequent events");
		[coalesce setValue:@NO forKey:@"_running"];
		[coalesce stop];
		[ev setValue:@NO forKey:@"_running"];
		[ev stop];
		test_pump_app_for(.05);
		if (savedTmp) setenv("TMPDIR", savedTmp.UTF8String, 1);
		else unsetenv("TMPDIR");
		test_rmtree(tmpRoot.UTF8String);
	}
	for (unsigned mode = 0; mode < 2; mode++) {
		pid_t controller = fork();
		NSString *token;
		StatusStartupFixture *host;

		check_that(controller >= 0, "Startup controller fixture starts");
		if (controller < 0) return check_finish("Panel initial status setup");
		if (!controller) for (;;) pause();
		token = [NSString stringWithFormat:@"%d.%llu", controller,
		    (unsigned long long)mak4_status_owner_birth(controller)];
		setenv("MAK4_STATUS_SETUP", token.UTF8String, 1);
		host = [[StatusStartupFixture alloc] initWithRoot:root configuration:@{}];
		[host beginStatusStartup];
		test_pump_app_for(.02);
		check_that(host.completions == 0, "Initial controller owns discovery before completion");
		if (!mode) {
			NSString *notice = [@"org.mak4.panel.status-setup." stringByAppendingString:token];
			notify_post(notice.UTF8String);
			test_pump_app_for(.05);
			check_that(host.completions == 1, "Setup completion resumes deferred discovery");
			notify_post(notice.UTF8String);
			test_pump_app_for(.02);
			check_that(host.completions == 1, "Repeated completion does not rediscover owners");
		}
		kill(controller, SIGTERM);
		waitpid(controller, NULL, 0);
		test_pump_app_for(.05);
		check_that(host.completions == 1, mode ?
		    "Controller exit resumes deferred discovery" :
		    "Controller exit after completion does not rediscover owners");
		[host stop];
	}
	unsetenv("MAK4_STATUS_SETUP");
	return check_finish("Panel initial status setup");
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		if (argc != 3) return 2;
		test_app_init(0);
		if (!strcmp(argv[2], "--docking-state-only")) return dockingState(@(argv[1]));
		if (!strcmp(argv[2], "--owner-watch-only")) return ownerWatch(@(argv[1]));
		if (!strcmp(argv[2], "--update-schedule-only")) return updateSchedule(@(argv[1]));
		if (!strcmp(argv[2], "--status-startup-only")) return statusStartup(@(argv[1]));
		return 2;
	}
}
