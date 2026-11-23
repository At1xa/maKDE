/* One KDE/Plasma composition per native menu Space. Menu and tray owners
 * supply local rendering contexts; this host owns geometry, animation and hit
 * placement for the complete panel. */
#import "panel-host.h"
#import "preview.h"
#import "ax-menu-view.h"
#import "dock-badges.h"
#import "fade-sources.h"
#import "remote-view.h"
#import "source-layout.h"
#import "tray-layout.h"
#import "../menubar/panel-background.h"
#import <QuartzCore/QuartzCore.h>
#include <dlfcn.h>
#include <libproc.h>
#include <mach-o/loader.h>
#include <math.h>
#include <notify.h>
#include <objc/runtime.h>
#include <stdlib.h>
#include <string.h>

#include "../asset-path.h"
#include "../dock/app-menu.h"
#include "../dock/fade-channel.h"
#include "../dock/frame.h"
#include "../menubar/menu-notice.h"
#include "../menubar/native-overview.h"
#include "../menubar/panel-image.h"
#include "../menubar/panel-material.h"
#include "../menubar/remote.h"
#include "../menubar/reveal-state.h"
#include "../menubar/skylight-build.h"
#include "../menubar/spaces.h"
#include "../menubar/status-pixels.h"
#include "../menubar/status-transport.h"
#include "../menubar/window-coverage.h"
#include "../objc.h"
#include "applet-hover.h"
#include "composition-cache.h"
#include "dock-session.h"
#include "docking.h"
#include "host-state.h"
#include "input-region.h"
#include "menu-query.h"
#include "minimize-targets.h"
#include "owner-watch.h"
#include "ready.h"
#include "retired-keys.h"
#include "reveal-events.h"
#include "source-layout-state.h"
#include "space-fronts.h"
#include "space-state.h"
#include "status-discovery.h"
#include "status-launch.h"
#include "status-notice.h"
#include "status-record.h"
#include "status-startup.h"
#include "tray-applets.h"
#include "update-schedule.h"
#include "window-events.h"
#include "window-moves.h"
#include "window-spaces.h"

AXError (*mak4_panel_host_ax_copy)(AXUIElementRef, CFStringRef, CFTypeRef *) =
    AXUIElementCopyAttributeValue;

/* MAK4_TIMING=1: milliseconds since host start at each milestone. */
static double hostStarted;
static char fallbackKey;
static NSString *const menuNotification = @"org.mak4.panel.menu";

static void
milestone(const char *name)
{
	const char *env = getenv("MAK4_TIMING");

	if (!env || !*env)
		return;
	fprintf(stderr, "panel host %6.1f ms %s\n",
	    (NSProcessInfo.processInfo.systemUptime - hostStarted) * 1000.0,
	    name);
}

static void
host_need(int cond, const char *reason)
{
	if (!cond)
		[NSException raise:NSGenericException format:@"%s",
		    reason ? reason : "Panel host error"];
}

@implementation MAK4PanelHost {
	NSString *_root;
	NSDictionary *_configuration;
	MAK4DockItems *_model;
	MAK4DockBadges *_badges;
	unsigned _dockHandoffs;
	unsigned _badgeRestarts;
	NSMutableArray<NSPanel *> *_windows;
	NSArray<NSScreen *> *_screens;
	struct mak4_space_target *_spaceTargets;
	size_t _spaceTargetCount;
	NSString *_presentationKey;
	MAK4PanelBackground *_background;
	struct mak4_host_state _hostState;
	NSArray *_spaceTopology;
	NSIndexSet *_currentPanels;
	BOOL _running;
	struct mak4_update_schedule _updates;
	struct mak4_status_notice *_statusRegistrations;
	dispatch_source_t _statusScanTimer;
	BOOL _statusScanPending;
	NSMutableSet<NSNumber *> *_statusPending;
	struct mak4_status_launches *_statusLaunches;
	struct mak4_status_startup _statusStartup;
	struct mak4_owner_watch *_statusStartupWatch;
	int _statusStartupToken;
	BOOL _statusStartupWatched;
	struct mak4_window_events *_windowEvents;
	NSMutableArray *_observers;
	NSMutableArray *_workspaceObservers;
	id _menuObserver;
	BOOL _appearanceSwitch;
	struct mak4_window_moves *_moves;
	struct mak4_space_state _spaceState;
	NSString *_frontsSent;
	BOOL _docked;
	struct mak4_docking _docking;
	struct mak4_dock_session *_dockSession;
	struct mak4_owner_watch *_dockWatch;
	pid_t _dockPid;
	BOOL _dockReady;
	BOOL _watchingApplets;
	BOOL _keyboardActive;
	BOOL _awaitingDock;
	struct mak4_panel_motion _floatingAnimation;
	CADisplayLink *_floatingDisplayLink;
	BOOL _windowsDirty;
	BOOL _frontDirty;
	double *_panelReveals;
	size_t _panelRevealCount;
	unsigned long _animationFrames;
	double _animationMax;
	NSArray *_coverage;
	NSMutableDictionary<NSNumber *, NSArray *> *_coverageSpaces;
	unsigned long _snapshots;
	struct mak4_reveal_events *_revealEvents;
	unsigned long _dockings;
	unsigned long _coverageNotices;
	NSUInteger _generation;
	pid_t _fallbackPid;
	NSArray *_fallbackItems;
	struct mak4_menu_query *_fallbackQuery;
	NSArray *_trayLayout;
	MAK4FadeSources *_fadeSources;
	double _trayWidth;
	int _trayThickness;
	id _statusObserver;
	id _trayObserver;
	id _remoteMenuObserver;
	NSMutableDictionary<NSNumber *, NSArray *> *_traySurfaces;
	NSMutableDictionary<NSNumber *, NSMutableDictionary<NSNumber *, id> *>
	    *_trayPixels;
	NSMutableDictionary<NSNumber *, NSValue *> *_ownerExits;
	mach_port_t _trayPixelPort;
	struct mak4_status_host *_trayTransport;
	BOOL _receivingStatusCapability;
	NSMutableDictionary<NSNumber *, NSNumber *> *_statusRebinds;
	unsigned long _trayPixelRejects;
	dispatch_source_t _trayPixelSource;
	MAK4SourceLayouts *_sourceLayouts;
	NSMutableDictionary<NSNumber *, NSArray *> *_menuSurfaces;
	NSUInteger _fallbackToken;
	struct mak4_overview _overview;
	dispatch_group_t _backgroundPrepare;
	BOOL _menubarOnly;
}

- (void)dealloc
{
	mak4_overview_stop(&_overview);
	mak4_status_notice_stop(_statusRegistrations);
	if (_statusScanTimer)
		dispatch_source_cancel(_statusScanTimer);
	mak4_window_events_stop(_windowEvents);
	mak4_window_moves_destroy(_moves);
	if (_watchingApplets)
		tray_applets_unwatch();
	mak4_menu_query_stop(_fallbackQuery);
	mak4_dock_session_stop(_dockSession);
	mak4_owner_watch_stop(_dockWatch);
	[self stopAwaitingDock];
	mak4_docking_clear(&_docking);
	mak4_space_clear(&_spaceState);
	mak4_status_launches_stop(_statusLaunches);
	mak4_status_host_stop(_trayTransport);
	for (NSValue *watch in _ownerExits.allValues)
		mak4_owner_watch_stop(
		    (struct mak4_owner_watch *)watch.pointerValue);
	if (_trayPixelSource)
		dispatch_source_cancel(_trayPixelSource);
	mak4_host_state_clear(&_hostState);
	free(_spaceTargets);
	free(_panelReveals);
}

- (instancetype)initWithRoot:(NSString *)root
               configuration:(NSDictionary *)configuration
{
	return [self initWithRoot:root configuration:configuration
	              menubarOnly:NO];
}

- (instancetype)initWithRoot:(NSString *)root
               configuration:(NSDictionary *)configuration
                 menubarOnly:(BOOL)menubarOnly
{
	if ((self = [super init])) {
		NSMutableDictionary *config;
		NSArray *assetKeys;

		_menubarOnly = menubarOnly;
		_floatingAnimation = (struct mak4_panel_motion){1, 1, 0};
		_root = root;
		config = [configuration mutableCopy];
		assetKeys = menubarOnly ? @[@"panelAssets"] :
		    @[@"panelAssets", @"taskAssets"];
		for (NSString *key in assetKeys) {
			NSString *path = config[key] ?:
			    ([key isEqual:@"panelAssets"] ? @"assets/panel" :
			    @"assets/tasks");
			char legacy[PATH_MAX];

			host_need([path isKindOfClass:NSString.class] &&
			    path.length, "theme asset directory must be a path");
			path = @(mak4_asset_path(path.fileSystemRepresentation,
			    legacy, sizeof(legacy)));
			config[key] = path.isAbsolutePath ? path :
			    [root stringByAppendingPathComponent:path];
		}
		_configuration = config;
		if (!menubarOnly)
			_model = [MAK4DockItems new];
		_windows = [NSMutableArray new];
		_background = [MAK4PanelBackground new];
		_coordinatesStatus = YES;
		_traySurfaces = [NSMutableDictionary new];
		_fadeSources = [MAK4FadeSources new];
		_trayPixels = [NSMutableDictionary new];
		_statusRebinds = [NSMutableDictionary new];
		_ownerExits = [NSMutableDictionary new];
		_sourceLayouts = [MAK4SourceLayouts new];
		_menuSurfaces = [NSMutableDictionary new];
	}
	return self;
}

- (NSView *)compositionIn:(NSPanel *)window
{
	for (NSView *view in window.contentView.subviews)
		if ([view.identifier isEqual:@"mak4.panel-body"])
			return view;
	return nil;
}

- (MAK4PanelPreview *)viewIn:(NSPanel *)window
{
	for (NSView *view in [self compositionIn:window].subviews)
		if ([view isKindOfClass:MAK4PanelPreview.class])
			return (MAK4PanelPreview *)view;
	return nil;
}

- (BOOL)overviewActive { return mak4_overview_active(&_overview) != 0; }

- (NSString *)fadeWindows
{
	NSMutableString *result = [NSMutableString new];
	uint64_t current = 0;

	for (NSPanel *window in _windows) {
		struct mak4_space_target target = {0};

		mak4_space_binding(window, &target);
		if (_spaceTargetCount &&
		    target.display == _spaceTargets[0].display &&
		    mak4_space_current(&target, _spaceTopology))
			current = target.parent;
		[result appendFormat:@"%u %llu\n", (uint32_t)window.windowNumber,
		    (unsigned long long)target.parent];
	}
	if (_running)
		[result appendString:[_fadeSources windowsOnSpace:current]];
	return result;
}

- (void)publishFadeWindows
{
	NSData *data;
	int published;

	if (_menubarOnly || !self.ownsSessionEndpoint)
		return;
	_fadeSources.publicationPending = YES;
	data = [[self fadeWindows] dataUsingEncoding:NSUTF8StringEncoding];
	published = mak4_fade_channel_publish((const char *)data.bytes,
	    (size_t)data.length);
	if (published)
		_fadeSources.publicationPending = NO;
}

- (NSString *)status
{
	NSMutableString *report = [NSMutableString stringWithFormat:
	    @"PASS: panel host replies; pid=%d space=%llu front=%d "
	    @"overview=%d\n", getpid(),
	    (unsigned long long)mak4_native_space(),
	    NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier,
	    mak4_overview_active(&_overview)];
	double *poses = NULL;
	NSUInteger i;

	if (!_menubarOnly) {
		NSArray<NSRunningApplication *> *nativeDocks =
		    [NSRunningApplication
		    runningApplicationsWithBundleIdentifier:@"com.apple.dock"];
		[report appendFormat:@"  nativeDock=%@ pid=%d replacement=%@ "
		    @"appDockMenus=%zu\n",
		    nativeDocks.count ? @"running" : @"stopped",
		    nativeDocks.firstObject.processIdentifier,
		    _dockReady ? @"retired" : @"pending",
		    mak4_app_menu_port_count()];
	}
	[report appendFormat:@"  animationFrames=%lu animationMaxMs=%.3f\n",
	    _animationFrames, _animationMax * 1000.0];
	if (_spaceTargetCount) {
		poses = calloc(_spaceTargetCount, sizeof(*poses));
		if (poses)
			mak4_host_poses(&_docking, _spaceTargets,
			    _spaceTargetCount, _floatingAnimation,
			    CACurrentMediaTime(), poses);
	}
	for (i = 0; i < _windows.count; i++) {
		NSPanel *window = _windows[i];
		uint32_t display = [_screens[i]
		    .deviceDescription[@"NSScreenNumber"] unsignedIntValue];
		struct mak4_surface surf = mak4_surface_for(_configuration,
		    _screens[i].frame, 0, mak4_panel_bg_floatingness());
		NSUInteger trayLayers = 0, menuLayers = 0, rasterLayers = 0;
		NSUInteger appletLayers = 0;
		NSMutableString *trays = [NSMutableString new];
		MAK4PanelPreview *view;

		[report appendFormat:@"  display=%u space=%llu visible=%d "
		    @"onSpace=%d fullscreen=%d wall=%llu frame=%@ pose=%g\n",
		    display, (unsigned long long)_spaceTargets[i].parent,
		    window.visible, window.onActiveSpace,
		    _spaceTargets[i].fullscreen,
		    (unsigned long long)(_spaceTargets[i].fullscreen ?
		    _spaceTargets[i].space : 0),
		    NSStringFromRect(window.frame),
		    (poses && i < _spaceTargetCount) ? poses[i] : -1.0];
		[report appendFormat:@"    panelHeight=%g nativeMenuHeight=%d "
		    @"docked=%d dockings=%lu coverageNotices=%lu "
		    @"watchedApps=%zu windowSnapshots=%lu\n",
		    surf.thickness, mak4_native_menubar_height(display),
		    _docked, _dockings, _coverageNotices,
		    mak4_window_moves_count(_moves), _snapshots];
		for (NSView *child in [self compositionIn:window].subviews) {
			if (![child isKindOfClass:MAK4RemoteSurfaceView.class])
				continue;
			if ([child.identifier hasPrefix:@"tray/"]) {
				MAK4RemoteSurfaceView *rv =
				    (MAK4RemoteSurfaceView *)child;
				NSRect frame = [window convertRectToScreen:
				    [child convertRect:child.bounds
				                toView:nil]];
				CGFloat top =
				    NSMaxY(NSScreen.screens.firstObject.frame);

				trayLayers++;
				if (rv.pixels)
					rasterLayers++;
				if ([rv hasAppletLayer])
					appletLayers++;
				[trays appendFormat:@" %@={%g,%g %gx%g}",
				    child.identifier, NSMinX(frame),
				    top - NSMaxY(frame), NSWidth(frame),
				    NSHeight(frame)];
				if (rv.applet)
					[trays appendFormat:@"=%s",
					    rv.appletShown];
			} else if ([child.identifier isEqual:@"remote-menu"]) {
				menuLayers++;
			}
		}
		[report appendFormat:@"    trayLayers=%lu rasterLayers=%lu "
		    @"appletLayers=%lu pixelRejects=%lu menuLayers=%lu "
		    @"popupEdge=%g%@\n",
		    (unsigned long)trayLayers, (unsigned long)rasterLayers,
		    (unsigned long)appletLayers, _trayPixelRejects,
		    (unsigned long)menuLayers,
		    NSMaxY(NSScreen.screens.firstObject.frame) -
		    [self popupEdge:window], trays];
		view = [self viewIn:window];
		if (_menubarOnly) {
			[report appendFormat:
			    @"    menuStart=%g statusWidth=%g trayRight=%g\n",
			    view.menuStart, [self statusTotal],
			    NSMinX(window.frame) + view.trayRight];
		} else {
			[report appendFormat:
			    @"    tasks=%@ menuStart=%g statusWidth=%g "
			    @"trayRight=%g",
			    NSStringFromRect(view.tasksFrame), view.menuStart,
			    [self statusTotal],
			    NSMinX(window.frame) + view.trayRight];
			for (NSButton *button in view.taskApplet.taskButtons) {
				[report appendFormat:@" [%@ icon=%@]",
				    NSStringFromRect(button.frame),
				    NSStringFromRect([[button
				    valueForKey:@"iconRect"] rectValue])];
			}
			[report appendString:@"\n"];
		}
	}
	free(poses);
	return report;
}

- (NSString *)snapshot:(NSString *)directory
{
	NSMutableString *written = [NSMutableString new];
	NSUInteger i;

	[NSFileManager.defaultManager createDirectoryAtPath:directory
	                        withIntermediateDirectories:YES
	                                         attributes:nil
	                                              error:nil];
	for (i = 0; i < _windows.count; i++) {
		NSView *content = _windows[i].contentView;
		NSBitmapImageRep *rep = [content
		    bitmapImageRepForCachingDisplayInRect:content.bounds];
		NSString *path;

		if (!rep)
			continue;
		[content cacheDisplayInRect:content.bounds
		           toBitmapImageRep:rep];
		path = [directory stringByAppendingPathComponent:
		    [NSString stringWithFormat:@"panel-%lu.png",
		    (unsigned long)i]];
		if ([[rep representationUsingType:NSBitmapImageFileTypePNG
		                       properties:@{}]
		    writeToFile:path atomically:YES])
			[written appendFormat:@"%@ %ldx%ld px for %@\n", path,
			    (long)rep.pixelsWide, (long)rep.pixelsHigh,
			    NSStringFromSize(content.bounds.size)];
	}
	return written;
}

- (MAK4AXMenuView *)fallbackIn:(NSPanel *)window
{
	return objc_getAssociatedObject(window, &fallbackKey);
}

- (void)buildWindows
{
	size_t ntargets, i;
	struct mak4_space_target *targets;
	NSMutableArray<NSPanel *> *previous;
	NSMutableArray<NSScreen *> *expanded;
	NSMutableSet *liveSpaces;
	dispatch_group_t prepare;
	double *poses;
	NSString *bgErr = nil;

	if (!_running)
		return;
	_spaceTopology = mak4_native_managed_displays();
	mak4_space_reveals_reset(&_spaceState);
	ntargets = mak4_space_targets(_spaceTopology, NULL, 0);
	if (!ntargets) {
		if (_windows.count)
			return;
		host_need(0, "Native menu-Space topology unavailable");
	}
	targets = calloc(ntargets, sizeof(*targets));
	host_need(targets != NULL, "Out of memory");
	ntargets = mak4_space_targets(_spaceTopology, targets, ntargets);
	if (!ntargets) {
		free(targets);
		if (_windows.count)
			return;
		host_need(0, "Native menu-Space topology unavailable");
	}

	previous = [_windows mutableCopy];
	_windows = [NSMutableArray new];
	_presentationKey = nil;
	free(_spaceTargets);
	_spaceTargets = targets;
	_spaceTargetCount = ntargets;

	expanded = [NSMutableArray new];
	liveSpaces = [NSMutableSet new];
	for (i = 0; i < ntargets; i++) {
		char key[48];
		[expanded addObject:_spaceTargets[i].screen];
		mak4_space_key(&_spaceTargets[i], key);
		[liveSpaces addObject:@(key)];
	}
	mak4_space_retain(&_spaceState, &_docking,
	    (__bridge CFSetRef)liveSpaces);
	[self postFronts];
	_screens = expanded;

	prepare = _backgroundPrepare;
	_backgroundPrepare = nil;
	if (!prepare)
		prepare = [MAK4PanelBackground prepareAsync:_configuration];
	milestone("background prepare queued");

	for (i = 0; i < ntargets; i++) {
		struct mak4_space_target target = _spaceTargets[i];
		NSScreen *screen = target.screen;
		NSPanel *existing = nil;
		struct mak4_surface surface;
		NSPanel *window;
		NSView *clip, *composition;
		MAK4PanelPreview *view;
		NSMutableDictionary *bodyConfiguration;
		__weak MAK4PanelHost *weakHost = self;
		NSRect body;
		MAK4AXMenuView *fallback;
		double fontSize;

		for (NSPanel *candidate in previous) {
			struct mak4_space_target bound = {0};
			mak4_space_binding(candidate, &bound);
			if (mak4_space_targets_equal(&bound, 1, &target, 1)) {
				existing = candidate;
				break;
			}
		}
		if (existing) {
			mak4_space_bind(existing, &target);
			[previous removeObjectIdenticalTo:existing];
			[_windows addObject:existing];
			continue;
		}
		surface = mak4_panel_bg_surface(_configuration, screen,
		    target.fullscreen != 0);
		window = [[NSPanel alloc]
		    initWithContentRect:surface.window
		              styleMask:NSWindowStyleMaskBorderless |
		                        NSWindowStyleMaskNonactivatingPanel
		                backing:NSBackingStoreBuffered
		                  defer:NO];
		window.identifier = @"mak4.panel";
		window.releasedWhenClosed = NO;
		window.hidesOnDeactivate = NO;
		window.opaque = NO;
		window.backgroundColor = NSColor.clearColor;
		window.hasShadow = NO;
		window.level = MAK4_PANEL_BG_LEVEL;
		window.ignoresMouseEvents = NO;
		window.acceptsMouseMovedEvents = YES;
		mak4_space_bind(window, &target);
		milestone("panel window bound");

		clip = [[NSView alloc] initWithFrame:NSMakeRect(0, 0,
		    NSWidth(surface.window), NSHeight(surface.window))];
		composition = [[NSView alloc] initWithFrame:NSMakeRect(0, 0,
		    NSWidth(surface.frame), surface.thickness)];
		composition.identifier = @"mak4.panel-body";
		composition.wantsLayer = YES;
		[clip addSubview:composition];

		view = [[MAK4PanelPreview alloc] initWithRoot:_root
		                                       model:_model];
		milestone("panel preview initialized");
		view.drawsChrome = YES;
		view.frame = composition.bounds;
		view.accessibilityLabel = @"Panel";
		view.drawsBackground = NO;
		bodyConfiguration = [_configuration mutableCopy];
		bodyConfiguration[@"floating"] = @NO;
		view.surfaceConfiguration = bodyConfiguration;
		view.trayChanged = ^{ [weakHost scheduleRevealMeasure]; };
		view.autoresizingMask = NSViewNotSizable;

		body = composition.bounds;
		fallback = [[MAK4AXMenuView alloc] initWithFrame:body];
		objc_setAssociatedObject(window, &fallbackKey, fallback,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		fontSize = [_configuration[@"fontSize"] ?: @14 doubleValue];
		if (fontSize < 8.0)
			fontSize = 8.0;
		if (fontSize > 32.0)
			fontSize = 32.0;
		fallback.font = [NSFont menuBarFontOfSize:fontSize];
		fallback.foreground = mak4_surface_color(
		    _configuration[@"text"], NSColor.whiteColor);
		fallback.panelAssets = _configuration[@"panelAssets"];
		fallback.highlightedText =
		    mak4_applet_hover_foreground(fallback.foreground);
		fallback.contentLeft = surface.geometry.content.left -
		    surface.geometry.frame.x;
		if (_fallbackPid > 0)
			[fallback showItems:_fallbackItems ?: @[]];
		[composition addSubview:view];
		[composition addSubview:fallback];
		window.contentView = clip;
		[view start];
		milestone("panel preview started");
		[_windows addObject:window];
	}

	for (NSPanel *window in previous) {
		[[self fallbackIn:window] clear];
		[[self viewIn:window] stop];
		window.identifier = nil;
		[window close];
	}
	if (prepare)
		dispatch_group_wait(prepare, DISPATCH_TIME_FOREVER);
	milestone("background prepared");

	poses = calloc(ntargets, sizeof(*poses));
	if (poses) {
		mak4_host_poses(&_docking, _spaceTargets, _spaceTargetCount,
		    _floatingAnimation, CACurrentMediaTime(), poses);
		[_background setPoses:poses count:ntargets];
		free(poses);
	}
	if (![_background updateWithConfig:_configuration
	                           targets:_spaceTargets
	                             count:_spaceTargetCount
	                             hosts:_windows
	                  updateAppearance:NO
	                             error:&bgErr])
		host_need(0, bgErr.UTF8String);
	milestone("panel backgrounds updated");
	[self publishFadeWindows];
	[self scheduleMeasure];
}

- (NSString *)currentDesktop
{
	size_t i;

	for (i = 0; i < _spaceTargetCount; i++) {
		if (!_spaceTargets[i].fullscreen &&
		    mak4_space_current(&_spaceTargets[i], _spaceTopology)) {
			char key[48];
			mak4_space_key(&_spaceTargets[i], key);
			return @(key);
		}
	}
	return @"";
}

- (BOOL)prefersFloatingApplets:(NSPanel *)window
{
	struct mak4_space_target target = {0};
	char key[48];
	BOOL docked;
	NSDictionary *resolved;

	mak4_space_binding(window, &target);
	mak4_space_key(&target, key);
	docked = target.fullscreen || mak4_docking_saved(&_docking, key);
	resolved = mak4_panel_bg_presentation_config(_configuration,
	    target.fullscreen != 0);
	return mak4_surface_config(resolved).floating && !docked;
}

- (CGFloat)popupEdge:(NSPanel *)window { return mak4_panel_popup_edge(window); }

- (CGFloat)popupSpacing:(NSPanel *)window
{
	return mak4_panel_popup_spacing(window);
}

- (void)adoptDesktop:(NSString *)key
{
	const char *ckey = key ? key.UTF8String : "";

	if (!mak4_docking_adopt(&_docking, ckey))
		return;
	_docked = _docking.docked;
	mak4_panel_bg_set_docked(_docked);
	_floatingAnimation = (struct mak4_panel_motion){1, 1, 0};
	_floatingAnimation.from = _floatingAnimation.target = _docked ? 0 : 1;
	mak4_panel_bg_set_floatingness(_floatingAnimation.target);
}

- (void)layoutPanels
{
	double started = CACurrentMediaTime(), displayTime = 0, contentTime = 0;
	double remoteTime = 0, backgroundEnd, commitStart;
	double *poses = NULL;
	double current = mak4_panel_bg_floatingness();
	NSMutableString *key = [NSMutableString new];
	NSUInteger i;

	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	if (_spaceTargetCount) {
		poses = calloc(_spaceTargetCount, sizeof(*poses));
		if (poses) {
			mak4_host_poses(&_docking, _spaceTargets,
			    _spaceTargetCount, _floatingAnimation, started,
			    poses);
			for (i = 0; i < _spaceTargetCount; i++)
				[key appendFormat:@"%d,",
				    (int)lround(MAK4_PANEL_FLOATING_GAP *
				    poses[i])];
		}
	}
	if (![_presentationKey isEqual:key]) {
		NSString *bgErr = nil;
		_presentationKey = key;
		[_background setPoses:poses count:_spaceTargetCount];
		if (![_background updateWithConfig:_configuration
		                           targets:_spaceTargets
		                             count:_spaceTargetCount
		                             hosts:_windows
		                  updateAppearance:NO
		                             error:&bgErr]) {
			free(poses);
			[CATransaction commit];
			host_need(0, bgErr.UTF8String);
		}
	}
	backgroundEnd = CACurrentMediaTime();

	for (i = 0; i < _windows.count; i++) {
		NSPanel *window = _windows[i];
		struct mak4_space_target target = _spaceTargets[i];
		struct mak4_surface surface;
		NSDictionary *popupDict;
		struct mak4_panel_config popupConfig;
		BOOL floatingApplets, inputChanged;
		NSRect baseFrame, frame, body, fallbackFrame;
		double reveal, contentStart, remoteStart, displayStart;
		double menuEnd = 0;
		NSView *composition;
		MAK4PanelPreview *view;
		MAK4AXMenuView *fallback;
		char targetKey[48];
		pid_t owner;

		mak4_panel_bg_set_floatingness((poses && i < _spaceTargetCount) ?
		    poses[i] : current);
		surface = mak4_panel_bg_surface(_configuration, _screens[i],
		    target.fullscreen != 0);
		popupDict = mak4_panel_bg_presentation_config(_configuration,
		    target.fullscreen != 0);
		popupConfig = mak4_surface_config(popupDict);
		floatingApplets = [self prefersFloatingApplets:window];
		mak4_panel_popup_set(window,
		    NSMaxY(target.screen.frame) -
		    mak4_panel_geometry_popup_edge(popupConfig.location,
		    surface.geometry, floatingApplets),
		    floatingApplets ? MAK4_PANEL_LARGE_SPACING : 0);

		baseFrame = [_background baseFrameAtIndex:i];
		frame = baseFrame;
		reveal = i < _panelRevealCount ? _panelReveals[i] : 1.0;
		frame.origin.y += mak4_reveal_travel(reveal, surface.thickness,
		    0, 0, 0);
		inputChanged = !NSEqualRects(window.frame, frame);
		if (inputChanged)
			[window setFrame:frame display:NO];

		composition = [self compositionIn:window];
		contentStart = CACurrentMediaTime();
		body = NSMakeRect(NSMinX(surface.frame) - NSMinX(baseFrame),
		    NSMinY(surface.frame) - NSMinY(baseFrame),
		    NSWidth(surface.frame), surface.thickness);
		if ((inputChanged || !NSEqualRects(composition.frame, body)) &&
		    mak4_panel_input_region((uint32_t)window.windowNumber,
		    CGRectMake(NSMinX(body), NSHeight(window.frame) -
		    NSMaxY(body), NSWidth(body), NSHeight(body)))) {
			free(poses);
			[CATransaction commit];
			host_need(0, "Cannot set panel input region");
		}
		if (!NSEqualRects(composition.frame, body))
			composition.frame = body;

		view = [self viewIn:window];
		if (!NSEqualRects(view.frame, composition.bounds))
			view.frame = composition.bounds;
		mak4_space_key(&target, targetKey);
		owner = mak4_space_owner(&_spaceState, targetKey);
		if (view.taskApplet) {
			view.taskApplet.activePID = @(owner);
			view.taskApplet.popupEdge = [self popupEdge:window];
			view.taskApplet.topEdge =
			    mak4_surface_config(_configuration).location ==
			    MAK4_PANEL_LOCATION_TOP;
		}
		view.menuEnd = mak4_host_menu_end_get(&_hostState, owner,
		    &menuEnd) ? menuEnd : [self fallbackIn:window].menuEnd;
		view.statusWidth = target.display == _spaceTargets[0].display ?
		    [self statusTotal] : 0;
		[view layoutSubtreeIfNeeded];
		contentTime += CACurrentMediaTime() - contentStart;

		remoteStart = CACurrentMediaTime();
		[self layoutRemoteTray:window];
		[self layoutRemoteMenu:window owner:owner];
		remoteTime += CACurrentMediaTime() - remoteStart;

		fallback = [self fallbackIn:window];
		fallbackFrame = composition.bounds;
		fallbackFrame.origin.x = view.menuStart - fallback.contentLeft;
		fallbackFrame.size.width = fmax(0.0,
		    (double)NSMaxX(composition.bounds) - fallbackFrame.origin.x);
		if (!NSEqualRects(fallback.frame, fallbackFrame))
			fallback.frame = fallbackFrame;

		if (reveal <= 0) {
			if (window.visible)
				[window orderOut:nil];
		} else if (!window.visible) {
			[window orderFrontRegardless];
			mak4_panel_material_refresh(window.contentView);
		}
		displayStart = CACurrentMediaTime();
		[window.contentView displayIfNeeded];
		displayTime += CACurrentMediaTime() - displayStart;
	}
	free(poses);
	mak4_panel_bg_set_floatingness(current);
	commitStart = CACurrentMediaTime();
	[CATransaction commit];
	[self postSourceLayouts];
	if (self.ownsSessionEndpoint && !_menubarOnly)
		mak4_minimize_publish((__bridge void *)self);
	if (getenv("MAK4_PROFILE_PANEL")) {
		fprintf(stderr, "panel geometry: background %.3f content %.3f "
		    "remote %.3f display %.3f commit %.3f total %.3f ms\n",
		    (backgroundEnd - started) * 1000.0,
		    contentTime * 1000.0,
		    remoteTime * 1000.0,
		    displayTime * 1000.0,
		    (CACurrentMediaTime() - commitStart) * 1000.0,
		    (CACurrentMediaTime() - started) * 1000.0);
	}
}

- (void)animatePanel
{
	double started, elapsed;
	int previous, next;

	if (!_running || mak4_overview_active(&_overview))
		return;
	started = CACurrentMediaTime();
	previous = (int)lround(MAK4_PANEL_FLOATING_GAP *
	    mak4_panel_bg_floatingness());
	mak4_panel_bg_set_floatingness(
	    mak4_panel_motion_value(_floatingAnimation, started));
	next = (int)lround(MAK4_PANEL_FLOATING_GAP *
	    mak4_panel_bg_floatingness());
	[self scheduleFloatingFrame];
	if (previous != next) {
		[self layoutPanels];
		_animationFrames++;
		elapsed = CACurrentMediaTime() - started;
		if (elapsed > _animationMax)
			_animationMax = elapsed;
	}
}

- (void)measure
{
	size_t nwanted, i;
	NSMutableIndexSet *current;
	pid_t front;
	BOOL announced;

	mak4_update_begin(&_updates, MAK4_UPDATE_MEASURE, 0);
	if (!_running || mak4_overview_active(&_overview))
		return;
	nwanted = mak4_space_targets(_spaceTopology, NULL, 0);
	if (nwanted) {
		struct mak4_space_target *wanted = calloc(nwanted,
		    sizeof(*wanted));
		if (wanted) {
			nwanted = mak4_space_targets(_spaceTopology, wanted,
			    nwanted);
			if (nwanted && !mak4_space_targets_equal(wanted,
			    nwanted, _spaceTargets, _spaceTargetCount))
				[self buildWindows];
			free(wanted);
		}
	}
	[self adoptDesktop:[self currentDesktop]];
	if (mak4_update_coverage(&_updates)) {
		_snapshots++;
		_coverageSpaces = [NSMutableDictionary new];
		_coverage = [MAK4PanelBackground coverage:_configuration];
		[self updateTouching:_coverage];
	}
	mak4_panel_bg_set_floatingness(
	    mak4_panel_motion_value(_floatingAnimation, CACurrentMediaTime()));
	[self scheduleFloatingFrame];
	front = NSWorkspace.sharedWorkspace.frontmostApplication
	    .processIdentifier;
	announced = mak4_host_menu_end_has(&_hostState, front);
	[self updateFallback:announced ? 0 : front];

	free(_panelReveals);
	_panelReveals = _spaceTargetCount ?
	    calloc(_spaceTargetCount, sizeof(*_panelReveals)) : NULL;
	_panelRevealCount = _panelReveals ? _spaceTargetCount : 0;
	current = [NSMutableIndexSet new];
	for (i = 0; i < _spaceTargetCount; i++) {
		BOOL active = mak4_space_current(&_spaceTargets[i],
		    _spaceTopology);
		double reveal = 1.0;
		char key[48];

		if (active)
			[current addIndex:i];
		mak4_space_key(&_spaceTargets[i], key);
		if (_spaceTargets[i].fullscreen) {
			reveal = 0.0;
			if (active)
				reveal = mak4_space_reveal(&_spaceState, key,
				    _spaceTargets[i].space, 0);
		}
		if (_panelReveals)
			_panelReveals[i] = reveal;
		mak4_space_select_owner(&_spaceState, key, active ? front : 0);
	}
	_currentPanels = current;
	[self layoutPanels];
	__weak MAK4PanelHost *weak = self;
	[_background applyAppearance:_configuration
	                    coverage:_coverage
	                     indices:current
	                     covered:^BOOL(NSRect region, uint64_t space) {
		MAK4PanelHost *owner = weak;
		return owner ? [owner covers:owner->_coverage region:region
		                       space:space] : NO;
	}
	                     animate:!_appearanceSwitch];
	_appearanceSwitch = NO;
	[self postStatusLayout];
	[self scheduleFloatingFrame];
}

- (BOOL)covers:(NSArray *)list region:(NSRect)region space:(uint64_t)space
{
	return [self covers:list region:region space:space touching:NULL
	              count:NULL cap:0];
}

- (BOOL)covers:(NSArray *)list
        region:(NSRect)region
         space:(uint64_t)space
      touching:(uint32_t **)touching
         count:(size_t *)count
           cap:(size_t)cap
{
	double reference = mak4_coverage_primary_height();
	BOOL covered = NO;

	for (NSDictionary *info in list) {
		NSNumber *window;
		BOOL here;

		if (!mak4_window_covers((__bridge CFDictionaryRef)info,
		    NSRectToCGRect(region), reference))
			continue;
		window = info[(id)kCGWindowNumber];
		here = !space;
		if (!here) {
			NSArray *spaces = _coverageSpaces[window];
			if (!spaces) {
				spaces = CFBridgingRelease(
				    mak4_window_spaces(window.unsignedIntValue));
				if (!spaces)
					continue;
				_coverageSpaces[window] = spaces;
			}
			for (NSNumber *candidate in spaces) {
				if (candidate.unsignedLongLongValue == space) {
					here = YES;
					break;
				}
			}
		}
		if (!here)
			continue;
		covered = YES;
		if (!touching)
			return YES;
		if (*count == cap) {
			size_t next = cap ? cap * 2 : 16;
			uint32_t *grown = realloc(*touching,
			    next * sizeof(**touching));
			if (!grown)
				continue;
			*touching = grown;
			cap = next;
		}
		(*touching)[(*count)++] = window.unsignedIntValue;
	}
	return covered;
}

- (void)updateTouching:(NSArray *)coverage
{
	BOOL touching = NO;
	uint32_t *windows = NULL;
	size_t count = 0, cap = 0;

	if (!_docking.desktop || !*_docking.desktop)
		return;
	if ([_configuration[@"integrated"] boolValue] &&
	    [_configuration[@"floating"] boolValue]) {
		NSArray *list = coverage ?:
		    CFBridgingRelease(mak4_coverage_windows());
		size_t i;

		for (NSDictionary *window in list) {
			if ([window[(__bridge id)kCGWindowLayer] intValue] == 0)
				mak4_window_moves_watch(_moves,
				    [window[(__bridge id)kCGWindowOwnerPID]
				    intValue]);
		}
		for (i = 0; i < _spaceTargetCount; i++) {
			struct mak4_space_target target = _spaceTargets[i];
			NSRect screen, region;
			struct mak4_surface floating;

			if (target.fullscreen || !target.screen ||
			    !mak4_space_current(&target, _spaceTopology))
				continue;
			screen = target.screen.frame;
			floating = mak4_surface_layout(_configuration, screen,
			    mak4_panel_bg_fixed_margins(_configuration, NULL));
			region = NSRectFromCGRect(mak4_coverage_region(
			    NSRectToCGRect(floating.window),
			    NSRectToCGRect(screen),
			    mak4_panel_bg_location(_configuration), 1));
			if ([self covers:list region:region space:target.space
			        touching:&windows count:&count cap:cap])
				touching = YES;
		}
	}
	mak4_window_events_watch(_windowEvents, windows, count);
	free(windows);
	[self setTouching:touching];
}

- (void)setTouching:(BOOL)touching
{
	if (!mak4_docking_touch(&_docking, touching))
		return;
	_docked = _docking.docked;
	mak4_panel_bg_set_docked(_docked);
	_dockings++;
	mak4_panel_motion_retarget(&_floatingAnimation, touching,
	    CACurrentMediaTime());
	if (_appearanceSwitch)
		mak4_panel_motion_settle(&_floatingAnimation, touching);
}

- (void)scheduleFloatingFrame
{
	if (!mak4_panel_motion_active(_floatingAnimation,
	    CACurrentMediaTime())) {
		_floatingDisplayLink.paused = YES;
		return;
	}
	if (!_floatingDisplayLink) {
		_floatingDisplayLink = [NSScreen.mainScreen
		    displayLinkWithTarget:self
		                 selector:@selector(floatingFrame:)];
		[_floatingDisplayLink addToRunLoop:NSRunLoop.mainRunLoop
		                           forMode:NSRunLoopCommonModes];
	}
	_floatingDisplayLink.paused = NO;
}

- (void)floatingFrame:(CADisplayLink *)link
{
	if (!_running || mak4_overview_active(&_overview)) {
		link.paused = YES;
		return;
	}
	[self animatePanel];
}

- (void)recordFront
{
	pid_t pid = NSWorkspace.sharedWorkspace.frontmostApplication
	    .processIdentifier;
	size_t ntargets, i;
	struct mak4_space_target *targets;

	if (pid <= 0)
		return;
	mak4_window_moves_watch(_moves, pid);
	ntargets = mak4_space_targets(_spaceTopology, NULL, 0);
	if (ntargets && (targets = calloc(ntargets, sizeof(*targets)))) {
		ntargets = mak4_space_targets(_spaceTopology, targets,
		    ntargets);
		for (i = 0; i < ntargets; i++) {
			if (mak4_space_current(&targets[i], _spaceTopology)) {
				char key[48];
				mak4_space_key(&targets[i], key);
				mak4_space_set_front(&_spaceState, key, pid);
			}
		}
		free(targets);
	}
	[self postFronts];
}

- (void)seedFronts
{
	id topology = _spaceTopology;
	__weak MAK4PanelHost *weak = self;

	[self recordFront];
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
	    ^{
		struct mak4_space_state seeded = {0};
		struct mak4_space_entry *entries;

		mak4_space_seed_fronts(&seeded, topology);
		entries = seeded.entries;
		dispatch_async(dispatch_get_main_queue(), ^{
			struct mak4_space_state incoming = {entries};
			MAK4PanelHost *owner = weak;

			if (owner && owner->_running &&
			    mak4_space_merge_fronts(&owner->_spaceState,
			    &incoming)) {
				[owner postFronts];
				[owner scheduleMeasure];
			}
			mak4_space_clear(&incoming);
		});
	});
}

- (void)postFronts
{
	NSString *message = CFBridgingRelease(mak4_space_fronts(&_spaceState));

	if ([message isEqual:_frontsSent])
		return;
	_frontsSent = message;
	[NSDistributedNotificationCenter.defaultCenter
	    postNotificationName:@"org.mak4.panel.fronts"
	                  object:message
	                userInfo:nil
	      deliverImmediately:YES];
}

- (int)trayThickness
{
	for (NSPanel *window in _windows) {
		struct mak4_space_target target = {0};
		mak4_space_binding(window, &target);
		if (mak4_space_current(&target, _spaceTopology))
			return (int)lround(mak4_panel_bg_surface(_configuration,
			    target.screen, target.fullscreen != 0).thickness);
	}
	return mak4_surface_config(_configuration).thickness;
}

- (NSArray *)trayLayout
{
	int thickness = [self trayThickness];

	if (thickness != _trayThickness) {
		_trayThickness = thickness;
		_trayLayout = nil;
	}
	if (!_trayLayout) {
		NSMutableArray *groups = [NSMutableArray new];
		size_t i;

		for (i = 0; i < _hostState.status_count; i++) {
			pid_t pid = _hostState.statuses[i].pid;
			[groups addObject:@{
			    @"pid": @(pid),
			    @"surfaces": _traySurfaces[@(pid)] ?: @[]
			}];
		}
		if (_running)
			mak4_tray_add_keyboard(groups, _keyboardActive);
		_trayLayout = mak4_tray_layout(groups, thickness, &_trayWidth);
	}
	return _trayLayout;
}

- (double)statusTotal
{
	[self trayLayout];
	return _trayWidth;
}

- (BOOL)sendStatusCommand:(NSString *)port
                  command:(const char *)verb
                 argument:(NSString *)argument
{
	int direct = port.length ? mak4_status_host_command(_trayTransport,
	    port.UTF8String, verb, argument.UTF8String) : -1;

	return direct >= 0 ? direct : mak4_remote_command(port, verb, argument);
}

- (void)remoteChanged:(NSString *)message kind:(NSString *)kind
{
	NSDictionary *data = mak4_remote_decode(message);
	pid_t pid;

	if (![data isKindOfClass:NSDictionary.class] ||
	    ![data[@"pid"] isKindOfClass:NSNumber.class] ||
	    ![data[@"surfaces"] isKindOfClass:NSArray.class])
		return;
	pid = [data[@"pid"] intValue];
	if (pid <= 0)
		return;
	if ([kind isEqual:@"tray"] && !_receivingStatusCapability &&
	    mak4_status_host_has_pid(_trayTransport, pid))
		return;
	if ([kind isEqual:@"tray"]) {
		if (self.coordinatesStatus) {
			NSMutableSet *wanted = [NSMutableSet new];
			NSMutableDictionary *pixels;
			NSArray *retired;

			_traySurfaces[@(pid)] = data[@"surfaces"];
			[self watchOwner:pid];
			if ([_fadeSources updateSurfaces:_traySurfaces])
				[self publishFadeWindows];
			_trayLayout = nil;
			for (NSDictionary *item in data[@"surfaces"]) {
				if ([item isKindOfClass:NSDictionary.class] &&
				    [item[@"port"] isKindOfClass:NSString.class])
					[_sourceLayouts
					    forgetPort:item[@"port"]];
			}
			for (NSDictionary *item in data[@"surfaces"])
				if ([item[@"raster"] boolValue])
					[wanted addObject:item[@"window"]];
			pixels = _trayPixels[@(pid)];
			retired = CFBridgingRelease(mak4_retired_set_keys(
			    (__bridge CFDictionaryRef)pixels,
			    (__bridge CFSetRef)wanted));
			if (retired.count)
				[pixels removeObjectsForKeys:retired];
			if (self.ownsSessionEndpoint)
				[self statusItemsChanged];
		}
	} else if ([kind isEqual:@"menu"]) {
		if (![data[@"end"] isKindOfClass:NSNumber.class])
			return;
		if ([data[@"end"] doubleValue] < 0) {
			[_menuSurfaces removeObjectForKey:@(pid)];
			mak4_host_menu_end_erase(&_hostState, pid);
			[self releaseIdleOwner:pid];
		} else {
			_menuSurfaces[@(pid)] = data[@"surfaces"];
			mak4_host_menu_end_set(&_hostState, pid,
			    [data[@"end"] doubleValue]);
			[self watchOwner:pid];
		}
	} else {
		return;
	}
	[self scheduleRevealMeasure];
}

- (void)layoutRemoteMenu:(NSPanel *)window owner:(pid_t)pid
{
	struct mak4_space_target target = {0};
	char targetKey[48];
	NSDictionary *selected = nil;
	MAK4RemoteSurfaceView *remote = nil;
	MAK4AXMenuView *titles;
	MAK4PanelPreview *view;

	mak4_space_binding(window, &target);
	mak4_space_key(&target, targetKey);
	for (NSDictionary *item in _menuSurfaces[@(pid)]) {
		if ([item[@"target"] isEqual:@(targetKey)]) {
			selected = item;
			break;
		}
	}
	for (NSView *candidate in [self compositionIn:window].subviews) {
		if ([candidate.identifier isEqual:@"remote-menu"]) {
			remote = (MAK4RemoteSurfaceView *)candidate;
			break;
		}
	}
	titles = [self fallbackIn:window];
	view = [self viewIn:window];
	if (!view.contentFits) {
		[remote removeFromSuperview];
		[titles removeFromSuperview];
		return;
	}
	if (!titles.superview)
		[[self compositionIn:window] addSubview:titles];
	if (!selected) {
		[remote removeFromSuperview];
		if (titles.showsOwner)
			[titles clear];
		return;
	}
	if (!remote) {
		remote = [MAK4RemoteSurfaceView new];
		remote.identifier = @"remote-menu";
		[[self compositionIn:window] addSubview:remote];
	}
	remote.owner = pid;
	remote.port = [selected[@"port"] isKindOfClass:NSString.class] ?
	    selected[@"port"] : nil;
	remote.sourceWindow = [selected[@"window"] integerValue];
	remote.frame = NSMakeRect(
	    view.menuStart - [selected[@"inset"] doubleValue], 0,
	    [selected[@"width"] doubleValue],
	    [selected[@"height"] doubleValue]);
	[titles showOwnerTitles:[selected[@"titles"] isKindOfClass:NSArray.class]
	    ? selected[@"titles"] : @[]
	                   port:remote.port
	                 window:remote.sourceWindow
	                   open:[selected[@"open"] integerValue]
	                 offset:titles.contentLeft -
	    [selected[@"inset"] doubleValue]];
}

- (void)layoutRemoteTray:(NSPanel *)window
{
	MAK4PanelPreview *view = [self viewIn:window];
	double right = view.trayRight, bottom = 0;
	struct mak4_space_target target = {0};
	NSArray *items;
	NSColor *color;
	NSMutableSet<NSString *> *wanted;

	mak4_space_binding(window, &target);
	items = (_spaceTargetCount &&
	    target.display == _spaceTargets[0].display) ?
	    [self trayLayout] : @[];
	color = [self fallbackIn:window].foreground;
	if (!mak4_panel_tray_changed([self compositionIn:window], items,
	    NSMakeRect(right, bottom, NSWidth(view.bounds),
	    NSHeight(view.bounds)), color))
		return;
	wanted = [NSMutableSet new];
	for (NSDictionary *item in items) {
		pid_t pid = [item[@"pid"] intValue];
		NSString *key = item[@"key"];
		MAK4RemoteSurfaceView *remote;

		[wanted addObject:key];
		remote = (MAK4RemoteSurfaceView *)mak4_panel_child(
		    [self compositionIn:window], key,
		    ^NSView *{ return [MAK4RemoteSurfaceView new]; });
		[remote configureTrayItem:item
		                   pixels:_trayPixels[@(pid)][item[@"window"]]];
		if (!remote.statusCommand) {
			__weak MAK4PanelHost *weak = self;
			__weak MAK4RemoteSurfaceView *weakRemote = remote;
			remote.statusCommand = ^BOOL(const char *verb,
			    NSString *argument) {
				return [weak sendStatusCommand:weakRemote.port
				                       command:verb
				                      argument:argument];
			};
		}
		if (remote.applet && !remote.port.length && !remote.popupEdge) {
			__weak MAK4PanelHost *weak = self;
			__weak NSPanel *weakWindow = window;
			remote.popupEdge = ^CGFloat {
				return [weak popupEdge:weakWindow];
			};
		}
		if (remote.applet && _trayPixels[@(pid)][item[@"window"]])
			[_trayPixels[@(pid)]
			    removeObjectForKey:item[@"window"]];
		remote.frame = NSMakeRect(right + [item[@"x"] doubleValue],
		    bottom + [item[@"y"] doubleValue],
		    [item[@"width"] doubleValue],
		    [item[@"height"] doubleValue]);
		if (remote.applet) {
			remote.appletColor = color;
			[remote drawApplet];
		}
	}
	mak4_panel_remove_children([self compositionIn:window], wanted);
}

- (void)postSourceLayouts
{
	NSMutableDictionary<NSString *, NSMutableArray *> *layouts =
	    [NSMutableDictionary new];
	NSValue *hiddenFrame = nil;
	NSNumber *hiddenScale = nil;
	NSMutableSet *trayPorts;
	NSUInteger windowIndex;

	for (NSDictionary *surfaces in @[_traySurfaces, _menuSurfaces]) {
		for (NSNumber *pid in surfaces) {
			for (NSDictionary *item in surfaces[pid]) {
				NSString *port = item[@"port"];
				if ([port isKindOfClass:NSString.class] &&
				    port.length && !layouts[port])
					layouts[port] = [NSMutableArray new];
			}
		}
	}
	if (_running && !mak4_overview_active(&_overview)) {
		for (windowIndex = 0; windowIndex < _windows.count;
		    windowIndex++) {
			NSPanel *window = _windows[windowIndex];
			NSNumber *scale = nil, *spacing = nil, *popup = nil;
			BOOL current;

			if (!window.visible)
				continue;
			current = [_currentPanels containsIndex:windowIndex];
			for (NSView *child in
			    [self compositionIn:window].subviews) {
				MAK4RemoteSurfaceView *remote;
				NSRect frame;
				NSValue *cell;
				NSDictionary *placement;

				if (![child isKindOfClass:
				    MAK4RemoteSurfaceView.class])
					continue;
				remote = (MAK4RemoteSurfaceView *)child;
				if (!([remote.identifier hasPrefix:@"tray/"] ||
				    [remote.identifier isEqual:@"remote-menu"])
				    || !remote.port.length ||
				    !layouts[remote.port] || remote.hidden)
					continue;
				if ([remote.identifier hasPrefix:@"tray/"] &&
				    !current)
					continue;
				if (!scale) {
					CGFloat edge = [self popupEdge:window];
					scale = @(window.backingScaleFactor);
					spacing =
					    @([self popupSpacing:window]);
					popup = isfinite(edge) ? @(edge) : nil;
				}
				frame = [window convertRectToScreen:
				    [remote convertRect:remote.bounds
				                 toView:nil]];
				cell = (remote.raster || remote.interactive) &&
				    [remote.identifier hasPrefix:@"tray/"] ?
				    [NSValue valueWithSize:remote.bounds.size] :
				    nil;
				placement = CFBridgingRelease(
				    mak4_layout_placement(
				    (__bridge CFTypeRef)@(remote.sourceWindow),
				    (__bridge CFTypeRef)
				    [NSValue valueWithRect:frame],
				    (__bridge CFTypeRef)scale,
				    (__bridge CFTypeRef)spacing,
				    (__bridge CFTypeRef)popup,
				    (__bridge CFTypeRef)cell, 1,
				    remote.applet != nil));
				if (!placement)
					return;
				[layouts[remote.port] addObject:placement];
			}
		}
	}
	if (_running) {
		for (NSDictionary *item in _trayLayout ?: [self trayLayout]) {
			NSString *port = item[@"port"];
			NSValue *cell;
			NSDictionary *placement;

			if (![item[@"raster"] boolValue] ||
			    ![port isKindOfClass:NSString.class] ||
			    !layouts[port])
				continue;
			if (mak4_layout_has_window(
			    (__bridge CFArrayRef)layouts[port],
			    (__bridge CFTypeRef)item[@"window"]))
				continue;
			if (!hiddenFrame) {
				hiddenFrame = [NSValue valueWithRect:NSZeroRect];
				hiddenScale = @(_windows.count ?
				    _windows.firstObject.backingScaleFactor :
				    NSScreen.mainScreen.backingScaleFactor);
			}
			cell = [NSValue valueWithSize:NSMakeSize(
			    [item[@"width"] doubleValue],
			    [item[@"height"] doubleValue])];
			placement = CFBridgingRelease(mak4_layout_placement(
			    (__bridge CFTypeRef)item[@"window"],
			    (__bridge CFTypeRef)hiddenFrame,
			    (__bridge CFTypeRef)hiddenScale, NULL, NULL,
			    (__bridge CFTypeRef)cell, 0,
			    mak4_panel_tray_applet(item) != nil));
			if (!placement)
				return;
			[layouts[port] addObject:placement];
		}
	}
	trayPorts = [NSMutableSet new];
	for (NSNumber *pid in _traySurfaces) {
		for (NSDictionary *item in _traySurfaces[pid])
			if ([item[@"port"] isKindOfClass:NSString.class])
				[trayPorts addObject:item[@"port"]];
	}
	[_sourceLayouts publish:layouts sender:^BOOL(NSString *port,
	    NSArray *frames) {
		if ([self sendStatusCommand:port command:"remote-layout"
		                   argument:mak4_remote_encode(frames)])
			return YES;
		if (mak4_status_host_has(_trayTransport, port.UTF8String))
			return NO;
		if ([trayPorts containsObject:port]) {
			[NSDistributedNotificationCenter.defaultCenter
			    postNotificationName:mak4_remote_channel(
			    "org.mak4.panel.source-layout")
			                  object:mak4_remote_encode(@{
			                      @"port": port,
			                      @"frames": frames
			                  })
			                userInfo:nil
			      deliverImmediately:YES];
			return YES;
		}
		return NO;
	}];
}

- (void)postStatusLayout
{
	NSPanel *window = nil;
	struct mak4_space_target target = {0};
	int thickness;
	double bodyY = 0, right = 0;
	BOOL visible;
	size_t i;

	if (!self.coordinatesStatus)
		return;
	for (NSPanel *candidate in _windows) {
		struct mak4_space_target t = {0};
		mak4_space_binding(candidate, &t);
		if (mak4_space_current(&t, _spaceTopology)) {
			window = candidate;
			target = t;
			break;
		}
	}
	if (!window)
		return;
	thickness = [self trayThickness];
	visible = window.visible;
	for (i = 0; i < _hostState.status_count; i++) {
		pid_t pid = _hostState.statuses[i].pid;
		char message[160];
		NSString *port;
		int direct;

		snprintf(message, sizeof(message),
		    "%d %.2f %.2f %.2f %d %llu %d", pid, right, bodyY,
		    (double)thickness, visible ? 1 : 0,
		    (unsigned long long)target.parent,
		    mak4_overview_active(&_overview) ? 1 : 0);
		if (!strcmp(mak4_host_status_sent(&_hostState, pid), message))
			continue;
		port = [_traySurfaces[@(pid)].firstObject[@"port"]
		    isKindOfClass:NSString.class] ?
		    _traySurfaces[@(pid)].firstObject[@"port"] : nil;
		direct = mak4_status_host_command_pid(_trayTransport, pid,
		    "remote-status-layout", message);
		if (direct == 1 || (direct < 0 &&
		    [self sendStatusCommand:port command:"remote-status-layout"
		                   argument:@(message)])) {
			mak4_host_status_mark_sent(&_hostState, pid, message);
		} else if (direct < 0) {
			[NSDistributedNotificationCenter.defaultCenter
			    postNotificationName:@"org.mak4.panel.status-layout"
			                  object:@(message)
			                userInfo:nil
			      deliverImmediately:YES];
			mak4_host_status_mark_sent(&_hostState, pid, message);
		}
	}
}

- (void)ownerExited:(pid_t)pid
{
	NSValue *watch = _ownerExits[@(pid)];

	mak4_owner_watch_stop((struct mak4_owner_watch *)watch.pointerValue);
	[_ownerExits removeObjectForKey:@(pid)];
	mak4_window_moves_forget(_moves, pid);
	mak4_space_forget_pid(&_spaceState, pid);
	[self postFronts];
	[self menuChanged:[NSString stringWithFormat:@"%d -1", pid]];
	[self statusOwnerExited:pid];
	[self scheduleFrameRefresh];
}

- (void)statusOwnerExited:(pid_t)pid
{
	char path[PATH_MAX];

	[_statusRebinds removeObjectForKey:@(pid)];
	mak4_status_host_forget(_trayTransport, pid);
	snprintf(path, sizeof(path), "%s/status.pids",
	    [self statusState].fileSystemRepresentation);
	mak4_status_record_forget(path, pid);
	[self statusChanged:[NSString stringWithFormat:@"%d -1", pid]];
}

- (void)watchOwner:(pid_t)pid
{
	NSNumber *key = @(pid);
	NSValue *old = _ownerExits[key];
	struct mak4_owner_watch *previous =
	    (struct mak4_owner_watch *)old.pointerValue;
	__weak MAK4PanelHost *weak = self;
	struct mak4_owner_watch *watch = mak4_owner_watch_update(previous, pid,
	    ^(const struct mak4_owner_watch *token) {
		MAK4PanelHost *owner = weak;
		if (owner && [owner->_ownerExits[key] pointerValue] == token)
			[owner ownerExited:pid];
	});

	if (!watch)
		[_ownerExits removeObjectForKey:key];
	else if (watch != previous)
		_ownerExits[key] = [NSValue valueWithPointer:watch];
}

- (void)releaseIdleOwner:(pid_t)pid
{
	NSNumber *key = @(pid);
	NSValue *watch;

	if (mak4_host_menu_end_has(&_hostState, pid) || _menuSurfaces[key] ||
	    _traySurfaces[key] || _trayPixels[key] ||
	    mak4_host_status_has(&_hostState, pid))
		return;
	watch = _ownerExits[key];
	mak4_owner_watch_stop((struct mak4_owner_watch *)watch.pointerValue);
	[_ownerExits removeObjectForKey:key];
}

- (void)statusChanged:(NSString *)object
{
	NSArray<NSString *> *parts = [object componentsSeparatedByString:@" "];
	pid_t pid;
	double width;

	if (parts.count != 2)
		return;
	pid = (pid_t)parts[0].intValue;
	width = parts[1].doubleValue;
	if (pid <= 0 || !isfinite(width))
		return;
	if (!_receivingStatusCapability &&
	    mak4_status_host_has_pid(_trayTransport, pid))
		return;
	_trayLayout = nil;
	if (width < 0) {
		[_statusRebinds removeObjectForKey:@(pid)];
		mak4_host_status_remove(&_hostState, pid);
		[_traySurfaces removeObjectForKey:@(pid)];
		[_trayPixels removeObjectForKey:@(pid)];
		if ([_fadeSources updateSurfaces:_traySurfaces])
			[self publishFadeWindows];
		[self releaseIdleOwner:pid];
	} else {
		mak4_host_status_add(&_hostState, pid);
		mak4_host_status_invalidate(&_hostState, pid);
		[self watchOwner:pid];
	}
	[self scheduleRevealMeasure];
}

- (void)updateFallback:(pid_t)pid
{
	NSUInteger token;
	__weak MAK4PanelHost *weak = self;

	if (pid == _fallbackPid)
		return;
	mak4_menu_query_stop(_fallbackQuery);
	_fallbackQuery = NULL;
	_fallbackItems = nil;
	_fallbackPid = pid;
	token = ++_fallbackToken;
	for (NSPanel *window in _windows)
		[[self fallbackIn:window] clear];
	if (!pid || pid == getpid())
		return;
	dispatch_async(dispatch_get_main_queue(), ^{
		MAK4PanelHost *owner = weak;
		if (!owner || owner->_fallbackToken != token ||
		    mak4_host_menu_end_has(&owner->_hostState, pid))
			return;
		owner->_fallbackQuery = mak4_menu_query_start(pid,
		    mak4_panel_host_ax_copy, ^(CFArrayRef items) {
			MAK4PanelHost *host = weak;
			if (!host || host->_fallbackToken != token ||
			    mak4_host_menu_end_has(&host->_hostState, pid))
				return;
			host->_fallbackItems = (__bridge NSArray *)items;
			for (NSPanel *window in host->_windows)
				[[host fallbackIn:window]
				    showItems:host->_fallbackItems];
			[host scheduleMeasure];
		});
	});
}

- (BOOL)coverageDirty { return _updates.coverage_dirty != 0; }

- (void)scheduleMeasure
{
	mak4_update_invalidate(&_updates);
	[self scheduleRevealMeasure];
}

- (void)scheduleRevealMeasure
{
	uint64_t ticket = mak4_update_request(&_updates, MAK4_UPDATE_MEASURE,
	    0);
	__weak MAK4PanelHost *weak = self;

	if (!ticket)
		return;
	CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
		MAK4PanelHost *owner = weak;
		if (owner && mak4_update_begin(&owner->_updates,
		    MAK4_UPDATE_MEASURE, ticket))
			[owner measure];
	});
	CFRunLoopWakeUp(CFRunLoopGetMain());
}

- (void)scheduleFrameRefresh { [self scheduleFrameRefreshWithCoverage:YES]; }

- (void)scheduleBuildWindows
{
	_windowsDirty = YES;
	[self scheduleFrameRefresh];
}

- (void)scheduleFrameRefreshWithCoverage:(BOOL)changed
{
	uint64_t ticket = mak4_update_request(&_updates, MAK4_UPDATE_FRAMES,
	    changed);
	__weak MAK4PanelHost *weak = self;

	if (!ticket)
		return;
	CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
		MAK4PanelHost *owner = weak;
		if (!owner || !mak4_update_begin(&owner->_updates,
		    MAK4_UPDATE_FRAMES, ticket))
			return;
		if (owner->_running) {
			if (owner->_windowsDirty) {
				owner->_windowsDirty = NO;
				[owner buildWindows];
			} else {
				owner->_spaceTopology =
				    mak4_native_managed_displays();
			}
			if (owner->_frontDirty) {
				owner->_frontDirty = NO;
				mak4_space_reveals_invalidate(
				    &owner->_spaceState);
				[owner recordFront];
			}
			[owner scheduleRevealMeasure];
		}
	});
	CFRunLoopWakeUp(CFRunLoopGetMain());
}

- (void)menuChanged:(NSString *)object
{
	struct Mak4MenuNotice notice;
	pid_t pid;
	double end;
	BOOL changed;

	if (!mak4_menu_notice(object.UTF8String, &notice))
		return;
	pid = notice.pid;
	end = notice.end;
	if (end < 0) {
		changed = mak4_host_menu_end_has(&_hostState, pid);
		mak4_host_menu_end_erase(&_hostState, pid);
		[_menuSurfaces removeObjectForKey:@(pid)];
		[self releaseIdleOwner:pid];
	} else {
		if (!mak4_host_menu_end_has(&_hostState, pid)) {
			_frontsSent = nil;
			[self postFronts];
		}
		changed = mak4_host_menu_end_set(&_hostState, pid, end) != 0;
		[self watchOwner:pid];
	}
	if (pid == NSWorkspace.sharedWorkspace.frontmostApplication
	    .processIdentifier) {
		if (changed)
			[self scheduleRevealMeasure];
	}
}

- (void)revealSpace:(uint64_t)space
{
	BOOL changed = NO;
	size_t i;

	if (!_running)
		return;
	if (_panelRevealCount != _spaceTargetCount) {
		[self scheduleRevealMeasure];
		return;
	}
	for (i = 0; i < _spaceTargetCount; i++) {
		struct mak4_space_target target = _spaceTargets[i];
		char key[48];
		double amount;
		BOOL restoring;

		if (!target.fullscreen ||
		    (space && target.space != space && target.parent != space) ||
		    ![_currentPanels containsIndex:i])
			continue;
		mak4_space_key(&target, key);
		amount = mak4_space_reveal(&_spaceState, key, target.space, 1);
		if (mak4_overview_active(&_overview))
			continue;
		_panelReveals[i] = amount;
		restoring = amount > 0 && !_windows[i].visible;
		if (mak4_panel_reveal(_windows[i],
		    [_background baseFrameAtIndex:i], amount,
		    NSHeight([self compositionIn:_windows[i]].bounds)))
			changed = YES;
		if (restoring)
			mak4_panel_material_refresh(_windows[i].contentView);
	}
	if (changed)
		[self postSourceLayouts];
}

- (NSString *)statusState
{
	char buf[PATH_MAX];

	mak4_host_status_state_dir_for(_menubarOnly ? "menu-bar-host" : "panel",
	    buf, sizeof(buf));
	return @(buf);
}

- (NSMutableSet<NSNumber *> *)hostedStatusOwners
{
	NSString *record = [[self statusState]
	    stringByAppendingPathComponent:@"status.pids"];
	NSMutableSet<NSNumber *> *hosted = [NSMutableSet new];
	NSString *contents = [NSString stringWithContentsOfFile:record
	    encoding:NSUTF8StringEncoding error:nil] ?: @"";

	for (NSString *line in [contents componentsSeparatedByString:@"\n"])
		if (line.intValue > 0)
			[hosted addObject:@(line.intValue)];
	return hosted;
}

- (void)attachStatusOwners:(NSSet<NSNumber *> *)discovered
{
	NSString *state = [self statusState];
	NSMutableSet<NSNumber *> *hosted = [self hostedStatusOwners];
	NSMutableSet<NSNumber *> *owners = [discovered mutableCopy];

	[owners addObjectsFromArray:_traySurfaces.allKeys];
	if (!_statusPending)
		_statusPending = [NSMutableSet new];
	for (NSNumber *pid in owners) {
		NSString *port = [_traySurfaces[pid].firstObject[@"port"]
		    isKindOfClass:NSString.class] ?
		    _traySurfaces[pid].firstObject[@"port"] : nil;
		char path[PROC_PIDPATHINFO_MAXSIZE] = {0};
		uint64_t birth;
		__weak MAK4PanelHost *weak = self;

		if ((port.length && mak4_status_host_has(_trayTransport,
		    port.UTF8String)) ||
		    ([hosted containsObject:pid] && !port.length) ||
		    [_statusPending containsObject:pid] ||
		    pid.intValue == getpid())
			continue;
		if (proc_pidpath(pid.intValue, path, sizeof(path)) <= 0 ||
		    strstr(path, "WindowServer") ||
		    mak4_host_disposable_owner(pid.intValue))
			continue;
		birth = mak4_status_owner_birth(pid.intValue);
		if (!birth)
			continue;
		if (port.length &&
		    [_statusRebinds[pid] unsignedLongLongValue] == birth)
			continue;
		if (port.length)
			_statusRebinds[pid] = @(birth);
		[_statusPending addObject:pid];
		[self watchOwner:pid.intValue];
		if (!mak4_status_launch(_statusLaunches, _root, state,
		    pid.intValue, ^(int success) {
			MAK4PanelHost *owner = weak;
			if (owner) {
				[owner->_statusPending removeObject:pid];
				if (!success)
					[owner->_statusRebinds
					    removeObjectForKey:pid];
			}
		})) {
			[_statusPending removeObject:pid];
			[_statusRebinds removeObjectForKey:pid];
		}
	}
}

- (void)statusItemsChanged
{
	NSUInteger generation;
	__weak MAK4PanelHost *weak = self;
	NSMutableSet<NSNumber *> *hosted;

	if (!_running || !self.ownsSessionEndpoint || !self.coordinatesStatus ||
	    _statusScanPending || mak4_status_startup_pending(&_statusStartup))
		return;
	_statusScanPending = YES;
	generation = _generation;
	hosted = [self hostedStatusOwners];
	[hosted addObjectsFromArray:_traySurfaces.allKeys];
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
		NSSet<NSNumber *> *owners = CFBridgingRelease(
		    mak4_status_discover((__bridge CFSetRef)hosted));
		dispatch_async(dispatch_get_main_queue(), ^{
			MAK4PanelHost *host = weak;
			if (!host || !host->_running ||
			    host->_generation != generation)
				return;
			host->_statusScanPending = NO;
			[host attachStatusOwners:owners];
		});
	});
}

struct released_frame {
	pid_t owner;
	uint64_t identity;
	uint32_t surface;
};

struct released_batch {
	size_t count;
	struct released_frame items[32];
};

- (void)readTrayPixels
{
	struct released_batch released = {0};
	unsigned i;

	[CATransaction begin];
	for (i = 0; i < 32 && MACH_PORT_VALID(_trayPixelPort); i++) {
		pid_t pid = 0;
		uint64_t identity = 0;
		IOSurfaceRef surface = NULL;
		mach_port_t control = MACH_PORT_NULL;
		kern_return_t result = mak4_status_receive_pixels(
		    _trayPixelPort, 0, &pid, &identity, &surface, &control);
		BOOL admitted, known = NO, drawn = NO;
		IOSurfaceRef old;

		if (result == MACH_RCV_TIMED_OUT)
			break;
		if (result != KERN_SUCCESS)
			continue;
		admitted = !control || mak4_status_host_accepts(_trayTransport,
		    pid, control);
		for (NSDictionary *item in _traySurfaces[@(pid)]) {
			if ([item[@"raster"] boolValue] &&
			    [item[@"window"] unsignedLongLongValue] ==
			    identity) {
				known = YES;
				drawn = mak4_panel_tray_applet(item) != nil;
				break;
			}
		}
		if (!admitted || !known) {
			_trayPixelRejects++;
			if (admitted && !known && control)
				mak4_status_host_retry(_trayTransport, pid,
				    control, identity);
			if (MACH_PORT_VALID(control))
				mach_port_deallocate(mach_task_self(), control);
			CFRelease(surface);
			continue;
		}
		if (MACH_PORT_VALID(control))
			mach_port_deallocate(mach_task_self(), control);
		if (drawn) {
			CFRelease(surface);
			continue;
		}
		if (!_trayPixels[@(pid)])
			_trayPixels[@(pid)] = [NSMutableDictionary new];
		old = (__bridge IOSurfaceRef)_trayPixels[@(pid)][@(identity)];
		if (old && old != surface && released.count < 32) {
			released.items[released.count].owner = pid;
			released.items[released.count].identity = identity;
			released.items[released.count].surface =
			    IOSurfaceGetID(old);
			released.count++;
		}
		_trayPixels[@(pid)][@(identity)] = (__bridge id)surface;
		for (NSPanel *window in _windows) {
			for (NSView *view in
			    [self compositionIn:window].subviews) {
				MAK4RemoteSurfaceView *remote;
				if (![view isKindOfClass:
				    MAK4RemoteSurfaceView.class])
					continue;
				remote = (MAK4RemoteSurfaceView *)view;
				if (remote.owner == pid &&
				    remote.sourceWindow == (NSInteger)identity)
					remote.pixels = (__bridge id)surface;
			}
		}
		CFRelease(surface);
	}
	if (released.count) {
		__weak MAK4PanelHost *weak = self;
		[CATransaction setCompletionBlock:^{
			MAK4PanelHost *host = weak;
			size_t j;
			if (!host || !host->_trayTransport)
				return;
			for (j = 0; j < released.count; j++) {
				char argument[64];
				snprintf(argument, sizeof(argument), "%llu %u",
				    (unsigned long long)
				    released.items[j].identity,
				    released.items[j].surface);
				mak4_status_host_command_pid(
				    host->_trayTransport,
				    released.items[j].owner,
				    "remote-pixels-released", argument);
			}
		}];
	}
	[CATransaction commit];
}

- (void)startTrayPixels
{
	NSString *name = mak4_remote_channel("org.mak4.panel.status-pixels");
	__weak MAK4PanelHost *weak = self;
	mach_port_t port;

	host_need(mak4_status_pixels_listen(name.UTF8String, &_trayPixelPort) ==
	    KERN_SUCCESS, "Cannot register status-pixel receiver");
	_trayPixelSource = dispatch_source_create(DISPATCH_SOURCE_TYPE_MACH_RECV,
	    _trayPixelPort, 0, dispatch_get_main_queue());
	host_need(_trayPixelSource != nil,
	    "Cannot create status-pixel event source");
	_trayTransport = mak4_status_host_start(
	    [mak4_remote_channel("org.mak4.panel.status-control") UTF8String],
	    _trayPixelPort, ^(pid_t pid, const char *portName) {
		MAK4PanelHost *host = weak;
		if (!host)
			return;
		[host->_trayPixels removeObjectForKey:@(pid)];
		mak4_host_status_invalidate(&host->_hostState, pid);
		[host->_sourceLayouts forgetPort:@(portName)];
		[host watchOwner:pid];
		[host scheduleRevealMeasure];
	}, ^(pid_t pid, const char *verb, const char *argument) {
		MAK4PanelHost *host = weak;
		if (!host)
			return;
		host->_receivingStatusCapability = YES;
		@try {
			if (!strcmp(verb, "retry")) {
				mak4_host_status_invalidate(&host->_hostState,
				    pid);
				[host->_sourceLayouts forgetPort:@(argument)];
				[host scheduleRevealMeasure];
			}
			if (!strcmp(verb, "status") && @(argument).intValue == pid)
				[host statusChanged:@(argument)];
			if (!strcmp(verb, "tray")) {
				id data = mak4_remote_decode(@(argument));
				if ([data isKindOfClass:NSDictionary.class] &&
				    [data[@"pid"] intValue] == pid)
					[host remoteChanged:@(argument)
					               kind:@"tray"];
			}
		} @finally {
			host->_receivingStatusCapability = NO;
		}
	});
	host_need(_trayTransport != NULL,
	    "Cannot register status-control receiver");
	dispatch_source_set_event_handler(_trayPixelSource, ^{
		[weak readTrayPixels];
	});
	port = _trayPixelPort;
	dispatch_source_set_cancel_handler(_trayPixelSource, ^{
		mak4_status_pixels_close(port);
	});
	dispatch_resume(_trayPixelSource);
	mak4_panel_serving();
}

- (void)stopAwaitingDock
{
	if (_awaitingDock) {
		_awaitingDock = NO;
		[NSWorkspace.sharedWorkspace removeObserver:self
		                                 forKeyPath:@"runningApplications"];
	}
}

- (void)observeValueForKeyPath:(NSString *)key
                      ofObject:(id)object
                        change:(NSDictionary *)change
                       context:(void *)context
{
	if (object == NSWorkspace.sharedWorkspace &&
	    [key isEqual:@"runningApplications"]) {
		[self repairDock:nil];
		return;
	}
	[super observeValueForKeyPath:key ofObject:object change:change
	                      context:context];
}

- (void)repairDock:(NSRunningApplication *)app
{
	pid_t pid;
	__weak MAK4PanelHost *weak = self;

	if (_menubarOnly || !self.ownsSessionEndpoint || !_running)
		return;
	if (!app)
		app = [NSRunningApplication
		    runningApplicationsWithBundleIdentifier:@"com.apple.dock"]
		    .firstObject;
	if (!app) {
		mak4_panel_ready_dock(0);
		if (!_awaitingDock) {
			fprintf(stderr, "Panel: Dock is absent; applets await "
			    "Dock readiness\n");
			_awaitingDock = YES;
			[NSWorkspace.sharedWorkspace addObserver:self
			                              forKeyPath:
			                              @"runningApplications"
			                                 options:0
			                                 context:NULL];
		}
		return;
	}
	if (![app.bundleIdentifier isEqual:@"com.apple.dock"] ||
	    app.terminated || app.processIdentifier == _dockPid)
		return;
	[self stopAwaitingDock];
	mak4_panel_ready_dock(1);
	pid = app.processIdentifier;
	mak4_dock_session_stop(_dockSession);
	_dockSession = NULL;
	_dockReady = NO;
	_dockPid = pid;
	_dockWatch = mak4_owner_watch_update(_dockWatch, pid,
	    ^(const struct mak4_owner_watch *watch) {
		MAK4PanelHost *owner = weak;
		if (!owner || owner->_dockWatch != watch)
			return;
		mak4_owner_watch_stop(owner->_dockWatch);
		owner->_dockWatch = NULL;
		mak4_dock_session_stop(owner->_dockSession);
		owner->_dockSession = NULL;
		owner->_dockPid = 0;
		owner->_dockReady = NO;
		[owner repairDock:nil];
	});
	_dockSession = mak4_dock_session_start(_root.fileSystemRepresentation,
	    [NSTemporaryDirectory() stringByAppendingPathComponent:@"mak4"]
	    .fileSystemRepresentation, pid, ^(int success) {
		MAK4PanelHost *owner = weak;
		if (!owner || !owner->_running || owner->_dockPid != pid)
			return;
		owner->_dockReady = success;
		mak4_overview_refresh(&owner->_overview, 0);
		if (success) {
			[owner publishFadeWindows];
			milestone("ready");
			mak4_panel_ready_dock(0);
			[owner watchApplets];
			[owner serveDock];
		} else {
			fprintf(stderr, "Panel: Dock %d retirement and fade "
			    "setup failed\n", pid);
		}
	});
}

static void
appletsChanged(void *context)
{
	MAK4PanelHost *host = (__bridge MAK4PanelHost *)context;
	BOOL keyboard = tray_applets_active("keyboard") != 0;

	if (keyboard != host->_keyboardActive) {
		host->_keyboardActive = keyboard;
		host->_trayLayout = nil;
		[host scheduleRevealMeasure];
	}
	for (NSPanel *window in host->_windows) {
		for (NSView *view in [host compositionIn:window].subviews) {
			if ([view isKindOfClass:MAK4RemoteSurfaceView.class] &&
			    ((MAK4RemoteSurfaceView *)view).applet)
				[(MAK4RemoteSurfaceView *)view drawApplet];
		}
	}
}

- (void)handOffDock:(NSString *)service
{
	if (_dockHandoffs >= 3) {
		fprintf(stderr, "Panel: Dock server handoff stopped after %u "
		    "attempts\n", _dockHandoffs);
		return;
	}
	_dockHandoffs++;
	mak4_dock_session_handoff(_dockSession, service.UTF8String);
}

- (void)serveDock
{
	NSString *service;
	NSError *error = nil;

	if (!_running)
		return;
	service = [NSString stringWithFormat:@"org.mak4.dockd.%u", getuid()];
	if (!_badges) {
		__weak MAK4PanelHost *weak = self;
		MAK4DockItems *model = _model;

		_badges = [[MAK4DockBadges alloc]
		    initWithDaemon:[_root stringByAppendingPathComponent:
		    @"build/mak4-dockd"]
		           service:service];
		_badges.changed = ^(NSDictionary *badges) {
			[model setBadges:badges];
		};
		_badges.ready = ^{
			MAK4PanelHost *owner = weak;
			if (owner && owner->_dockReady)
				[owner handOffDock:service];
		};
		_badges.died = ^(BOOL served) {
			MAK4PanelHost *owner = weak;
			NSError *failure = nil;
			if (!owner || !owner->_running)
				return;
			if (served && owner->_dockPid > 0) {
				fprintf(stderr, "Panel: mak4-dockd died holding "
				    "the Dock server; restarting Dock %d\n",
				    owner->_dockPid);
				kill(owner->_dockPid, SIGTERM);
			}
			if (owner->_badgeRestarts >= 3)
				return;
			owner->_badgeRestarts++;
			if (![owner->_badges start:&failure])
				fprintf(stderr,
				    "Panel: cannot restart mak4-dockd: %s\n",
				    failure.localizedDescription.UTF8String);
		};
	}
	if (_badges.running) {
		[self handOffDock:service];
		return;
	}
	if (![_badges start:&error])
		fprintf(stderr, "Panel: cannot start mak4-dockd: %s\n",
		    error.localizedDescription.UTF8String);
}

- (void)watchApplets
{
	if (_watchingApplets || !_running)
		return;
	_watchingApplets = YES;
	tray_applets_watch(
	    [_root stringByAppendingPathComponent:@"assets/tray"]
	    .fileSystemRepresentation, appletsChanged, (__bridge void *)self);
}

- (void)finishStatusStartup
{
	__weak MAK4PanelHost *weak = self;

	if (!mak4_status_startup_finish(&_statusStartup))
		return;
	mak4_owner_watch_stop(_statusStartupWatch);
	_statusStartupWatch = NULL;
	if (_statusStartupWatched) {
		notify_cancel(_statusStartupToken);
		_statusStartupWatched = NO;
	}
	mak4_panel_ready_release();
	dispatch_async(dispatch_get_main_queue(), ^{
		[weak statusItemsChanged];
	});
}

- (void)beginStatusStartup
{
	host_need(mak4_status_startup_begin(&_statusStartup,
	    getenv("MAK4_STATUS_SETUP")), "Invalid status-startup token");
	if (mak4_status_startup_pending(&_statusStartup)) {
		__weak MAK4PanelHost *weak = self;
		mak4_panel_ready_hold();
		_statusStartupWatched = notify_register_dispatch(
		    _statusStartup.notice, &_statusStartupToken,
		    dispatch_get_main_queue(), ^(int token) {
			(void)token;
			[weak finishStatusStartup];
		}) == NOTIFY_STATUS_OK;
		host_need(_statusStartupWatched,
		    "Cannot watch initial status setup");
		_statusStartupWatch = mak4_owner_watch_update(NULL,
		    _statusStartup.controller,
		    ^(const struct mak4_owner_watch *watch) {
			MAK4PanelHost *owner = weak;
			if (owner && owner->_statusStartupWatch == watch)
				[owner finishStatusStartup];
		});
		host_need(_statusStartupWatch != NULL,
		    "Cannot watch status-startup controller");
	}
}

- (void)start
{
	__weak MAK4PanelHost *weak = self;
	NSNotificationCenter *workspace;

	_backgroundPrepare = [MAK4PanelBackground prepareAsync:_configuration];
	if (self.ownsSessionEndpoint) {
		_statusLaunches = mak4_status_launches_create();
		host_need(_statusLaunches != NULL,
		    "Cannot create status-launch session");
		[self beginStatusStartup];
	}
	milestone("start");
	if (self.ownsSessionEndpoint)
		[self startTrayPixels];
	milestone("tray pixels");
	_running = YES;
	milestone("applets");
	if (_menubarOnly)
		[self watchApplets];
	else
		[self repairDock:nil];
	milestone("Dock session");
	_statusRegistrations = mak4_status_notice_start(^{
		[weak statusItemsChanged];
	});
	if (self.ownsSessionEndpoint && self.coordinatesStatus) {
		_statusScanTimer = dispatch_source_create(
		    DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
		    dispatch_get_main_queue());
		dispatch_source_set_timer(_statusScanTimer,
		    dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC),
		    5 * NSEC_PER_SEC, NSEC_PER_SEC);
		dispatch_source_set_event_handler(_statusScanTimer, ^{
			[weak statusItemsChanged];
		});
		dispatch_resume(_statusScanTimer);
	}
	milestone("visibility");
	mak4_overview_start(&_overview, 0, ^(int active) {
		MAK4PanelHost *owner = weak;
		if (!owner)
			return;
		if (active) {
			for (NSPanel *window in owner->_windows)
				[[owner fallbackIn:window] cancelMenu];
		} else {
			for (NSPanel *window in owner->_windows)
				mak4_panel_material_refresh(window.contentView);
		}
		[NSDistributedNotificationCenter.defaultCenter
		    postNotificationName:@"org.mak4.panel.overview"
		                  object:active ? @"1" : @"0"
		                userInfo:nil
		      deliverImmediately:YES];
		mak4_space_reveals_invalidate(&owner->_spaceState);
		mak4_update_invalidate(&owner->_updates);
		[owner measure];
		[owner postSourceLayouts];
	});
	if (self.coordinatesStatus) {
		_statusObserver = [NSDistributedNotificationCenter.defaultCenter
		    addObserverForName:@"org.mak4.panel.status"
		                object:nil
		                 queue:NSOperationQueue.mainQueue
		            usingBlock:^(NSNotification *note) {
			if ([note.object isKindOfClass:NSString.class])
				[weak statusChanged:note.object];
		}];
		_trayObserver = [NSDistributedNotificationCenter.defaultCenter
		    addObserverForName:@"org.mak4.panel.tray-surfaces"
		                object:nil
		                 queue:NSOperationQueue.mainQueue
		            usingBlock:^(NSNotification *note) {
			[weak remoteChanged:note.object kind:@"tray"];
		}];
	}
	_revealEvents = mak4_reveal_events_start("org.mak4.panel.reveal", ^{
		MAK4PanelHost *owner = weak;
		if (!owner || !owner->_running)
			return;
		[owner revealSpace:0];
	});
	_remoteMenuObserver = [NSDistributedNotificationCenter.defaultCenter
	    addObserverForName:@"org.mak4.panel.menu-surfaces"
	                object:nil
	                 queue:NSOperationQueue.mainQueue
	            usingBlock:^(NSNotification *note) {
		[weak remoteChanged:note.object kind:@"menu"];
	}];
	_menuObserver = [NSDistributedNotificationCenter.defaultCenter
	    addObserverForName:menuNotification
	                object:nil
	                 queue:NSOperationQueue.mainQueue
	            usingBlock:^(NSNotification *note) {
		if ([note.object isKindOfClass:NSString.class])
			[weak menuChanged:note.object];
	}];

	_workspaceObservers = [NSMutableArray new];
	workspace = NSWorkspace.sharedWorkspace.notificationCenter;
	for (NSString *name in @[
	    NSWorkspaceDidActivateApplicationNotification,
	    NSWorkspaceDidHideApplicationNotification,
	    NSWorkspaceDidUnhideApplicationNotification]) {
		[_workspaceObservers addObject:[workspace
		    addObserverForName:name object:nil
		                 queue:NSOperationQueue.mainQueue
		            usingBlock:^(NSNotification *note) {
			(void)note;
			MAK4PanelHost *owner = weak;
			if (owner) {
				owner->_frontDirty = YES;
				[owner scheduleFrameRefresh];
			}
		}]];
	}
	[_workspaceObservers addObject:[workspace
	    addObserverForName:NSWorkspaceActiveSpaceDidChangeNotification
	                object:nil
	                 queue:NSOperationQueue.mainQueue
	            usingBlock:^(NSNotification *note) {
		(void)note;
		MAK4PanelHost *owner = weak;
		if (!owner)
			return;
		owner->_spaceTopology = mak4_native_managed_displays();
		mak4_space_reveals_reset(&owner->_spaceState);
		mak4_update_invalidate(&owner->_updates);
		owner->_appearanceSwitch = YES;
		[owner measure];
		[owner publishFadeWindows];
		[owner scheduleFrameRefreshWithCoverage:NO];
		for (NSPanel *window in owner->_windows)
			[[owner fallbackIn:window] cancelMenu];
	}]];
	[_workspaceObservers addObject:[workspace
	    addObserverForName:NSWorkspaceDidLaunchApplicationNotification
	                object:nil
	                 queue:NSOperationQueue.mainQueue
	            usingBlock:^(NSNotification *note) {
		MAK4PanelHost *owner = weak;
		if (owner) {
			mak4_overview_refresh(&owner->_overview, 0);
			if (!owner->_menubarOnly)
				[owner repairDock:
				    note.userInfo[NSWorkspaceApplicationKey]];
		}
		[weak scheduleFrameRefresh];
	}]];
	[_workspaceObservers addObject:[workspace
	    addObserverForName:NSWorkspaceDidTerminateApplicationNotification
	                object:nil
	                 queue:NSOperationQueue.mainQueue
	            usingBlock:^(NSNotification *note) {
		[weak ownerExited:[note.userInfo[NSWorkspaceApplicationKey]
		    processIdentifier]];
	}]];
	milestone("observers");
	mak4_window_moves_destroy(_moves);
	_moves = mak4_window_moves_create(^{ [weak scheduleMeasure]; });
	milestone("moves");
	[self seedFronts];
	milestone("fronts");
	_observers = [NSMutableArray new];
	[_observers addObject:[NSNotificationCenter.defaultCenter
	    addObserverForName:
	    NSApplicationDidChangeScreenParametersNotification
	                object:nil
	                 queue:NSOperationQueue.mainQueue
	            usingBlock:^(NSNotification *note) {
		(void)note;
		[weak scheduleBuildWindows];
	}]];
	mak4_window_events_stop(_windowEvents);
	_windowEvents = NULL;
	_windowEvents = mak4_window_events_start(
	    ^(uint32_t type, uint32_t window) {
		(void)window;
		MAK4PanelHost *owner = weak;
		if (!owner || !owner->_running)
			return;
		if (type == 0x32b)
			[owner scheduleFrameRefresh];
		else {
			owner->_coverageNotices++;
			[owner scheduleMeasure];
		}
	});
	milestone("before windows");
	[self buildWindows];
	milestone("windows built");
	mak4_panel_ready();
	if (self.coordinatesStatus)
		[NSDistributedNotificationCenter.defaultCenter
		    postNotificationName:@"org.mak4.panel.status-request"
		                  object:nil userInfo:nil
		      deliverImmediately:YES];
	[NSDistributedNotificationCenter.defaultCenter
	    postNotificationName:@"org.mak4.panel.menu-request"
	                  object:nil userInfo:nil deliverImmediately:YES];
}

- (void)stop
{
	struct mak4_status_launches *launches;

	[_floatingDisplayLink invalidate];
	_floatingDisplayLink = nil;
	if (self.ownsSessionEndpoint && !_menubarOnly && !_watchingApplets)
		fprintf(stderr, "Panel: stopped before Dock readiness; applets "
		    "were not started\n");
	if (_backgroundPrepare) {
		dispatch_group_wait(_backgroundPrepare, DISPATCH_TIME_FOREVER);
		_backgroundPrepare = nil;
	}
	if (self.ownsSessionEndpoint && !_menubarOnly)
		mak4_minimize_publish_stop();
	_running = NO;
	_windowsDirty = NO;
	_frontDirty = NO;
	if (_statusScanTimer) {
		dispatch_source_cancel(_statusScanTimer);
		_statusScanTimer = nil;
	}
	_statusScanPending = NO;
	mak4_status_startup_finish(&_statusStartup);
	mak4_owner_watch_stop(_statusStartupWatch);
	_statusStartupWatch = NULL;
	if (_statusStartupWatched) {
		notify_cancel(_statusStartupToken);
		_statusStartupWatched = NO;
	}
	launches = _statusLaunches;
	_statusLaunches = NULL;
	mak4_status_launches_stop(launches);
	[_statusPending removeAllObjects];
	mak4_menu_query_stop(_fallbackQuery);
	_fallbackQuery = NULL;
	_fallbackItems = nil;
	if (!_menubarOnly) {
		mak4_dock_session_stop(_dockSession);
		_dockSession = NULL;
		mak4_owner_watch_stop(_dockWatch);
		_dockWatch = NULL;
		_dockPid = 0;
		_dockReady = NO;
		[_badges stop];
		_badges = nil;
	}
	[_statusRebinds removeAllObjects];
	if (_watchingApplets) {
		tray_applets_unwatch();
		_watchingApplets = NO;
	}
	_keyboardActive = NO;
	for (NSValue *watch in _ownerExits.allValues)
		mak4_owner_watch_stop(
		    (struct mak4_owner_watch *)watch.pointerValue);
	[_ownerExits removeAllObjects];
	mak4_status_host_stop(_trayTransport);
	_trayTransport = NULL;
	if (_trayPixelSource) {
		dispatch_source_cancel(_trayPixelSource);
		_trayPixelSource = nil;
	}
	_trayPixelPort = MACH_PORT_NULL;
	[_trayPixels removeAllObjects];
	[self postSourceLayouts];
	mak4_window_moves_destroy(_moves);
	_moves = NULL;
	_docked = NO;
	mak4_panel_bg_set_docked(NO);
	mak4_docking_clear(&_docking);
	_floatingAnimation = (struct mak4_panel_motion){1, 1, 0};
	mak4_panel_bg_set_floatingness(1.0);
	mak4_space_clear(&_spaceState);
	_frontsSent = nil;
	mak4_status_notice_stop(_statusRegistrations);
	_statusRegistrations = NULL;
	mak4_window_events_stop(_windowEvents);
	_windowEvents = NULL;
	mak4_update_cancel(&_updates);
	_generation++;
	mak4_overview_stop(&_overview);
	[NSDistributedNotificationCenter.defaultCenter
	    postNotificationName:@"org.mak4.panel.overview"
	                  object:@"0" userInfo:nil deliverImmediately:YES];
	if (_statusObserver)
		[NSDistributedNotificationCenter.defaultCenter
		    removeObserver:_statusObserver];
	_statusObserver = nil;
	if (_trayObserver)
		[NSDistributedNotificationCenter.defaultCenter
		    removeObserver:_trayObserver];
	_trayObserver = nil;
	[_traySurfaces removeAllObjects];
	[_sourceLayouts clear];
	[_fadeSources updateSurfaces:_traySurfaces];
	_trayLayout = nil;
	mak4_reveal_events_stop(_revealEvents);
	_revealEvents = NULL;
	if (_remoteMenuObserver)
		[NSDistributedNotificationCenter.defaultCenter
		    removeObserver:_remoteMenuObserver];
	_remoteMenuObserver = nil;
	[_menuSurfaces removeAllObjects];
	if (_menuObserver)
		[NSDistributedNotificationCenter.defaultCenter
		    removeObserver:_menuObserver];
	_menuObserver = nil;
	for (id observer in _workspaceObservers)
		[NSWorkspace.sharedWorkspace.notificationCenter
		    removeObserver:observer];
	_workspaceObservers = nil;
	if (!_menubarOnly)
		[self stopAwaitingDock];
	for (id observer in _observers)
		[NSNotificationCenter.defaultCenter removeObserver:observer];
	_observers = nil;
	for (NSPanel *window in _windows) {
		MAK4AXMenuView *fallback = [self fallbackIn:window];
		[fallback clear];
		[fallback finishMenuWork];
		[[self viewIn:window] stop];
		[window close];
	}
	[_windows removeAllObjects];
	[self publishFadeWindows];
	[_background clear];
}
@end

static NSDictionary *
panelConfiguration(NSString *root, BOOL menubarOnly)
{
	const char *env = getenv("MAK4_MENU_CONFIG");
	id parsed;
	const char *error;

	if (menubarOnly && (!env || !*env)) {
		parsed = mak4_surface_read(
		    [root stringByAppendingPathComponent:@"config/menubar.json"],
		    0);
	} else {
		parsed = mak4_surface_configuration(root, 0);
	}
	host_need([parsed isKindOfClass:NSDictionary.class],
	    menubarOnly ? "config/menubar.json is missing or invalid" :
	    "config/panel.json is missing or invalid");
	error = mak4_surface_validate(parsed);
	host_need(!error, error);
	return parsed;
}

static CFStringRef const hostPortName = CFSTR("org.mak4.panel.host");

static CFDataRef
hostStatusReply(CFMessagePortRef local, SInt32 message, CFDataRef request,
    void *context)
{
	MAK4PanelHost *host = (__bridge MAK4PanelHost *)context;
	NSString *text = nil;
	NSData *data;
	(void)local;

	if (message == 1)
		text = [host status];
	if (message == 8)
		return host.menubarOnly ? NULL :
		    mak4_minimize_targets((__bridge void *)host);
	if (message == 6 && request) {
		[host menuChanged:[[NSString alloc]
		    initWithData:(__bridge NSData *)request
		        encoding:NSUTF8StringEncoding]];
		return NULL;
	}
	if (message == 4 && request) {
		NSDictionary *decoded = mak4_remote_decode([[NSString alloc]
		    initWithData:(__bridge NSData *)request
		        encoding:NSUTF8StringEncoding]);
		if ([decoded isKindOfClass:NSDictionary.class])
			[host remoteChanged:decoded[@"message"]
			               kind:decoded[@"kind"]];
		return NULL;
	} else if (message == 2 && request) {
		text = [host snapshot:[[NSString alloc]
		    initWithData:(__bridge NSData *)request
		        encoding:NSUTF8StringEncoding]];
	}
	if (!text)
		return NULL;
	data = [text dataUsingEncoding:NSUTF8StringEncoding];
	return CFDataCreate(NULL, (const UInt8 *)data.bytes,
	    (CFIndex)data.length);
}

int
panelHostStatus(int message, NSString *argument)
{
	CFMessagePortRef remote = CFMessagePortCreateRemote(NULL, hostPortName);
	NSData *payload = [argument dataUsingEncoding:NSUTF8StringEncoding];
	CFDataRef reply = NULL;
	SInt32 result;

	if (!remote) {
		fputs("ERROR: panel host endpoint unavailable; restart with "
		    "mak4 panel on.\n", stderr);
		return 1;
	}
	result = CFMessagePortSendRequest(remote, message,
	    (__bridge CFDataRef)payload, 1, 5, kCFRunLoopDefaultMode, &reply);
	CFRelease(remote);
	if (result != kCFMessagePortSuccess || !reply) {
		if (reply)
			CFRelease(reply);
		fputs("ERROR: panel host is not responding.\n", stderr);
		return 1;
	}
	fwrite(CFDataGetBytePtr(reply), 1, (size_t)CFDataGetLength(reply),
	    stdout);
	CFRelease(reply);
	return 0;
}

static int
runHost(NSString *root, double duration, int thickness, BOOL menubarOnly)
{
	NSDictionary *configuration;
	struct mak4_panel_config config;
	MAK4PanelHost *host;
	CFMessagePortContext context;
	CFMessagePortRef port;
	CFRunLoopSourceRef source;

	hostStarted = NSProcessInfo.processInfo.systemUptime;
	[NSApplication sharedApplication];
	[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
	configuration = panelConfiguration(root, menubarOnly);
	if (thickness) {
		NSMutableDictionary *override = [configuration mutableCopy];
		override[@"thickness"] = @(thickness);
		configuration = override;
	}
	host_need(NSScreen.screens.count > 0, "No display available");
	config = mak4_surface_config(configuration);
	host_need(config.location == MAK4_PANEL_LOCATION_TOP &&
	    config.length == MAK4_PANEL_FILL,
	    "The replacement panel uses the full-width top edge");
	host = [[MAK4PanelHost alloc] initWithRoot:root
	                             configuration:configuration
	                               menubarOnly:menubarOnly];
	context = (CFMessagePortContext){0, (__bridge void *)host, NULL, NULL,
	    NULL};
	port = CFMessagePortCreateLocal(NULL, hostPortName, hostStatusReply,
	    &context, NULL);
	host_need(port != NULL,
	    "Another panel host already owns the session endpoint");
	host.ownsSessionEndpoint = YES;
	milestone("configured");
	source = CFMessagePortCreateRunLoopSource(NULL, port, 0);
	CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
	[host start];
	milestone("started");
	fprintf(stderr, "%s, build %s %s, %d pt body, %s "
	    "desktop / attached fullscreen.\nStop with Ctrl-C (or SIGTERM).\n",
	    menubarOnly ? "KDE menu bar" : "KDE integrated panel",
	    __DATE__, __TIME__, config.thickness,
	    config.floating ? "floating" : "attached");
	runUntilStopped(duration);
	[host stop];
	CFMessagePortInvalidate(port);
	CFRunLoopRemoveSource(CFRunLoopGetMain(), source,
	    kCFRunLoopCommonModes);
	CFRelease(source);
	CFRelease(port);
	mak4_panel_cache_clear();
	return 0;
}

int
runIntegratedPanel(NSString *root, double duration, int thickness)
{
	return runHost(root, duration, thickness, NO);
}

int
runMenuBarPanel(NSString *root, double duration, int thickness)
{
	return runHost(root, duration, thickness, YES);
}
