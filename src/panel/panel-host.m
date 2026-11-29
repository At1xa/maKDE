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
#include <stdio.h>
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
#include "../menubar/popup-material.h"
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
static CFStringRef const hostPortName = CFSTR("org.mak4.panel.host");

static void milestone(const char *name) {
	const char *env = getenv("MAK4_TIMING");
	if (env && *env)
		fprintf(stderr, "panel host %6.1f ms %s\n",
		    (NSProcessInfo.processInfo.systemUptime - hostStarted) * 1000.0, name);
}

static void host_need(int cond, const char *reason) {
	if (!cond) [NSException raise:NSGenericException format:@"%s", reason ?: "Panel host error"];
}

static void distPost(NSString *name, NSString *object) {
	[NSDistributedNotificationCenter.defaultCenter
	    postNotificationName:name object:object userInfo:nil deliverImmediately:YES];
}

static struct mak4_space_target spaceTarget(NSPanel *window) {
	struct mak4_space_target t = {0};
	mak4_space_binding(window, &t);
	return t;
}

static struct mak4_space_target *copySpaceTargets(NSArray *topology, size_t *countOut) {
	size_t n = mak4_space_targets(topology, NULL, 0);
	struct mak4_space_target *t = n ? calloc(n, sizeof(*t)) : NULL;
	n = t ? mak4_space_targets(topology, t, n) : 0;
	if (!n) { free(t); t = NULL; }
	*countOut = n;
	return t;
}

static NSView *childWithIdentifier(NSView *parent, NSString *identifier) {
	for (NSView *v in parent.subviews)
		if ([v.identifier isEqual:identifier]) return v;
	return nil;
}

static BOOL appendPlacement(NSMutableArray *list, id window, NSRect frame, NSNumber *scale,
    NSNumber *spacing, NSNumber *popup, NSValue *cell, int visible, BOOL applet) {
	NSDictionary *p = CFBridgingRelease(mak4_layout_placement(
	    (__bridge CFTypeRef)window, (__bridge CFTypeRef)[NSValue valueWithRect:frame],
	    (__bridge CFTypeRef)scale, (__bridge CFTypeRef)spacing,
	    (__bridge CFTypeRef)popup, (__bridge CFTypeRef)cell, visible, applet));
	if (!p) return NO;
	[list addObject:p];
	return YES;
}

struct released_frame { pid_t owner; uint64_t identity; uint32_t surface; };

@implementation MAK4PanelHost {
	NSString *_root, *_presentationKey, *_frontsSent;
	NSDictionary *_configuration;
	MAK4DockItems *_model;
	MAK4DockBadges *_badges;
	unsigned _badgeRestarts;
	NSMutableArray<NSPanel *> *_windows;
	NSArray<NSScreen *> *_screens;
	struct mak4_space_target *_spaceTargets;
	size_t _spaceTargetCount, _panelRevealCount;
	MAK4PanelBackground *_background;
	struct mak4_host_state _hostState;
	NSArray *_spaceTopology, *_coverage, *_fallbackItems, *_trayLayout;
	NSIndexSet *_currentPanels;
	BOOL _running, _windowsDirty, _frontDirty, _appearanceSwitch, _statusScanPending;
	BOOL _statusScanQueued, _sourceLayoutsDeferred, _inputRegionsDeferred, _topologyRetryPending;
	BOOL _statusStartupWatched, _docked, _dockReady, _watchingApplets, _keyboardActive;
	BOOL _awaitingDock, _receivingStatusCapability, _menubarOnly;
	struct mak4_update_schedule _updates;
	struct mak4_status_notice *_statusRegistrations;
	dispatch_source_t _trayPixelSource;
	NSMutableSet<NSNumber *> *_statusPending;
	struct mak4_status_launches *_statusLaunches;
	struct mak4_status_startup _statusStartup;
	struct mak4_owner_watch *_statusStartupWatch, *_dockWatch;
	int _statusStartupToken, _trayThickness;
	struct mak4_window_events *_windowEvents;
	NSMutableArray *_observers;
	struct mak4_window_moves *_moves;
	struct mak4_space_state _spaceState;
	struct mak4_docking _docking;
	struct mak4_dock_session *_dockSession;
	pid_t _dockPid, _fallbackPid;
	struct mak4_panel_motion _floatingAnimation;
	CADisplayLink *_floatingDisplayLink;
	double *_panelReveals, _animationMax, _trayWidth;
	unsigned long _animationFrames, _snapshots, _dockings, _coverageNotices, _trayPixelRejects;
	NSMutableDictionary<NSNumber *, NSArray *> *_coverageSpaces, *_spaceCoverage;
	NSMutableDictionary<NSNumber *, NSArray *> *_traySurfaces, *_menuSurfaces;
	NSMutableDictionary<NSNumber *, NSMutableDictionary<NSNumber *, id> *> *_trayPixels;
	NSMutableDictionary<NSNumber *, NSValue *> *_ownerExits;
	NSMutableDictionary<NSNumber *, NSNumber *> *_statusRebinds;
	NSHashTable<NSPanel *> *_unoccludedWindows;
	struct mak4_reveal_events *_revealEvents;
	NSUInteger _generation, _fallbackToken;
	struct mak4_menu_query *_fallbackQuery;
	MAK4FadeSources *_fadeSources;
	mach_port_t _trayPixelPort;
	struct mak4_status_host *_trayTransport;
	MAK4SourceLayouts *_sourceLayouts;
	struct mak4_overview _overview;
	dispatch_group_t _backgroundPrepare;
}

- (void)stopOwnedHandles {
	mak4_menu_query_stop(_fallbackQuery); _fallbackQuery = NULL;
	mak4_dock_session_stop(_dockSession); _dockSession = NULL;
	mak4_owner_watch_stop(_dockWatch); _dockWatch = NULL;
	_dockPid = 0; _dockReady = NO;
	[self stopAwaitingDock];
	if (_watchingApplets) { tray_applets_unwatch(); _watchingApplets = NO; }
	mak4_status_launches_stop(_statusLaunches); _statusLaunches = NULL;
	mak4_status_host_stop(_trayTransport); _trayTransport = NULL;
	for (NSValue *watch in _ownerExits.allValues)
		mak4_owner_watch_stop((struct mak4_owner_watch *)watch.pointerValue);
	[_ownerExits removeAllObjects];
	if (_trayPixelSource) { dispatch_source_cancel(_trayPixelSource); _trayPixelSource = nil; }
}

- (void)stopEventHandles {
	mak4_overview_stop(&_overview);
	mak4_status_notice_stop(_statusRegistrations); _statusRegistrations = NULL;
	mak4_window_events_stop(_windowEvents); _windowEvents = NULL;
	mak4_window_moves_destroy(_moves); _moves = NULL;
	mak4_reveal_events_stop(_revealEvents); _revealEvents = NULL;
	mak4_docking_clear(&_docking);
	mak4_space_clear(&_spaceState);
}

- (void)dealloc {
	[self stopOwnedHandles];
	[self stopEventHandles];
	mak4_host_state_clear(&_hostState);
	free(_spaceTargets);
	free(_panelReveals);
}

- (instancetype)initWithRoot:(NSString *)root configuration:(NSDictionary *)configuration {
	return [self initWithRoot:root configuration:configuration menubarOnly:NO];
}

- (instancetype)initWithRoot:(NSString *)root configuration:(NSDictionary *)configuration
                 menubarOnly:(BOOL)menubarOnly {
	if ((self = [super init])) {
		NSMutableDictionary *config = [configuration mutableCopy];
		_menubarOnly = menubarOnly;
		_floatingAnimation = (struct mak4_panel_motion){1, 1, 0};
		_root = root;
		for (NSString *key in menubarOnly ? @[@"panelAssets"] : @[@"panelAssets", @"taskAssets"]) {
			NSString *path = config[key];
			char resolved[PATH_MAX], legacy[PATH_MAX];
			const char *role = [key isEqual:@"panelAssets"] ? "panel" : "tasks";
			if (!path) {
				if (mak4_asset_dir(root.fileSystemRepresentation, role, resolved, sizeof(resolved)))
					path = @(resolved);
				else
					path = @(role[0] == 'p' ? "assets/panel" : "assets/tasks");
			}
			host_need([path isKindOfClass:NSString.class] && path.length, "theme asset directory must be a path");
			path = @(mak4_asset_path(path.fileSystemRepresentation, legacy, sizeof(legacy)));
			config[key] = path.isAbsolutePath ? path : [root stringByAppendingPathComponent:path];
		}
		_configuration = config;
		if (!menubarOnly) _model = [MAK4DockItems new];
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
		_unoccludedWindows = [NSHashTable hashTableWithOptions:
		    NSPointerFunctionsWeakMemory | NSPointerFunctionsObjectPointerPersonality];
	}
	return self;
}

- (NSView *)compositionIn:(NSPanel *)window { return childWithIdentifier(window.contentView, @"mak4.panel-body"); }
- (MAK4AXMenuView *)fallbackIn:(NSPanel *)window { return objc_getAssociatedObject(window, &fallbackKey); }
- (BOOL)overviewActive { return mak4_overview_active(&_overview) != 0; }
- (BOOL)coverageDirty { return _updates.coverage_dirty != 0; }

- (MAK4PanelPreview *)viewIn:(NSPanel *)window {
	for (NSView *v in [self compositionIn:window].subviews)
		if ([v isKindOfClass:MAK4PanelPreview.class]) return (MAK4PanelPreview *)v;
	return nil;
}

- (NSPanel *)currentWindow:(struct mak4_space_target *)out {
	for (NSPanel *w in _windows) {
		struct mak4_space_target t = spaceTarget(w);
		if (mak4_space_current(&t, _spaceTopology)) { if (out) *out = t; return w; }
	}
	return nil;
}

- (NSString *)trayPortForPid:(pid_t)pid {
	id port = _traySurfaces[@(pid)].firstObject[@"port"];
	return [port isKindOfClass:NSString.class] ? port : nil;
}

- (double *)copyPosesAt:(double)now {
	double *poses = _spaceTargetCount ? calloc(_spaceTargetCount, sizeof(*poses)) : NULL;
	if (poses) mak4_host_poses(&_docking, _spaceTargets, _spaceTargetCount, _floatingAnimation, now, poses);
	return poses;
}

- (void)closeWindows:(NSArray<NSPanel *> *)windows finishMenu:(BOOL)finishMenu {
	for (NSPanel *w in windows) {
		MAK4AXMenuView *fallback = [self fallbackIn:w];
		[_unoccludedWindows removeObject:w];
		[fallback clear];
		if (finishMenu) [fallback finishMenuWork]; else w.identifier = nil;
		[[self viewIn:w] stop];
		[w close];
	}
}

- (void)updateOcclusionForWindow:(NSPanel *)window {
	if (!window) return;
	BOOL visible = window.visible && (window.occlusionState & NSWindowOcclusionStateVisible) != 0;
	if (visible == [_unoccludedWindows containsObject:window]) return;
	if (visible) {
		[_unoccludedWindows addObject:window];
		mak4_panel_material_refresh(window.contentView);
		[CATransaction flush];
	} else [_unoccludedWindows removeObject:window];
}

- (NSString *)fadeWindows {
	NSMutableString *result = [NSMutableString new];
	uint64_t current = 0;
	for (NSPanel *window in _windows) {
		struct mak4_space_target target = spaceTarget(window);
		if (_spaceTargetCount && target.display == _spaceTargets[0].display &&
		    mak4_space_current(&target, _spaceTopology))
			current = target.parent;
		[result appendFormat:@"%u %llu\n", (uint32_t)window.windowNumber, (unsigned long long)target.parent];
	}
	if (_running) [result appendString:[_fadeSources windowsOnSpace:current]];
	return result;
}

- (void)publishFadeWindows {
	if (_menubarOnly || !self.ownsSessionEndpoint) return;
	_fadeSources.publicationPending = YES;
	NSData *data = [[self fadeWindows] dataUsingEncoding:NSUTF8StringEncoding];
	if (mak4_fade_channel_publish((const char *)data.bytes, (size_t)data.length))
		_fadeSources.publicationPending = NO;
}

- (NSString *)status {
	NSMutableString *report = [NSMutableString stringWithFormat:
	    @"PASS: panel host replies; pid=%d space=%llu front=%d overview=%d\n",
	    getpid(), (unsigned long long)mak4_native_space(),
	    NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier,
	    mak4_overview_active(&_overview)];
	double *poses = [self copyPosesAt:CACurrentMediaTime()];
	CGFloat top = NSMaxY(NSScreen.screens.firstObject.frame);

	if (!_menubarOnly) {
		NSArray<NSRunningApplication *> *docks = [NSRunningApplication
		    runningApplicationsWithBundleIdentifier:@"com.apple.dock"];
		[report appendFormat:@"  nativeDock=%@ pid=%d replacement=%@ appDockMenus=%zu\n",
		    docks.count ? @"running" : @"stopped", docks.firstObject.processIdentifier,
		    _dockReady ? @"retired" : @"pending", mak4_app_menu_port_count()];
	}
	[report appendFormat:@"  animationFrames=%lu animationMaxMs=%.3f\n",
	    _animationFrames, _animationMax * 1000.0];
	for (NSUInteger i = 0; i < _windows.count && i < _screens.count && i < _spaceTargetCount; i++) {
		NSPanel *window = _windows[i];
		uint32_t display = [_screens[i].deviceDescription[@"NSScreenNumber"] unsignedIntValue];
		struct mak4_surface surf = mak4_surface_for(_configuration, _screens[i].frame, 0,
		    mak4_panel_bg_floatingness());
		NSUInteger trayLayers = 0, menuLayers = 0, rasterLayers = 0, appletLayers = 0;
		NSMutableString *trays = [NSMutableString new];

		[report appendFormat:
		    @"  display=%u space=%llu visible=%d onSpace=%d fullscreen=%d wall=%llu frame=%@ pose=%g\n"
		    "    panelHeight=%g nativeMenuHeight=%d docked=%d dockings=%lu coverageNotices=%lu watchedApps=%zu windowSnapshots=%lu\n",
		    display, (unsigned long long)_spaceTargets[i].parent, window.visible, window.onActiveSpace,
		    _spaceTargets[i].fullscreen, (unsigned long long)(_spaceTargets[i].fullscreen ? _spaceTargets[i].space : 0),
		    NSStringFromRect(window.frame), (poses && i < _spaceTargetCount) ? poses[i] : -1.0,
		    surf.thickness, mak4_native_menubar_height(display), _docked, _dockings,
		    _coverageNotices, mak4_window_moves_count(_moves), _snapshots];
		for (NSView *child in [self compositionIn:window].subviews) {
			if (![child isKindOfClass:MAK4RemoteSurfaceView.class]) continue;
			MAK4RemoteSurfaceView *rv = (MAK4RemoteSurfaceView *)child;
			if ([child.identifier hasPrefix:@"tray/"]) {
				NSRect f = [window convertRectToScreen:[child convertRect:child.bounds toView:nil]];
				trayLayers++;
				rasterLayers += rv.pixels != nil;
				appletLayers += [rv hasAppletLayer] ? 1 : 0;
				[trays appendFormat:@" %@={%g,%g %gx%g}", child.identifier, NSMinX(f),
				    top - NSMaxY(f), NSWidth(f), NSHeight(f)];
				if (rv.applet) [trays appendFormat:@"=%s", rv.appletShown];
			} else if ([child.identifier isEqual:@"remote-menu"]) menuLayers++;
		}
		[report appendFormat:
		    @"    trayLayers=%lu rasterLayers=%lu appletLayers=%lu pixelRejects=%lu menuLayers=%lu popupEdge=%g%@\n",
		    (unsigned long)trayLayers, (unsigned long)rasterLayers, (unsigned long)appletLayers,
		    _trayPixelRejects, (unsigned long)menuLayers, top - mak4_panel_popup_edge(window), trays];
		MAK4PanelPreview *view = [self viewIn:window];
		if (_menubarOnly) {
			[report appendFormat:@"    menuStart=%g statusWidth=%g trayRight=%g\n",
			    view.menuStart, [self statusTotal], NSMinX(window.frame) + view.trayRight];
		} else {
			[report appendFormat:@"    tasks=%@ menuStart=%g statusWidth=%g trayRight=%g",
			    NSStringFromRect(view.tasksFrame), view.menuStart, [self statusTotal],
			    NSMinX(window.frame) + view.trayRight];
			for (NSButton *button in view.taskApplet.taskButtons)
				[report appendFormat:@" [%@ icon=%@]", NSStringFromRect(button.frame),
				    NSStringFromRect([[button valueForKey:@"iconRect"] rectValue])];
			[report appendString:@"\n"];
		}
	}
	free(poses);
	return report;
}

- (NSString *)snapshot:(NSString *)directory {
	NSMutableString *written = [NSMutableString new];
	[NSFileManager.defaultManager createDirectoryAtPath:directory withIntermediateDirectories:YES
	    attributes:nil error:nil];
	for (NSUInteger i = 0; i < _windows.count; i++) {
		NSView *content = _windows[i].contentView;
		NSBitmapImageRep *rep = [content bitmapImageRepForCachingDisplayInRect:content.bounds];
		NSString *path = [directory stringByAppendingPathComponent:
		    [NSString stringWithFormat:@"panel-%lu.png", (unsigned long)i]];
		if (!rep) continue;
		[content cacheDisplayInRect:content.bounds toBitmapImageRep:rep];
		if ([[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}]
		    writeToFile:path atomically:YES])
			[written appendFormat:@"%@ %ldx%ld px for %@\n", path, (long)rep.pixelsWide,
			    (long)rep.pixelsHigh, NSStringFromSize(content.bounds.size)];
	}
	return written;
}

- (void)scheduleTopologyRetry {
	NSUInteger generation;
	__weak MAK4PanelHost *weak;
	if (!_running || _topologyRetryPending) return;
	_topologyRetryPending = YES;
	generation = _generation;
	weak = self;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(250 * NSEC_PER_MSEC)),
	    dispatch_get_main_queue(), ^{
		MAK4PanelHost *owner = weak;
		if (!owner || !owner->_running || owner->_generation != generation) return;
		owner->_topologyRetryPending = NO;
		[owner scheduleBuildWindows];
	});
}

- (void)buildWindows {
	size_t ntargets = 0;
	struct mak4_space_target *targets;
	if (!_running) return;
	_spaceTopology = mak4_native_managed_displays();
	mak4_space_reveals_reset(&_spaceState);
	if (!(targets = copySpaceTargets(_spaceTopology, &ntargets))) {
		if (!_windows.count) {
			fprintf(stderr, "Panel: native menu-Space topology unavailable; retrying\n");
			[self scheduleTopologyRetry];
		}
		return;
	}
	_topologyRetryPending = NO;
	[_floatingDisplayLink invalidate];
	_floatingDisplayLink = nil;
	NSMutableArray<NSPanel *> *previous = [_windows mutableCopy];
	_windows = [NSMutableArray new];
	_presentationKey = nil;
	free(_spaceTargets);
	_spaceTargets = targets;
	_spaceTargetCount = ntargets;

	NSMutableArray<NSScreen *> *expanded = [NSMutableArray new];
	NSMutableSet *liveSpaces = [NSMutableSet new];
	for (size_t i = 0; i < ntargets; i++) {
		char key[48];
		[expanded addObject:_spaceTargets[i].screen];
		mak4_space_key(&_spaceTargets[i], key);
		[liveSpaces addObject:@(key)];
	}
	mak4_space_retain(&_spaceState, &_docking, (__bridge CFSetRef)liveSpaces);
	[self postFronts];
	_screens = expanded;

	dispatch_group_t prepare = _backgroundPrepare ?: [MAK4PanelBackground prepareAsync:_configuration];
	_backgroundPrepare = nil;
	milestone("background prepare queued");

	for (size_t i = 0; i < ntargets; i++) {
		struct mak4_space_target target = _spaceTargets[i];
		NSPanel *existing = nil;
		for (NSPanel *cand in previous) {
			struct mak4_space_target bound = spaceTarget(cand);
			if (mak4_space_targets_equal(&bound, 1, &target, 1)) { existing = cand; break; }
		}
		if (existing) {
			mak4_space_bind(existing, &target);
			[previous removeObjectIdenticalTo:existing];
			[_windows addObject:existing];
			continue;
		}
		struct mak4_surface surface = mak4_panel_bg_surface(_configuration, target.screen, target.fullscreen != 0);
		NSPanel *window = [[NSPanel alloc] initWithContentRect:surface.window
		    styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
		    backing:NSBackingStoreBuffered defer:NO];
		window.identifier = @"mak4.panel";
		window.releasedWhenClosed = window.hidesOnDeactivate = window.opaque = window.hasShadow =
		    window.ignoresMouseEvents = NO;
		window.acceptsMouseMovedEvents = YES;
		window.backgroundColor = NSColor.clearColor;
		window.level = MAK4_PANEL_BG_LEVEL;
		mak4_space_bind(window, &target);
		milestone("panel window bound");

		NSView *clip = [[NSView alloc] initWithFrame:NSMakeRect(0, 0,
		    NSWidth(surface.window), NSHeight(surface.window))];
		NSView *composition = [[NSView alloc] initWithFrame:NSMakeRect(0, 0,
		    NSWidth(surface.frame), surface.thickness)];
		composition.identifier = @"mak4.panel-body";
		composition.wantsLayer = YES;
		[clip addSubview:composition];

		MAK4PanelPreview *view = [[MAK4PanelPreview alloc] initWithRoot:_root model:_model];
		milestone("panel preview initialized");
		view.drawsChrome = YES; view.drawsBackground = NO;
		view.frame = composition.bounds; view.accessibilityLabel = @"Panel";
		NSMutableDictionary *bodyConfig = [_configuration mutableCopy];
		bodyConfig[@"floating"] = @NO;
		view.surfaceConfiguration = bodyConfig;
		__weak MAK4PanelHost *weakHost = self;
		view.trayChanged = ^{
			MAK4PanelHost *owner = weakHost;
			if (owner && !mak4_panel_motion_active(owner->_floatingAnimation, CACurrentMediaTime()))
				[owner scheduleRevealMeasure];
		};
		view.autoresizingMask = NSViewNotSizable;

		MAK4AXMenuView *fallback = [[MAK4AXMenuView alloc] initWithFrame:composition.bounds];
		objc_setAssociatedObject(window, &fallbackKey, fallback, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		fallback.font = [NSFont menuBarFontOfSize:fmin(fmax([_configuration[@"fontSize"] ?: @14 doubleValue], 8.0), 32.0)];
		fallback.foreground = mak4_surface_color(_configuration[@"text"], NSColor.whiteColor);
		fallback.panelAssets = _configuration[@"panelAssets"];
		fallback.highlightedText = mak4_applet_hover_foreground(fallback.foreground);
		fallback.contentLeft = surface.geometry.content.left - surface.geometry.frame.x;
		if (_fallbackPid > 0) [fallback showItems:_fallbackItems ?: @[]];
		[composition addSubview:view];
		[composition addSubview:fallback];
		window.contentView = clip;
		[view start];
		milestone("panel preview started");
		[_windows addObject:window];
	}

	[self closeWindows:previous finishMenu:NO];
	if (prepare) dispatch_group_wait(prepare, DISPATCH_TIME_FOREVER);
	milestone("background prepared");

	double *poses = [self copyPosesAt:CACurrentMediaTime()];
	if (poses) { [_background setPoses:poses count:ntargets]; free(poses); }
	NSString *bgErr = nil;
	if (![_background updateWithConfig:_configuration targets:_spaceTargets
	        count:_spaceTargetCount hosts:_windows updateAppearance:NO error:&bgErr]) {
		fprintf(stderr, "Panel: background update failed: %s\n",
		    bgErr.UTF8String ?: "unknown error");
		[self scheduleTopologyRetry];
		return;
	}
	milestone("panel backgrounds updated");
	[self publishFadeWindows];
	_appearanceSwitch = YES;
	[self scheduleMeasure];
}

- (NSString *)currentDesktop {
	for (size_t i = 0; i < _spaceTargetCount; i++) {
		if (!_spaceTargets[i].fullscreen && mak4_space_current(&_spaceTargets[i], _spaceTopology)) {
			char key[48];
			mak4_space_key(&_spaceTargets[i], key);
			return @(key);
		}
	}
	return @"";
}

- (BOOL)prefersFloatingApplets:(NSPanel *)window {
	struct mak4_space_target target = spaceTarget(window);
	char key[48];
	mak4_space_key(&target, key);
	BOOL docked = target.fullscreen || mak4_docking_saved(&_docking, key);
	return mak4_surface_config(mak4_panel_bg_presentation_config(_configuration,
	    target.fullscreen != 0)).floating && !docked;
}

- (void)adoptDesktop:(NSString *)key {
	if (!mak4_docking_adopt(&_docking, key ? key.UTF8String : "")) return;
	_docked = _docking.docked;
	mak4_panel_bg_set_docked(_docked);
	_floatingAnimation = (struct mak4_panel_motion){_docked ? 0 : 1, _docked ? 0 : 1, 0};
	mak4_panel_bg_set_floatingness(_floatingAnimation.target);
}

- (void)applyDocking:(BOOL)touching {
	_docked = _docking.docked;
	mak4_panel_bg_set_docked(_docked);
	_dockings++;
	mak4_panel_motion_retarget(&_floatingAnimation, touching, CACurrentMediaTime());
	if (_appearanceSwitch) mak4_panel_motion_settle(&_floatingAnimation, touching);
}

- (double)revealShiftForConfig:(struct mak4_panel_config)config thickness:(double)thickness reveal:(double)reveal {
	double travel = mak4_reveal_travel(reveal, thickness, 0, 0, 0);
	return config.location == MAK4_PANEL_LOCATION_BOTTOM ? -travel : travel;
}

- (void)updatePopupEdgeForWindow:(NSPanel *)window target:(struct mak4_space_target)target
                         surface:(struct mak4_surface)surface reveal:(double)reveal {
	struct mak4_panel_config popupConfig;
	BOOL floatingApplets;
	double shift;
	CGFloat edge;
	MAK4PanelPreview *view;

	if (!window || !target.screen) return;
	popupConfig = mak4_surface_config(
	    mak4_panel_bg_presentation_config(_configuration, target.fullscreen != 0));
	floatingApplets = [self prefersFloatingApplets:window];
	shift = target.fullscreen ? [self revealShiftForConfig:popupConfig thickness:surface.thickness reveal:reveal] : 0.0;
	edge = NSMaxY(target.screen.frame) -
	    mak4_panel_geometry_popup_edge(popupConfig.location, surface.geometry, floatingApplets) + shift;
	mak4_panel_popup_set(window, edge, floatingApplets ? MAK4_PANEL_LARGE_SPACING : 0);
	view = [self viewIn:window];
	if (view.taskApplet) view.taskApplet.popupEdge = edge;
}

- (void)repositionRemoteTray:(NSPanel *)window {
	MAK4PanelPreview *view = [self viewIn:window];
	NSView *composition = [self compositionIn:window];
	double right;
	struct mak4_space_target target;
	NSArray *items;

	if (!view || !composition || !_spaceTargetCount) return;
	right = view.trayRight;
	target = spaceTarget(window);
	if (target.display != _spaceTargets[0].display) return;
	items = [self trayLayout];
	for (NSDictionary *item in items) {
		NSString *key = item[@"key"];
		NSView *child = key ? childWithIdentifier(composition, key) : nil;
		NSRect f;
		if (![child isKindOfClass:MAK4RemoteSurfaceView.class]) continue;
		f = NSMakeRect(right + [item[@"x"] doubleValue], [item[@"y"] doubleValue],
		    [item[@"width"] doubleValue], [item[@"height"] doubleValue]);
		if (!NSEqualRects(child.frame, f)) child.frame = f;
	}
}

- (void)flushDeferredInputRegions {
	if (!_inputRegionsDeferred) return;
	_inputRegionsDeferred = NO;
	for (NSUInteger i = 0; i < _windows.count && i < _spaceTargetCount; i++) {
		NSPanel *window = _windows[i];
		NSView *composition = [self compositionIn:window];
		NSRect body;
		if (!composition || window.windowNumber <= 0) continue;
		body = composition.frame;
		if (mak4_panel_input_region((uint32_t)window.windowNumber,
		    CGRectMake(NSMinX(body), NSHeight(window.frame) - NSMaxY(body),
		    NSWidth(body), NSHeight(body))))
			fprintf(stderr, "Panel: cannot set input region for window %ld\n", (long)window.windowNumber);
	}
}

- (void)layoutAnimatingPanelsAt:(double)now {
	double *poses = [self copyPosesAt:now];
	double current = mak4_panel_bg_floatingness();
	NSMutableString *key = [NSMutableString new];

	if (!poses || !_windows.count) {
		free(poses);
		_sourceLayoutsDeferred = YES;
		return;
	}
	for (size_t i = 0; i < _spaceTargetCount; i++)
		[key appendFormat:@"%.4f,", poses[i]];
	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	if (![_background updatePoses:poses count:_spaceTargetCount]) {
		free(poses);
		[CATransaction commit];
		[self layoutPanels];
		return;
	}
	_presentationKey = key;
	for (NSUInteger i = 0; i < _windows.count && i < _screens.count && i < _spaceTargetCount; i++) {
		NSPanel *window = _windows[i];
		struct mak4_space_target target = _spaceTargets[i];
		NSView *composition = [self compositionIn:window];
		MAK4PanelPreview *view = [self viewIn:window];
		MAK4AXMenuView *fallback = [self fallbackIn:window];
		NSRect body = [_background panelFrameAtIndex:i];
		char targetKey[48];
		pid_t owner;
		double menuEnd = 0;

		if (!target.screen || !composition || !view || NSIsEmptyRect(body)) continue;
		if (!NSEqualRects(composition.frame, body)) {
			composition.frame = body;
			_inputRegionsDeferred = YES;
		}
		if (!NSEqualRects(view.frame, composition.bounds)) view.frame = composition.bounds;
		mak4_panel_bg_set_floatingness(poses[i]);
		[self updatePopupEdgeForWindow:window target:target
		    surface:mak4_panel_bg_surface(_configuration, _screens[i], target.fullscreen != 0)
		    reveal:(i < _panelRevealCount ? _panelReveals[i] : 1.0)];
		mak4_space_key(&target, targetKey);
		owner = mak4_space_owner(&_spaceState, targetKey);
		if (view.taskApplet) {
			view.taskApplet.activePID = @(owner);
			view.taskApplet.topEdge = mak4_surface_config(_configuration).location == MAK4_PANEL_LOCATION_TOP;
		}
		view.menuEnd = mak4_host_menu_end_get(&_hostState, owner, &menuEnd) ? menuEnd : fallback.menuEnd;
		view.statusWidth = target.display == _spaceTargets[0].display ? [self statusTotal] : 0;
		[view layoutSubtreeIfNeeded];
		[self repositionRemoteTray:window];
		[self layoutRemoteMenu:window owner:owner];
		if (fallback) {
			NSRect ff = composition.bounds;
			ff.origin.x = view.menuStart - fallback.contentLeft;
			ff.size.width = fmax(0.0, (double)NSMaxX(composition.bounds) - ff.origin.x);
			if (!NSEqualRects(fallback.frame, ff)) fallback.frame = ff;
		}
	}
	mak4_panel_bg_set_floatingness(current);
	[CATransaction commit];
	free(poses);
	_sourceLayoutsDeferred = YES;
}

- (void)layoutPanels {
	double started = CACurrentMediaTime(), displayTime = 0, contentTime = 0, remoteTime = 0;
	double *poses = [self copyPosesAt:started], current = mak4_panel_bg_floatingness();
	BOOL animating = mak4_panel_motion_active(_floatingAnimation, started);
	NSMutableString *key = [NSMutableString new];
	NSMutableArray<NSPanel *> *orderIn = [NSMutableArray new], *orderOut = [NSMutableArray new];

	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	if (poses)
		for (size_t i = 0; i < _spaceTargetCount; i++)
			[key appendFormat:@"%.4f,", poses[i]];
	if (![_presentationKey isEqual:key]) {
		NSString *bgErr = nil;
		_presentationKey = key;
		if (![_background updatePoses:poses count:_spaceTargetCount]) {
			[_background setPoses:poses count:_spaceTargetCount];
			if (![_background updateWithConfig:_configuration targets:_spaceTargets
			        count:_spaceTargetCount hosts:_windows updateAppearance:NO error:&bgErr]) {
				fprintf(stderr, "Panel: layout background update failed: %s\n",
				    bgErr.UTF8String ?: "unknown error");
				free(poses);
				mak4_panel_bg_set_floatingness(current);
				[CATransaction commit];
				return;
			}
		}
	}
	double backgroundEnd = CACurrentMediaTime();

	for (NSUInteger i = 0; i < _windows.count && i < _screens.count && i < _spaceTargetCount; i++) {
		NSPanel *window = _windows[i];
		struct mak4_space_target target = _spaceTargets[i];
		if (!target.screen) continue;
		mak4_panel_bg_set_floatingness((poses && i < _spaceTargetCount) ? poses[i] : current);
		struct mak4_surface surface = mak4_panel_bg_surface(_configuration, _screens[i], target.fullscreen != 0);
		struct mak4_panel_config popupConfig = mak4_surface_config(
		    mak4_panel_bg_presentation_config(_configuration, target.fullscreen != 0));
		double reveal = i < _panelRevealCount ? _panelReveals[i] : 1.0, t0, menuEnd = 0;
		double shift = target.fullscreen ?
		    [self revealShiftForConfig:popupConfig thickness:surface.thickness reveal:reveal] :
		    mak4_reveal_travel(reveal, surface.thickness, 0, 0, 0);
		[self updatePopupEdgeForWindow:window target:target surface:surface reveal:reveal];

		NSRect baseFrame = [_background baseFrameAtIndex:i], frame = baseFrame;
		frame.origin.y += shift;
		BOOL inputChanged = !NSEqualRects(window.frame, frame);
		if (inputChanged) [window setFrame:frame display:NO];

		NSView *composition = [self compositionIn:window];
		if (!composition) continue;
		t0 = CACurrentMediaTime();
		NSRect body = [_background panelFrameAtIndex:i];
		if (NSIsEmptyRect(body))
			body = NSMakeRect(NSMinX(surface.frame) - NSMinX(baseFrame),
			    NSMinY(surface.frame) - NSMinY(baseFrame), NSWidth(surface.frame), surface.thickness);
		if ((inputChanged || !NSEqualRects(composition.frame, body) || _inputRegionsDeferred)) {
			if (animating && !inputChanged) {
				_inputRegionsDeferred = YES;
			} else if (window.windowNumber > 0 && mak4_panel_input_region((uint32_t)window.windowNumber,
			    CGRectMake(NSMinX(body), NSHeight(window.frame) - NSMaxY(body),
			    NSWidth(body), NSHeight(body)))) {
				fprintf(stderr, "Panel: cannot set input region for window %ld\n",
				    (long)window.windowNumber);
			}
		}
		if (!NSEqualRects(composition.frame, body)) composition.frame = body;

		MAK4PanelPreview *view = [self viewIn:window];
		if (!view) continue;
		if (!NSEqualRects(view.frame, composition.bounds)) view.frame = composition.bounds;
		char targetKey[48]; mak4_space_key(&target, targetKey);
		pid_t owner = mak4_space_owner(&_spaceState, targetKey);
		if (view.taskApplet) {
			view.taskApplet.activePID = @(owner);
			view.taskApplet.popupEdge = mak4_panel_popup_edge(window);
			view.taskApplet.topEdge = mak4_surface_config(_configuration).location == MAK4_PANEL_LOCATION_TOP;
		}
		view.menuEnd = mak4_host_menu_end_get(&_hostState, owner, &menuEnd) ? menuEnd :
		    [self fallbackIn:window].menuEnd;
		view.statusWidth = target.display == _spaceTargets[0].display ? [self statusTotal] : 0;
		[view layoutSubtreeIfNeeded];
		contentTime += CACurrentMediaTime() - t0;

		t0 = CACurrentMediaTime();
		[self layoutRemoteTray:window];
		[self layoutRemoteMenu:window owner:owner];
		remoteTime += CACurrentMediaTime() - t0;

		MAK4AXMenuView *fallback = [self fallbackIn:window];
		NSRect ff = composition.bounds;
		ff.origin.x = view.menuStart - fallback.contentLeft;
		ff.size.width = fmax(0.0, (double)NSMaxX(composition.bounds) - ff.origin.x);
		if (!NSEqualRects(fallback.frame, ff)) fallback.frame = ff;

		t0 = CACurrentMediaTime();
		if (!animating || !window.visible) [window.contentView displayIfNeeded];
		displayTime += CACurrentMediaTime() - t0;
		if (reveal <= 0) { if (window.visible) [orderOut addObject:window]; }
		else if (!window.visible) [orderIn addObject:window];
	}
	free(poses);
	mak4_panel_bg_set_floatingness(current);
	double commitStart = CACurrentMediaTime();
	[CATransaction commit];
	if (orderIn.count) {
		for (NSPanel *window in orderIn) mak4_panel_material_refresh(window.contentView);
		[CATransaction flush];
		for (NSPanel *window in orderIn) [window orderFrontRegardless];
	}
	for (NSPanel *window in orderOut) { [_unoccludedWindows removeObject:window]; [window orderOut:nil]; }
	if (!animating) _inputRegionsDeferred = NO;
	if (animating && !orderIn.count && !orderOut.count)
		_sourceLayoutsDeferred = YES;
	else
		[self postSourceLayouts];
	if (getenv("MAK4_PROFILE_PANEL"))
		fprintf(stderr, "panel geometry: background %.3f content %.3f "
		    "remote %.3f display %.3f commit %.3f total %.3f ms\n",
		    (backgroundEnd - started) * 1000.0, contentTime * 1000.0,
		    remoteTime * 1000.0, displayTime * 1000.0,
		    (CACurrentMediaTime() - commitStart) * 1000.0,
		    (CACurrentMediaTime() - started) * 1000.0);
}

- (void)animatePanel {
	if (!_running || mak4_overview_active(&_overview)) return;
	double started = CACurrentMediaTime();
	double previous = mak4_panel_bg_floatingness();
	double next = mak4_panel_motion_value(_floatingAnimation, started);
	BOOL active = mak4_panel_motion_active(_floatingAnimation, started);

	mak4_panel_bg_set_floatingness(next);
	if (fabs(next - previous) > 1e-6 || (!active && _inputRegionsDeferred)) {
		if (active) [self layoutAnimatingPanelsAt:started];
		else [self layoutPanels];
		_animationFrames++;
		double elapsed = CACurrentMediaTime() - started;
		if (elapsed > _animationMax) _animationMax = elapsed;
	}
	[self scheduleFloatingFrame];
}

- (NSArray *)windowsForSpace:(uint64_t)space {
	if (_coverage) return _coverage;
	if (!space) return nil;
	if (!_spaceCoverage) _spaceCoverage = [NSMutableDictionary new];
	NSArray *list = _spaceCoverage[@(space)];
	if (!list && (list = CFBridgingRelease(mak4_space_coverage_windows(space))))
		_spaceCoverage[@(space)] = list;
	return list;
}

- (void)measure {
	mak4_update_begin(&_updates, MAK4_UPDATE_MEASURE, 0);
	if (!_running || mak4_overview_active(&_overview)) return;
	size_t nwanted = 0;
	struct mak4_space_target *wanted = copySpaceTargets(_spaceTopology, &nwanted);
	if (nwanted && !mak4_space_targets_equal(wanted, nwanted, _spaceTargets, _spaceTargetCount))
		[self buildWindows];
	free(wanted);
	[self adoptDesktop:[self currentDesktop]];
	BOOL coverageRan = mak4_update_coverage(&_updates) != 0;
	BOOL applyAppearance = coverageRan || _appearanceSwitch, animateAppearance = !_appearanceSwitch;
	if (coverageRan) {
		_snapshots++;
		_coverageSpaces = [NSMutableDictionary new];
		_spaceCoverage = [NSMutableDictionary new];
		[self updateTouching:_coverage];
	}
	mak4_panel_bg_set_floatingness(mak4_panel_motion_value(_floatingAnimation, CACurrentMediaTime()));
	[self scheduleFloatingFrame];
	pid_t front = NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier;
	[self updateFallback:mak4_host_menu_end_has(&_hostState, front) ? 0 : front];

	free(_panelReveals);
	_panelReveals = _spaceTargetCount ? calloc(_spaceTargetCount, sizeof(*_panelReveals)) : NULL;
	_panelRevealCount = _panelReveals ? _spaceTargetCount : 0;
	NSMutableIndexSet *current = [NSMutableIndexSet new];
	pid_t finder = [NSRunningApplication
	    runningApplicationsWithBundleIdentifier:@"com.apple.finder"].firstObject.processIdentifier;
	for (size_t i = 0; i < _spaceTargetCount; i++) {
		BOOL active = mak4_space_current(&_spaceTargets[i], _spaceTopology);
		char key[48];
		if (active) [current addIndex:i];
		mak4_space_key(&_spaceTargets[i], key);
		double reveal = _spaceTargets[i].fullscreen ?
		    (active ? mak4_space_reveal(&_spaceState, key, _spaceTargets[i].space, 0) : 0.0) : 1.0;
		if (_panelReveals) _panelReveals[i] = reveal;
		mak4_space_select_owner(&_spaceState, key, active ? front : finder);
	}
	_currentPanels = current;
	if (applyAppearance) {
		__weak MAK4PanelHost *weak = self;
		NSMutableIndexSet *inactive = [NSMutableIndexSet indexSetWithIndexesInRange:NSMakeRange(0, _windows.count)];
		BOOL (^coveredBlock)(NSRect, uint64_t) = ^BOOL(NSRect region, uint64_t space) {
			MAK4PanelHost *owner = weak;
			if (!owner || !mak4_coverage_needed((__bridge CFDictionaryRef)owner->_configuration)) return NO;
			return owner->_coverage ? [owner covers:owner->_coverage region:region space:space] :
			    [owner covers:[owner windowsForSpace:space] region:region space:0];
		};
		[inactive removeIndexes:current];
		[_background applyAppearance:_configuration coverage:nil indices:current
		    covered:coveredBlock animate:animateAppearance];
		if (inactive.count)
			[_background applyAppearance:_configuration coverage:nil indices:inactive
			    covered:coveredBlock animate:NO];
	}
	_appearanceSwitch = NO;
	[self layoutPanels];
	[self postStatusLayout];
	[self scheduleFloatingFrame];
}

- (BOOL)covers:(NSArray *)list region:(NSRect)region space:(uint64_t)space {
	return [self covers:list region:region space:space touching:NULL count:NULL cap:NULL];
}

- (BOOL)covers:(NSArray *)list region:(NSRect)region space:(uint64_t)space
      touching:(uint32_t **)touching count:(size_t *)count cap:(size_t *)cap {
	double reference = mak4_coverage_primary_height();
	BOOL covered = NO;
	for (NSDictionary *info in list) {
		NSNumber *ownerPid = info[(id)kCGWindowOwnerPID];
		if (ownerPid && !mak4_coverage_owner_eligible((pid_t)ownerPid.intValue)) continue;
		if (!mak4_window_covers((__bridge CFDictionaryRef)info, NSRectToCGRect(region), reference)) continue;
		NSNumber *window = info[(id)kCGWindowNumber];
		BOOL here = !space;
		if (!here) {
			NSArray *spaces = _coverageSpaces[window];
			if (!spaces) {
				if (!(spaces = CFBridgingRelease(mak4_window_spaces(window.unsignedIntValue)))) continue;
				_coverageSpaces[window] = spaces;
			}
			for (NSNumber *candidate in spaces)
				if (candidate.unsignedLongLongValue == space) { here = YES; break; }
		}
		if (!here) continue;
		covered = YES;
		if (!touching) return YES;
		if (*count >= *cap) {
			size_t next = *cap ? *cap * 2 : 16;
			uint32_t *grown = realloc(*touching, next * sizeof(**touching));
			if (!grown) continue;
			*touching = grown; *cap = next;
		}
		(*touching)[(*count)++] = window.unsignedIntValue;
	}
	return covered;
}

- (void)updateTouching:(NSArray *)coverage {
	BOOL needDocking = [_configuration[@"integrated"] boolValue] && [_configuration[@"floating"] boolValue];
	BOOL needOpacity = mak4_coverage_needed((__bridge CFDictionaryRef)_configuration);
	if (!needDocking && !needOpacity) { mak4_window_events_watch(_windowEvents, NULL, 0); return; }
	uint32_t *windows = NULL;
	size_t count = 0, cap = 0;
	for (size_t i = 0; i < _spaceTargetCount; i++) {
		struct mak4_space_target target = _spaceTargets[i];
		if (target.fullscreen || !target.screen) continue;
		NSArray *list = coverage ?: [self windowsForSpace:target.space];
		for (NSDictionary *window in list)
			if ([window[(__bridge id)kCGWindowLayer] intValue] == 0) {
				pid_t pid = [window[(__bridge id)kCGWindowOwnerPID] intValue];
				if (mak4_coverage_owner_eligible(pid)) mak4_window_moves_watch(_moves, pid);
			}
		NSRect region = mak4_panel_bg_coverage_region(_configuration, target.screen, NO);
		BOOL spaceTouching = [self covers:list region:region space:(coverage ? target.space : 0)
		    touching:&windows count:&count cap:&cap];
		if (!needDocking) continue;
		char key[48];
		mak4_space_key(&target, key);
		if (mak4_docking_set(&_docking, key, spaceTouching) && mak4_docking_current(&_docking, key))
			[self applyDocking:spaceTouching];
	}
	mak4_window_events_watch(_windowEvents, windows, count);
	free(windows);
}

- (void)setTouching:(BOOL)touching {
	if (mak4_docking_touch(&_docking, touching)) [self applyDocking:touching];
}

- (void)scheduleFloatingFrame {
	if (!mak4_panel_motion_active(_floatingAnimation, CACurrentMediaTime())) {
		_floatingDisplayLink.paused = YES;
		if (_running && !mak4_overview_active(&_overview)) {
			if (_inputRegionsDeferred) [self flushDeferredInputRegions];
			if (_sourceLayoutsDeferred) [self postSourceLayouts];
		}
		return;
	}
	if (!_floatingDisplayLink) {
		NSScreen *screen = [self currentWindow:NULL].screen ?: NSScreen.mainScreen ?: NSScreen.screens.firstObject;
		if (!screen) return;
		_floatingDisplayLink = [screen displayLinkWithTarget:self selector:@selector(floatingFrame:)];
		[_floatingDisplayLink addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
	}
	_floatingDisplayLink.paused = NO;
}

- (void)floatingFrame:(CADisplayLink *)link {
	if (!_running || mak4_overview_active(&_overview)) { link.paused = YES; return; }
	@try {
		[self animatePanel];
	} @catch (NSException *error) {
		fprintf(stderr, "Panel exception (floatingFrame): %s\n",
		    error.reason.UTF8String ?: "unknown");
		link.paused = YES;
	}
}

- (void)recordFront {
	pid_t pid = NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier;
	if (pid <= 0) return;
	mak4_window_moves_watch(_moves, pid);
	size_t ntargets = 0;
	struct mak4_space_target *targets = copySpaceTargets(_spaceTopology, &ntargets);
	for (size_t i = 0; i < ntargets; i++) {
		if (mak4_space_current(&targets[i], _spaceTopology)) {
			char key[48];
			mak4_space_key(&targets[i], key);
			mak4_space_set_front(&_spaceState, key, pid);
		}
	}
	free(targets);
	[self postFronts];
}

- (void)seedFronts {
	id topology = _spaceTopology;
	__weak MAK4PanelHost *weak = self;
	[self recordFront];
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		struct mak4_space_state seeded = {0};
		@try {
			mak4_space_seed_fronts(&seeded, topology);
		} @catch (NSException *error) {
			fprintf(stderr, "Panel exception (seedFronts): %s\n",
			    error.reason.UTF8String ?: "unknown");
		}
		struct mak4_space_entry *entries = seeded.entries;
		dispatch_async(dispatch_get_main_queue(), ^{
			struct mak4_space_state incoming = {entries};
			MAK4PanelHost *owner = weak;
			@try {
				if (owner && owner->_running && mak4_space_merge_fronts(&owner->_spaceState, &incoming)) {
					[owner postFronts];
					[owner scheduleMeasure];
				}
			} @catch (NSException *error) {
				fprintf(stderr, "Panel exception (seedFronts main): %s\n",
				    error.reason.UTF8String ?: "unknown");
			}
			mak4_space_clear(&incoming);
		});
	});
}

- (void)postFronts {
	NSString *message = CFBridgingRelease(mak4_space_fronts(&_spaceState));
	if ([message isEqual:_frontsSent]) return;
	_frontsSent = message;
	distPost(@"org.mak4.panel.fronts", message);
}

- (int)trayThickness {
	struct mak4_space_target target = {0};
	if ([self currentWindow:&target])
		return (int)lround(mak4_panel_bg_surface(_configuration, target.screen, target.fullscreen != 0).thickness);
	return mak4_surface_config(_configuration).thickness;
}

- (NSArray *)trayLayout {
	int thickness = [self trayThickness];
	if (thickness != _trayThickness) { _trayThickness = thickness; _trayLayout = nil; }
	if (!_trayLayout) {
		NSMutableArray *groups = [NSMutableArray new];
		for (size_t i = 0; i < _hostState.status_count; i++) {
			pid_t pid = _hostState.statuses[i].pid;
			[groups addObject:@{@"pid": @(pid), @"surfaces": _traySurfaces[@(pid)] ?: @[]}];
		}
		if (_running) mak4_tray_add_keyboard(groups, _keyboardActive);
		_trayLayout = mak4_tray_layout(groups, thickness, &_trayWidth);
	}
	return _trayLayout;
}

- (double)statusTotal { [self trayLayout]; return _trayWidth; }

- (BOOL)sendStatusCommand:(NSString *)port command:(const char *)verb argument:(NSString *)argument {
	int direct = port.length ? mak4_status_host_command(_trayTransport, port.UTF8String, verb, argument.UTF8String) : -1;
	return direct >= 0 ? direct : mak4_remote_command(port, verb, argument);
}

- (void)remoteChanged:(NSString *)message kind:(NSString *)kind {
	NSDictionary *data = mak4_remote_decode(message);
	if (![data isKindOfClass:NSDictionary.class] || ![data[@"pid"] isKindOfClass:NSNumber.class] ||
	    ![data[@"surfaces"] isKindOfClass:NSArray.class]) return;
	pid_t pid = [data[@"pid"] intValue];
	if (pid <= 0) return;
	if ([kind isEqual:@"tray"]) {
		if (!_receivingStatusCapability && mak4_status_host_has_pid(_trayTransport, pid)) return;
		if (self.coordinatesStatus) {
			NSMutableSet *wanted = [NSMutableSet new];
			_traySurfaces[@(pid)] = data[@"surfaces"];
			[self watchOwner:pid];
			if ([_fadeSources updateSurfaces:_traySurfaces]) [self publishFadeWindows];
			_trayLayout = nil;
			for (NSDictionary *item in data[@"surfaces"]) {
				if (![item isKindOfClass:NSDictionary.class]) continue;
				if ([item[@"port"] isKindOfClass:NSString.class]) [_sourceLayouts forgetPort:item[@"port"]];
				if ([item[@"raster"] boolValue] && item[@"window"]) [wanted addObject:item[@"window"]];
			}
			NSMutableDictionary *pixels = _trayPixels[@(pid)];
			NSArray *retired = CFBridgingRelease(mak4_retired_set_keys(
			    (__bridge CFDictionaryRef)pixels, (__bridge CFSetRef)wanted));
			if (retired.count) [pixels removeObjectsForKeys:retired];
			if (self.ownsSessionEndpoint) [self statusItemsChanged];
		}
	} else if ([kind isEqual:@"menu"] && [data[@"end"] isKindOfClass:NSNumber.class]) {
		[self applyMenuEnd:[data[@"end"] doubleValue] forPid:pid surfaces:data[@"surfaces"] updateMenus:YES];
	} else return;
	[self scheduleRevealMeasure];
}

- (BOOL)applyMenuEnd:(double)end forPid:(pid_t)pid surfaces:(id)surfaces updateMenus:(BOOL)updateMenus {
	if (end < 0) {
		BOOL changed = mak4_host_menu_end_has(&_hostState, pid);
		[_menuSurfaces removeObjectForKey:@(pid)];
		mak4_host_menu_end_erase(&_hostState, pid);
		[self releaseIdleOwner:pid];
		return changed;
	}
	if (updateMenus) _menuSurfaces[@(pid)] = surfaces;
	else if (!mak4_host_menu_end_has(&_hostState, pid)) { _frontsSent = nil; [self postFronts]; }
	[self watchOwner:pid];
	return mak4_host_menu_end_set(&_hostState, pid, end) != 0;
}

- (void)layoutRemoteMenu:(NSPanel *)window owner:(pid_t)pid {
	struct mak4_space_target target = spaceTarget(window);
	char targetKey[48];
	mak4_space_key(&target, targetKey);
	NSDictionary *selected = nil;
	for (NSDictionary *item in _menuSurfaces[@(pid)])
		if ([item[@"target"] isEqual:@(targetKey)]) { selected = item; break; }
	if (!selected) selected = [_menuSurfaces[@(pid)] firstObject];

	NSView *composition = [self compositionIn:window];
	MAK4RemoteSurfaceView *remote = (MAK4RemoteSurfaceView *)childWithIdentifier(composition, @"remote-menu");
	MAK4AXMenuView *titles = [self fallbackIn:window];
	MAK4PanelPreview *view = [self viewIn:window];
	if (!view.contentFits) { [remote removeFromSuperview]; [titles removeFromSuperview]; return; }
	if (!titles.superview) [composition addSubview:titles];
	if (!selected) {
		[remote removeFromSuperview];
		if (titles.showsOwner) [titles clear];
		return;
	}
	if (!remote) {
		remote = [MAK4RemoteSurfaceView new];
		remote.identifier = @"remote-menu";
		[composition addSubview:remote];
	}
	remote.owner = pid;
	remote.port = [selected[@"port"] isKindOfClass:NSString.class] ? selected[@"port"] : nil;
	remote.sourceWindow = [selected[@"window"] integerValue];
	remote.frame = NSMakeRect(view.menuStart - [selected[@"inset"] doubleValue], 0,
	    [selected[@"width"] doubleValue], [selected[@"height"] doubleValue]);
	[titles showOwnerTitles:[selected[@"titles"] isKindOfClass:NSArray.class] ? selected[@"titles"] : @[]
	    port:remote.port window:remote.sourceWindow open:[selected[@"open"] integerValue]
	    offset:titles.contentLeft - [selected[@"inset"] doubleValue]];
}

- (void)layoutRemoteTray:(NSPanel *)window {
	MAK4PanelPreview *view = [self viewIn:window];
	NSView *composition = [self compositionIn:window];
	double right = view.trayRight;
	struct mak4_space_target target = spaceTarget(window);
	NSArray *items = (_spaceTargetCount && target.display == _spaceTargets[0].display) ? [self trayLayout] : @[];
	NSColor *color = [self fallbackIn:window].foreground;
	if (!mak4_panel_tray_changed(composition, items,
	    NSMakeRect(right, 0, NSWidth(view.bounds), NSHeight(view.bounds)), color)) return;
	NSMutableSet<NSString *> *wanted = [NSMutableSet new];
	__weak MAK4PanelHost *weak = self;
	for (NSDictionary *item in items) {
		pid_t pid = [item[@"pid"] intValue];
		NSString *key = item[@"key"];
		MAK4RemoteSurfaceView *remote = (MAK4RemoteSurfaceView *)mak4_panel_child(
		    composition, key, ^NSView *{ return [MAK4RemoteSurfaceView new]; });
		[wanted addObject:key];
		[remote configureTrayItem:item pixels:_trayPixels[@(pid)][item[@"window"]]];
		if (!remote.statusCommand) {
			__weak MAK4RemoteSurfaceView *weakRemote = remote;
			remote.statusCommand = ^BOOL(const char *verb, NSString *argument) {
				return [weak sendStatusCommand:weakRemote.port command:verb argument:argument];
			};
		}
		if (remote.applet && !remote.port.length && !remote.popupEdge) {
			__weak NSPanel *weakWindow = window;
			remote.popupEdge = ^CGFloat { return mak4_panel_popup_edge(weakWindow); };
		}
		if (remote.applet && _trayPixels[@(pid)][item[@"window"]])
			[_trayPixels[@(pid)] removeObjectForKey:item[@"window"]];
		remote.frame = NSMakeRect(right + [item[@"x"] doubleValue], [item[@"y"] doubleValue],
		    [item[@"width"] doubleValue], [item[@"height"] doubleValue]);
		if (remote.applet) { remote.appletColor = color; [remote drawApplet]; }
	}
	mak4_panel_remove_children(composition, wanted);
}

- (void)postSourceLayouts {
	_sourceLayoutsDeferred = NO;
	NSMutableDictionary<NSString *, NSMutableArray *> *layouts = [NSMutableDictionary new];
	NSMutableSet *trayPorts = [NSMutableSet new];
	NSNumber *hiddenScale = nil;

	for (NSDictionary *surfaces in @[_traySurfaces, _menuSurfaces])
		for (NSNumber *pid in surfaces)
			for (NSDictionary *item in surfaces[pid]) {
				NSString *port = item[@"port"];
				if ([port isKindOfClass:NSString.class] && port.length) {
					if (!layouts[port]) layouts[port] = [NSMutableArray new];
					if (surfaces == _traySurfaces) [trayPorts addObject:port];
				}
			}
	if (_running && !mak4_overview_active(&_overview)) {
		for (NSUInteger windowIndex = 0; windowIndex < _windows.count; windowIndex++) {
			NSPanel *window = _windows[windowIndex];
			if (!window.visible) continue;
			struct mak4_space_target target = spaceTarget(window);
			BOOL current = !target.space || (_currentPanels ?
			    [_currentPanels containsIndex:windowIndex] :
			    mak4_space_current(&target, _spaceTopology));
			if (!current) continue;
			NSNumber *scale = nil, *spacing = nil, *popup = nil;
			for (NSView *child in [self compositionIn:window].subviews) {
				if (![child isKindOfClass:MAK4RemoteSurfaceView.class]) continue;
				MAK4RemoteSurfaceView *remote = (MAK4RemoteSurfaceView *)child;
				BOOL isTray = [remote.identifier hasPrefix:@"tray/"];
				if (!(isTray || [remote.identifier isEqual:@"remote-menu"]) ||
				    !remote.port.length || !layouts[remote.port] || remote.hidden)
					continue;
				if (!scale) {
					CGFloat edge = mak4_panel_popup_edge(window);
					scale = @(window.backingScaleFactor);
					spacing = @(mak4_panel_popup_spacing(window));
					popup = isfinite(edge) ? @(edge) : nil;
				}
				NSRect frame = [window convertRectToScreen:[remote convertRect:remote.bounds toView:nil]];
				NSValue *cell = (remote.raster || remote.interactive) && isTray ?
				    [NSValue valueWithSize:remote.bounds.size] : nil;
				if (!appendPlacement(layouts[remote.port], @(remote.sourceWindow),
				    frame, scale, spacing, popup, cell, 1, remote.applet != nil)) return;
			}
		}
	}
	if (_running) {
		for (NSDictionary *item in _trayLayout ?: [self trayLayout]) {
			NSString *port = item[@"port"];
			if (![item[@"raster"] boolValue] || ![port isKindOfClass:NSString.class] ||
			    !layouts[port] || mak4_layout_has_window((__bridge CFArrayRef)layouts[port],
			        (__bridge CFTypeRef)item[@"window"]))
				continue;
			if (!hiddenScale)
				hiddenScale = @(_windows.count ? _windows.firstObject.backingScaleFactor :
				    NSScreen.mainScreen.backingScaleFactor);
			NSValue *cell = [NSValue valueWithSize:NSMakeSize([item[@"width"] doubleValue], [item[@"height"] doubleValue])];
			if (!appendPlacement(layouts[port], item[@"window"], NSZeroRect,
			    hiddenScale, nil, nil, cell, 0, mak4_panel_tray_applet(item) != nil)) return;
		}
	}
	[_sourceLayouts publish:layouts sender:^BOOL(NSString *port, NSArray *frames) {
		if ([self sendStatusCommand:port command:"remote-layout" argument:mak4_remote_encode(frames)]) return YES;
		if (mak4_status_host_has(_trayTransport, port.UTF8String) || ![trayPorts containsObject:port]) return NO;
		distPost(mak4_remote_channel("org.mak4.panel.source-layout"),
		    mak4_remote_encode(@{@"port": port, @"frames": frames}));
		return YES;
	}];
}

- (void)postStatusLayout {
	struct mak4_space_target target = {0};
	NSPanel *window;
	if (!self.coordinatesStatus || !(window = [self currentWindow:&target])) return;
	int thickness = [self trayThickness];
	BOOL visible = window.visible;
	for (size_t i = 0; i < _hostState.status_count; i++) {
		pid_t pid = _hostState.statuses[i].pid;
		char message[160];
		snprintf(message, sizeof(message), "%d %.2f %.2f %.2f %d %llu %d",
		    pid, 0.0, 0.0, (double)thickness, visible ? 1 : 0,
		    (unsigned long long)target.parent, mak4_overview_active(&_overview) ? 1 : 0);
		if (!strcmp(mak4_host_status_sent(&_hostState, pid), message)) continue;
		int direct = mak4_status_host_command_pid(_trayTransport, pid, "remote-status-layout", message);
		if (direct == 1 || (direct < 0 && [self sendStatusCommand:[self trayPortForPid:pid]
		        command:"remote-status-layout" argument:@(message)])) {
			mak4_host_status_mark_sent(&_hostState, pid, message);
		} else if (direct < 0) {
			distPost(@"org.mak4.panel.status-layout", @(message));
			mak4_host_status_mark_sent(&_hostState, pid, message);
		}
	}
}

- (void)ownerExited:(pid_t)pid {
	mak4_owner_watch_stop((struct mak4_owner_watch *)_ownerExits[@(pid)].pointerValue);
	[_ownerExits removeObjectForKey:@(pid)];
	mak4_window_moves_forget(_moves, pid);
	mak4_space_forget_pid(&_spaceState, pid);
	[self postFronts];
	[self menuChanged:[NSString stringWithFormat:@"%d -1", pid]];
	[self statusOwnerExited:pid];
	[self scheduleFrameRefresh];
}

- (void)statusOwnerExited:(pid_t)pid {
	char path[PATH_MAX];
	[_statusRebinds removeObjectForKey:@(pid)];
	mak4_status_host_forget(_trayTransport, pid);
	snprintf(path, sizeof(path), "%s/status.pids", [self statusState].fileSystemRepresentation);
	mak4_status_record_forget(path, pid);
	[self statusChanged:[NSString stringWithFormat:@"%d -1", pid]];
}

- (void)watchOwner:(pid_t)pid {
	NSNumber *key = @(pid);
	struct mak4_owner_watch *previous = (struct mak4_owner_watch *)_ownerExits[key].pointerValue;
	__weak MAK4PanelHost *weak = self;
	struct mak4_owner_watch *watch = mak4_owner_watch_update(previous, pid,
	    ^(const struct mak4_owner_watch *token) {
		MAK4PanelHost *owner = weak;
		if (owner && [owner->_ownerExits[key] pointerValue] == token) [owner ownerExited:pid];
	});
	if (!watch) [_ownerExits removeObjectForKey:key];
	else if (watch != previous) _ownerExits[key] = [NSValue valueWithPointer:watch];
}

- (void)releaseIdleOwner:(pid_t)pid {
	NSNumber *key = @(pid);
	if (mak4_host_menu_end_has(&_hostState, pid) || _menuSurfaces[key] ||
	    _traySurfaces[key] || _trayPixels[key] || mak4_host_status_has(&_hostState, pid)) return;
	mak4_owner_watch_stop((struct mak4_owner_watch *)_ownerExits[key].pointerValue);
	[_ownerExits removeObjectForKey:key];
}

- (void)statusChanged:(NSString *)object {
	NSArray<NSString *> *parts = [object componentsSeparatedByString:@" "];
	if (parts.count != 2) return;
	pid_t pid = (pid_t)parts[0].intValue;
	double width = parts[1].doubleValue;
	if (pid <= 0 || !isfinite(width) || (!_receivingStatusCapability &&
	    mak4_status_host_has_pid(_trayTransport, pid))) return;
	_trayLayout = nil;
	if (width < 0) {
		[_statusRebinds removeObjectForKey:@(pid)];
		mak4_host_status_remove(&_hostState, pid);
		[_traySurfaces removeObjectForKey:@(pid)];
		[_trayPixels removeObjectForKey:@(pid)];
		if ([_fadeSources updateSurfaces:_traySurfaces]) [self publishFadeWindows];
		[self releaseIdleOwner:pid];
	} else {
		mak4_host_status_add(&_hostState, pid);
		mak4_host_status_invalidate(&_hostState, pid);
		[self watchOwner:pid];
	}
	[self scheduleRevealMeasure];
}

- (void)updateFallback:(pid_t)pid {
	if (pid == _fallbackPid) return;
	mak4_menu_query_stop(_fallbackQuery); _fallbackQuery = NULL;
	_fallbackItems = nil; _fallbackPid = pid;
	NSUInteger token = ++_fallbackToken;
	for (NSPanel *window in _windows) [[self fallbackIn:window] clear];
	if (!pid || pid == getpid()) return;
	__weak MAK4PanelHost *weak = self;
	dispatch_async(dispatch_get_main_queue(), ^{
		MAK4PanelHost *owner = weak;
		@try {
			if (!owner || owner->_fallbackToken != token || mak4_host_menu_end_has(&owner->_hostState, pid)) return;
			owner->_fallbackQuery = mak4_menu_query_start(pid, mak4_panel_host_ax_copy, ^(CFArrayRef items) {
				MAK4PanelHost *host = weak;
				@try {
					if (!host || host->_fallbackToken != token || mak4_host_menu_end_has(&host->_hostState, pid)) return;
					host->_fallbackItems = (__bridge NSArray *)items;
					for (NSPanel *window in host->_windows) [[host fallbackIn:window] showItems:host->_fallbackItems];
					[host scheduleMeasure];
				} @catch (NSException *error) {
					fprintf(stderr, "Panel exception (fallback query): %s\n",
					    error.reason.UTF8String ?: "unknown");
				}
			});
		} @catch (NSException *error) {
			fprintf(stderr, "Panel exception (updateFallback): %s\n",
			    error.reason.UTF8String ?: "unknown");
		}
	});
}

- (void)scheduleUpdate:(int)kind coverage:(BOOL)changed block:(void (^)(MAK4PanelHost *))block {
	uint64_t ticket = mak4_update_request(&_updates, kind, changed);
	if (!ticket) return;
	__weak MAK4PanelHost *weak = self;
	CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
		MAK4PanelHost *owner = weak;
		@try {
			if (owner && mak4_update_begin(&owner->_updates, kind, ticket)) block(owner);
		} @catch (NSException *error) {
			fprintf(stderr, "Panel exception (scheduled update %d): %s\n",
			    kind, error.reason.UTF8String ?: "unknown");
		}
	});
	CFRunLoopWakeUp(CFRunLoopGetMain());
}

- (void)scheduleMeasure { mak4_update_invalidate(&_updates); [self scheduleRevealMeasure]; }
- (void)scheduleRevealMeasure { [self scheduleUpdate:MAK4_UPDATE_MEASURE coverage:NO block:^(MAK4PanelHost *o) { [o measure]; }]; }
- (void)scheduleFrameRefresh { [self scheduleFrameRefreshWithCoverage:YES]; }
- (void)scheduleBuildWindows { _windowsDirty = YES; [self scheduleFrameRefresh]; }

- (void)scheduleFrameRefreshWithCoverage:(BOOL)changed {
	[self scheduleUpdate:MAK4_UPDATE_FRAMES coverage:changed block:^(MAK4PanelHost *owner) {
		if (!owner->_running) return;
		if (owner->_windowsDirty) { owner->_windowsDirty = NO; [owner buildWindows]; }
		else owner->_spaceTopology = mak4_native_managed_displays();
		if (owner->_frontDirty) {
			owner->_frontDirty = NO;
			mak4_space_reveals_invalidate(&owner->_spaceState);
			[owner recordFront];
		}
		[owner scheduleRevealMeasure];
	}];
}

- (void)menuChanged:(NSString *)object {
	struct Mak4MenuNotice notice;
	if (!mak4_menu_notice(object.UTF8String, &notice)) return;
	if ([self applyMenuEnd:notice.end forPid:notice.pid surfaces:nil updateMenus:NO] &&
	    notice.pid == NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier)
		[self scheduleRevealMeasure];
}

- (void)revealSpace:(uint64_t)space {
	if (!_running) return;
	if (_panelRevealCount != _spaceTargetCount) { [self scheduleRevealMeasure]; return; }
	BOOL changed = NO;
	for (size_t i = 0; i < _spaceTargetCount && i < _windows.count; i++) {
		struct mak4_space_target target = _spaceTargets[i];
		if (!target.fullscreen || !target.screen ||
		    (space && target.space != space && target.parent != space) ||
		    ![_currentPanels containsIndex:i]) continue;
		char key[48];
		mak4_space_key(&target, key);
		double amount = mak4_space_reveal(&_spaceState, key, target.space, 1);
		if (mak4_overview_active(&_overview)) continue;
		_panelReveals[i] = amount;
		[self updatePopupEdgeForWindow:_windows[i] target:target
		    surface:mak4_panel_bg_surface(_configuration, target.screen, YES) reveal:amount];
		BOOL restoring = amount > 0 && !_windows[i].visible;
		if (mak4_panel_reveal(_windows[i], [_background baseFrameAtIndex:i], amount,
		    NSHeight([self compositionIn:_windows[i]].bounds))) changed = YES;
		if (restoring) mak4_panel_material_refresh(_windows[i].contentView);
	}
	if (changed) [self postSourceLayouts];
}

- (NSString *)statusState {
	char buf[PATH_MAX];
	mak4_host_status_state_dir_for(_menubarOnly ? "menu-bar-host" : "panel", buf, sizeof(buf));
	return @(buf);
}

- (NSMutableSet<NSNumber *> *)hostedStatusOwners {
	NSString *record = [[self statusState] stringByAppendingPathComponent:@"status.pids"];
	NSMutableSet<NSNumber *> *hosted = [NSMutableSet new];
	NSString *contents = [NSString stringWithContentsOfFile:record encoding:NSUTF8StringEncoding error:nil] ?: @"";
	for (NSString *line in [contents componentsSeparatedByString:@"\n"])
		if (line.intValue > 0) [hosted addObject:@(line.intValue)];
	return hosted;
}

- (void)attachStatusOwners:(NSSet<NSNumber *> *)discovered {
	NSString *state = [self statusState];
	NSMutableSet<NSNumber *> *hosted = [self hostedStatusOwners];
	NSMutableSet<NSNumber *> *owners = [discovered mutableCopy];
	[owners addObjectsFromArray:_traySurfaces.allKeys];
	if (!_statusPending) _statusPending = [NSMutableSet new];
	__weak MAK4PanelHost *weak = self;
	for (NSNumber *pid in owners) {
		NSString *port = [self trayPortForPid:pid.intValue];
		char path[PROC_PIDPATHINFO_MAXSIZE] = {0};
		if ((port.length && mak4_status_host_has(_trayTransport, port.UTF8String)) ||
		    ([hosted containsObject:pid] && !port.length) ||
		    [_statusPending containsObject:pid] || pid.intValue == getpid() ||
		    proc_pidpath(pid.intValue, path, sizeof(path)) <= 0 ||
		    strstr(path, "WindowServer") || mak4_host_disposable_owner(pid.intValue))
			continue;
		uint64_t birth = mak4_status_owner_birth(pid.intValue);
		if (!birth || (port.length && [_statusRebinds[pid] unsignedLongLongValue] == birth)) continue;
		if (port.length) _statusRebinds[pid] = @(birth);
		[_statusPending addObject:pid];
		[self watchOwner:pid.intValue];
		if (!mak4_status_launch(_statusLaunches, _root, state, pid.intValue, ^(int success) {
			MAK4PanelHost *owner = weak;
			if (!owner) return;
			[owner->_statusPending removeObject:pid];
			if (!success) [owner->_statusRebinds removeObjectForKey:pid];
		})) {
			[_statusPending removeObject:pid];
			[_statusRebinds removeObjectForKey:pid];
		}
	}
}

- (void)statusItemsChanged {
	if (!_running || !self.ownsSessionEndpoint || !self.coordinatesStatus ||
	    mak4_status_startup_pending(&_statusStartup)) return;
	if (_statusScanPending) { _statusScanQueued = YES; return; }
	_statusScanPending = YES;
	_statusScanQueued = NO;
	NSUInteger generation = _generation;
	NSMutableSet<NSNumber *> *hosted = [self hostedStatusOwners];
	[hosted addObjectsFromArray:_traySurfaces.allKeys];
	__weak MAK4PanelHost *weak = self;
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
		NSSet<NSNumber *> *owners = nil;
		@try {
			owners = CFBridgingRelease(mak4_status_discover((__bridge CFSetRef)hosted));
		} @catch (NSException *error) {
			fprintf(stderr, "Panel exception (statusItemsChanged): %s\n",
			    error.reason.UTF8String ?: "unknown");
		}
		dispatch_async(dispatch_get_main_queue(), ^{
			MAK4PanelHost *host = weak;
			@try {
				if (!host || !host->_running || host->_generation != generation) return;
				host->_statusScanPending = NO;
				if (owners) [host attachStatusOwners:owners];
				if (host->_statusScanQueued) {
					host->_statusScanQueued = NO;
					[host statusItemsChanged];
				}
			} @catch (NSException *error) {
				fprintf(stderr, "Panel exception (statusItemsChanged main): %s\n",
				    error.reason.UTF8String ?: "unknown");
			}
		});
	});
}

- (void)readTrayPixels {
	struct released_frame released[32];
	size_t nreleased = 0;
	[CATransaction begin];
	@try {
		for (unsigned i = 0; i < 32 && MACH_PORT_VALID(_trayPixelPort); i++) {
			pid_t pid = 0; uint64_t identity = 0;
			IOSurfaceRef surface = NULL; mach_port_t control = MACH_PORT_NULL;
			kern_return_t result = mak4_status_receive_pixels(_trayPixelPort, 0, &pid, &identity, &surface, &control);
			if (result == MACH_RCV_TIMED_OUT) break;
			if (result != KERN_SUCCESS) continue;
			BOOL admitted = !control || mak4_status_host_accepts(_trayTransport, pid, control), known = NO, drawn = NO;
			for (NSDictionary *item in _traySurfaces[@(pid)])
				if ([item[@"raster"] boolValue] && [item[@"window"] unsignedLongLongValue] == identity) {
					known = YES; drawn = mak4_panel_tray_applet(item) != nil; break;
				}
			if (!admitted || !known) {
				_trayPixelRejects++;
				if (admitted && !known && control) mak4_status_host_retry(_trayTransport, pid, control, identity);
				if (MACH_PORT_VALID(control)) mach_port_deallocate(mach_task_self(), control);
				CFRelease(surface);
				continue;
			}
			if (MACH_PORT_VALID(control)) mach_port_deallocate(mach_task_self(), control);
			if (!drawn) {
				if (!_trayPixels[@(pid)]) _trayPixels[@(pid)] = [NSMutableDictionary new];
				IOSurfaceRef old = (__bridge IOSurfaceRef)_trayPixels[@(pid)][@(identity)];
				if (old && old != surface && nreleased < 32)
					released[nreleased++] = (struct released_frame){pid, identity, IOSurfaceGetID(old)};
				_trayPixels[@(pid)][@(identity)] = (__bridge id)surface;
				for (NSPanel *window in _windows)
					for (NSView *view in [self compositionIn:window].subviews) {
						MAK4RemoteSurfaceView *rv;
						if ([view isKindOfClass:MAK4RemoteSurfaceView.class] &&
						    (rv = (MAK4RemoteSurfaceView *)view).owner == pid &&
						    rv.sourceWindow == (NSInteger)identity)
							rv.pixels = (__bridge id)surface;
					}
			}
			CFRelease(surface);
		}
		if (nreleased) {
			__weak MAK4PanelHost *weak = self;
			NSData *batch = [NSData dataWithBytes:released length:nreleased * sizeof(*released)];
			[CATransaction setCompletionBlock:^{
				MAK4PanelHost *host = weak;
				const struct released_frame *items = batch.bytes;
				size_t n = batch.length / sizeof(*items);
				if (!host || !host->_trayTransport) return;
				for (size_t j = 0; j < n; j++) {
					char arg[64];
					snprintf(arg, sizeof(arg), "%llu %u", (unsigned long long)items[j].identity, items[j].surface);
					mak4_status_host_command_pid(host->_trayTransport, items[j].owner, "remote-pixels-released", arg);
				}
			}];
		}
	} @catch (NSException *error) {
		fprintf(stderr, "Panel exception (readTrayPixels): %s\n",
		    error.reason.UTF8String ?: "unknown");
	} @finally {
		[CATransaction commit];
	}
}

- (void)startTrayPixels {
	NSString *name = mak4_remote_channel("org.mak4.panel.status-pixels");
	__weak MAK4PanelHost *weak = self;
	host_need(mak4_status_pixels_listen(name.UTF8String, &_trayPixelPort) == KERN_SUCCESS,
	    "Cannot register status-pixel receiver");
	_trayPixelSource = dispatch_source_create(DISPATCH_SOURCE_TYPE_MACH_RECV,
	    _trayPixelPort, 0, dispatch_get_main_queue());
	host_need(_trayPixelSource != nil, "Cannot create status-pixel event source");
	_trayTransport = mak4_status_host_start(
	    [mak4_remote_channel("org.mak4.panel.status-control") UTF8String], _trayPixelPort,
	    ^(pid_t pid, const char *portName) {
		MAK4PanelHost *host = weak;
		if (!host) return;
		@try {
			[host->_trayPixels removeObjectForKey:@(pid)];
			mak4_host_status_invalidate(&host->_hostState, pid);
			[host->_sourceLayouts forgetPort:@(portName)];
			[host watchOwner:pid];
			[host scheduleRevealMeasure];
		} @catch (NSException *error) {
			fprintf(stderr, "Panel exception (status peer): %s\n",
			    error.reason.UTF8String ?: "unknown");
		}
	}, ^(pid_t pid, const char *verb, const char *argument) {
		MAK4PanelHost *host = weak;
		if (!host) return;
		host->_receivingStatusCapability = YES;
		@try {
			if (!strcmp(verb, "retry")) {
				mak4_host_status_invalidate(&host->_hostState, pid);
				[host->_sourceLayouts forgetPort:@(argument)];
				[host scheduleRevealMeasure];
			}
			if (!strcmp(verb, "status") && @(argument).intValue == pid) [host statusChanged:@(argument)];
			if (!strcmp(verb, "tray")) {
				id data = mak4_remote_decode(@(argument));
				if ([data isKindOfClass:NSDictionary.class] && [data[@"pid"] intValue] == pid)
					[host remoteChanged:@(argument) kind:@"tray"];
			}
		} @catch (NSException *error) {
			fprintf(stderr, "Panel exception (status control): %s\n",
			    error.reason.UTF8String ?: "unknown");
		} @finally { host->_receivingStatusCapability = NO; }
	});
	host_need(_trayTransport != NULL, "Cannot register status-control receiver");
	dispatch_source_set_event_handler(_trayPixelSource, ^{ [weak readTrayPixels]; });
	mach_port_t port = _trayPixelPort;
	dispatch_source_set_cancel_handler(_trayPixelSource, ^{ mak4_status_pixels_close(port); });
	dispatch_resume(_trayPixelSource);
	mak4_panel_serving();
}

- (void)stopAwaitingDock {
	if (!_awaitingDock) return;
	_awaitingDock = NO;
	[NSWorkspace.sharedWorkspace removeObserver:self forKeyPath:@"runningApplications"];
}

- (void)observeValueForKeyPath:(NSString *)key ofObject:(id)object
                        change:(NSDictionary *)change context:(void *)context {
	if (object == NSWorkspace.sharedWorkspace && [key isEqual:@"runningApplications"]) {
		@try {
			[self repairDock:nil];
		} @catch (NSException *error) {
			fprintf(stderr, "Panel exception (KVO runningApplications): %s\n",
			    error.reason.UTF8String ?: "unknown");
		}
		return;
	}
	[super observeValueForKeyPath:key ofObject:object change:change context:context];
}

- (void)repairDock:(NSRunningApplication *)app {
	if (_menubarOnly || !self.ownsSessionEndpoint || !_running) return;
	@try {
		if (!app) app = [NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.dock"].firstObject;
		if (!app) {
			mak4_panel_ready_dock(0);
			if (!_awaitingDock) {
				fprintf(stderr, "Panel: Dock is absent; applets await Dock readiness\n");
				_awaitingDock = YES;
				[NSWorkspace.sharedWorkspace addObserver:self forKeyPath:@"runningApplications" options:0 context:NULL];
			}
			return;
		}
		if (![app.bundleIdentifier isEqual:@"com.apple.dock"] || app.terminated || app.processIdentifier == _dockPid) return;
		[self stopAwaitingDock];
		mak4_panel_ready_dock(1);
		pid_t pid = app.processIdentifier;
		mak4_dock_session_stop(_dockSession); _dockSession = NULL;
		_dockReady = NO; _dockPid = pid;
		__weak MAK4PanelHost *weak = self;
		_dockWatch = mak4_owner_watch_update(_dockWatch, pid, ^(const struct mak4_owner_watch *watch) {
			MAK4PanelHost *owner = weak;
			if (!owner || owner->_dockWatch != watch) return;
			@try {
				mak4_owner_watch_stop(owner->_dockWatch); owner->_dockWatch = NULL;
				mak4_dock_session_stop(owner->_dockSession); owner->_dockSession = NULL;
				owner->_dockPid = 0; owner->_dockReady = NO;
				[owner repairDock:nil];
			} @catch (NSException *error) {
				fprintf(stderr, "Panel exception (dock exit): %s\n",
				    error.reason.UTF8String ?: "unknown");
			}
		});
		_dockSession = mak4_dock_session_start(_root.fileSystemRepresentation,
		    [NSTemporaryDirectory() stringByAppendingPathComponent:@"mak4"].fileSystemRepresentation, pid, ^(int success) {
			MAK4PanelHost *owner = weak;
			if (!owner || !owner->_running || owner->_dockPid != pid) return;
			@try {
				owner->_dockReady = success;
				mak4_overview_refresh(&owner->_overview, 0);
				if (success) {
					[owner publishFadeWindows];
					milestone("ready");
					mak4_panel_ready_dock(0);
					[owner watchApplets];
					[owner serveDock];
				} else fprintf(stderr, "Panel: Dock %d retirement and fade setup failed\n", pid);
			} @catch (NSException *error) {
				fprintf(stderr, "Panel exception (dock session): %s\n",
				    error.reason.UTF8String ?: "unknown");
			}
		});
	} @catch (NSException *error) {
		fprintf(stderr, "Panel exception (repairDock): %s\n",
		    error.reason.UTF8String ?: "unknown");
	}
}

static void appletsChanged(void *context) {
	MAK4PanelHost *host = (__bridge MAK4PanelHost *)context;
	@try {
		BOOL keyboard = tray_applets_active("keyboard") != 0;
		if (keyboard != host->_keyboardActive) {
			host->_keyboardActive = keyboard;
			host->_trayLayout = nil;
			[host scheduleRevealMeasure];
		}
		for (NSPanel *window in host->_windows)
			for (NSView *view in [host compositionIn:window].subviews)
				if ([view isKindOfClass:MAK4RemoteSurfaceView.class] && ((MAK4RemoteSurfaceView *)view).applet)
					[(MAK4RemoteSurfaceView *)view drawApplet];
	} @catch (NSException *error) {
		fprintf(stderr, "Panel exception (appletsChanged): %s\n",
		    error.reason.UTF8String ?: "unknown");
	}
}

- (void)serveDock {
	if (!_running) return;
	if (!_badges) {
		__weak MAK4PanelHost *weak = self;
		MAK4DockItems *model = _model;
		_badges = [[MAK4DockBadges alloc]
		    initWithDaemon:[_root stringByAppendingPathComponent:@"build/mak4-dockd"]
		           service:[NSString stringWithFormat:@"org.mak4.dockd.%u", getuid()]];
		_badges.changed = ^(NSDictionary *badges) { [model setBadges:badges]; };
		_badges.died = ^(BOOL served) {
			MAK4PanelHost *owner = weak;
			NSError *failure = nil;
			if (!owner || !owner->_running) return;
			if (served && owner->_dockPid > 0) {
				fprintf(stderr, "Panel: mak4-dockd died holding the Dock server; restarting Dock %d\n",
				    owner->_dockPid);
				kill(owner->_dockPid, SIGTERM);
			}
			if (owner->_badgeRestarts >= 3) return;
			owner->_badgeRestarts++;
			if (![owner->_badges start:&failure])
				fprintf(stderr, "Panel: cannot restart mak4-dockd: %s\n", failure.localizedDescription.UTF8String);
		};
	}
	NSError *error = nil;
	if (!_badges.running && ![_badges start:&error])
		fprintf(stderr, "Panel: cannot start mak4-dockd: %s\n", error.localizedDescription.UTF8String);
}

- (void)watchApplets {
	char trayDir[PATH_MAX];
	if (_watchingApplets || !_running) return;
	_watchingApplets = YES;
	if (!mak4_asset_dir(_root.fileSystemRepresentation, "tray", trayDir, sizeof(trayDir)))
		snprintf(trayDir, sizeof(trayDir), "%s/assets/tray", _root.fileSystemRepresentation);
	tray_applets_watch(trayDir, appletsChanged, (__bridge void *)self);
}

- (void)cancelStatusStartupWatch {
	mak4_owner_watch_stop(_statusStartupWatch); _statusStartupWatch = NULL;
	if (_statusStartupWatched) { notify_cancel(_statusStartupToken); _statusStartupWatched = NO; }
}

- (void)finishStatusStartup {
	if (!mak4_status_startup_finish(&_statusStartup)) return;
	[self cancelStatusStartupWatch];
	mak4_panel_ready_release();
	__weak MAK4PanelHost *weak = self;
	dispatch_async(dispatch_get_main_queue(), ^{ [weak statusItemsChanged]; });
}

- (void)beginStatusStartup {
	host_need(mak4_status_startup_begin(&_statusStartup, getenv("MAK4_STATUS_SETUP")), "Invalid status-startup token");
	if (!mak4_status_startup_pending(&_statusStartup)) return;
	__weak MAK4PanelHost *weak = self;
	mak4_panel_ready_hold();
	_statusStartupWatched = notify_register_dispatch(_statusStartup.notice, &_statusStartupToken,
	    dispatch_get_main_queue(), ^(int token) { (void)token; [weak finishStatusStartup]; }) == NOTIFY_STATUS_OK;
	host_need(_statusStartupWatched, "Cannot watch initial status setup");
	_statusStartupWatch = mak4_owner_watch_update(NULL, _statusStartup.controller,
	    ^(const struct mak4_owner_watch *watch) {
		MAK4PanelHost *owner = weak;
		if (owner && owner->_statusStartupWatch == watch) [owner finishStatusStartup];
	});
	host_need(_statusStartupWatch != NULL, "Cannot watch status-startup controller");
}

- (void)handleActiveSpaceDidChange {
	if (!_running) return;
	_spaceTopology = mak4_native_managed_displays();
	mak4_space_reveals_reset(&_spaceState);
	[self adoptDesktop:[self currentDesktop]];
	[self publishFadeWindows];
	BOOL refreshed = NO;
	for (NSPanel *w in _windows) {
		struct mak4_space_target t = spaceTarget(w);
		if (w.visible && mak4_space_current(&t, _spaceTopology)) {
			mak4_panel_material_refresh(w.contentView);
			refreshed = YES;
		}
		[[self fallbackIn:w] cancelMenu];
	}
	if (refreshed) [CATransaction flush];
	_frontDirty = YES;
	[self scheduleFrameRefreshWithCoverage:NO];
}

- (void)handleApplicationActivated { _frontDirty = YES; [self scheduleFrameRefreshWithCoverage:NO]; }

- (void)handleWindowEvent:(uint32_t)type {
	if (!_running) return;
	if (type == 0x32b) [self scheduleFrameRefreshWithCoverage:NO];
	else if (type == 0x324 || type == 0x326) { _coverageNotices++; [self scheduleMeasure]; }
}

- (void)handleApplicationLaunched:(NSRunningApplication *)app {
	mak4_overview_refresh(&_overview, 0);
	if (!_menubarOnly) [self repairDock:app];
	[self statusItemsChanged];
	[self scheduleFrameRefresh];
}

- (void)handleApplicationTerminated:(pid_t)pid {
	[self ownerExited:pid];
	[self statusItemsChanged];
}

- (void)observe:(NSNotificationCenter *)center name:(NSNotificationName)name
          block:(void (^)(MAK4PanelHost *, NSNotification *))block {
	__weak MAK4PanelHost *weak = self;
	id tok = [center addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) {
		MAK4PanelHost *owner = weak;
		if (!owner) return;
		@try {
			block(owner, n);
		} @catch (NSException *error) {
			fprintf(stderr, "Panel exception (observer %s): %s\n",
			    name.UTF8String ?: "unknown", error.reason.UTF8String ?: "unknown");
		}
	}];
	if (tok) [_observers addObject:@[center, tok]];
}

- (void)start {
	__weak MAK4PanelHost *weak = self;
	NSNotificationCenter *dist = NSDistributedNotificationCenter.defaultCenter;
	NSNotificationCenter *workspace = NSWorkspace.sharedWorkspace.notificationCenter;

	_backgroundPrepare = [MAK4PanelBackground prepareAsync:_configuration];
	{
		NSArray *bg = _configuration[@"background"];
		double r = 0.16, g = 0.18, b = 0.20;
		if ([bg isKindOfClass:NSArray.class] && bg.count == 3 &&
		    [bg[0] isKindOfClass:NSNumber.class] &&
		    [bg[1] isKindOfClass:NSNumber.class] &&
		    [bg[2] isKindOfClass:NSNumber.class]) {
			r = [bg[0] doubleValue];
			g = [bg[1] doubleValue];
			b = [bg[2] doubleValue];
		}
		mak4_popup_material_install(r, g, b, 0.7);
	}
	if (self.ownsSessionEndpoint) {
		_statusLaunches = mak4_status_launches_create();
		host_need(_statusLaunches != NULL, "Cannot create status-launch session");
		[self beginStatusStartup];
	}
	milestone("start");
	if (self.ownsSessionEndpoint) [self startTrayPixels];
	milestone("tray pixels");
	_running = YES;
	milestone("applets");
	if (_menubarOnly) [self watchApplets]; else [self repairDock:nil];
	milestone("Dock session");
	_statusRegistrations = mak4_status_notice_start(^{
		@try { [weak statusItemsChanged]; }
		@catch (NSException *e) { fprintf(stderr, "Panel exception (statusNotice): %s\n", e.reason.UTF8String ?: "unknown"); }
	});
	if (self.ownsSessionEndpoint && self.coordinatesStatus &&
	    !mak4_status_startup_pending(&_statusStartup))
		dispatch_async(dispatch_get_main_queue(), ^{ [weak statusItemsChanged]; });
	milestone("visibility");
	mak4_overview_start(&_overview, 0, ^(int active) {
		MAK4PanelHost *owner = weak;
		if (!owner) return;
		@try {
			for (NSPanel *w in owner->_windows) {
				if (active) [[owner fallbackIn:w] cancelMenu];
				else mak4_panel_material_refresh(w.contentView);
			}
			distPost(@"org.mak4.panel.overview", active ? @"1" : @"0");
			if (!active) { owner->_spaceTopology = mak4_native_managed_displays(); owner->_appearanceSwitch = YES; }
			mak4_space_reveals_invalidate(&owner->_spaceState);
			mak4_update_invalidate(&owner->_updates);
			[owner measure];
			[owner postSourceLayouts];
		} @catch (NSException *error) {
			fprintf(stderr, "Panel exception (overview): %s\n",
			    error.reason.UTF8String ?: "unknown");
		}
	});
	_observers = [NSMutableArray new];
	[self observe:NSNotificationCenter.defaultCenter name:NSWindowDidChangeOcclusionStateNotification
	        block:^(MAK4PanelHost *o, NSNotification *n) {
		NSPanel *w = [n.object isKindOfClass:NSPanel.class] ? n.object : nil;
		if (o->_running && w && [o->_windows indexOfObjectIdenticalTo:w] != NSNotFound)
			[o updateOcclusionForWindow:w];
	}];
	if (self.coordinatesStatus) {
		[self observe:dist name:@"org.mak4.panel.status" block:^(MAK4PanelHost *o, NSNotification *n) {
			if ([n.object isKindOfClass:NSString.class]) [o statusChanged:n.object];
		}];
		[self observe:dist name:@"org.mak4.panel.tray-surfaces" block:^(MAK4PanelHost *o, NSNotification *n) {
			[o remoteChanged:n.object kind:@"tray"];
		}];
	}
	[self observe:dist name:@"org.mak4.panel.menu-surfaces" block:^(MAK4PanelHost *o, NSNotification *n) {
		[o remoteChanged:n.object kind:@"menu"];
	}];
	[self observe:dist name:@"org.mak4.panel.menu" block:^(MAK4PanelHost *o, NSNotification *n) {
		if ([n.object isKindOfClass:NSString.class]) [o menuChanged:n.object];
	}];
	_revealEvents = mak4_reveal_events_start("org.mak4.panel.reveal", ^{
		MAK4PanelHost *o = weak;
		@try { if (o && o->_running) [o revealSpace:0]; }
		@catch (NSException *e) { fprintf(stderr, "Panel exception (revealEvents): %s\n", e.reason.UTF8String ?: "unknown"); }
	});
	[self observe:workspace name:NSWorkspaceDidActivateApplicationNotification
	        block:^(MAK4PanelHost *o, NSNotification *n) { (void)n; [o handleApplicationActivated]; }];
	for (NSString *name in @[NSWorkspaceDidHideApplicationNotification, NSWorkspaceDidUnhideApplicationNotification])
		[self observe:workspace name:name block:^(MAK4PanelHost *o, NSNotification *n) {
			(void)n; o->_frontDirty = YES; [o scheduleFrameRefresh];
		}];
	[self observe:workspace name:NSWorkspaceActiveSpaceDidChangeNotification
	        block:^(MAK4PanelHost *o, NSNotification *n) { (void)n; [o handleActiveSpaceDidChange]; }];
	[self observe:workspace name:NSWorkspaceDidLaunchApplicationNotification
	        block:^(MAK4PanelHost *o, NSNotification *n) {
		[o handleApplicationLaunched:n.userInfo[NSWorkspaceApplicationKey]];
	}];
	[self observe:workspace name:NSWorkspaceDidTerminateApplicationNotification
	        block:^(MAK4PanelHost *o, NSNotification *n) {
		[o handleApplicationTerminated:[n.userInfo[NSWorkspaceApplicationKey] processIdentifier]];
	}];
	milestone("observers");
	mak4_window_moves_destroy(_moves);
	_moves = mak4_window_moves_create(^{
		@try { [weak scheduleMeasure]; }
		@catch (NSException *e) { fprintf(stderr, "Panel exception (windowMoves): %s\n", e.reason.UTF8String ?: "unknown"); }
	});
	milestone("moves");
	[self seedFronts];
	milestone("fronts");
	[self observe:NSNotificationCenter.defaultCenter name:NSApplicationDidChangeScreenParametersNotification
	        block:^(MAK4PanelHost *o, NSNotification *n) { (void)n; [o scheduleBuildWindows]; }];
	mak4_window_events_stop(_windowEvents);
	_windowEvents = mak4_window_events_start(^(uint32_t type, uint32_t w) {
		(void)w;
		@try { [weak handleWindowEvent:type]; }
		@catch (NSException *e) { fprintf(stderr, "Panel exception (windowEvents): %s\n", e.reason.UTF8String ?: "unknown"); }
	});
	milestone("before windows");
	[self buildWindows];
	milestone("windows built");
	mak4_panel_ready();
	if (self.coordinatesStatus) distPost(@"org.mak4.panel.status-request", nil);
	distPost(@"org.mak4.panel.menu-request", nil);
}

- (void)stop {
	[_floatingDisplayLink invalidate]; _floatingDisplayLink = nil;
	if (self.ownsSessionEndpoint && !_menubarOnly && !_watchingApplets)
		fprintf(stderr, "Panel: stopped before Dock readiness; applets were not started\n");
	if (_backgroundPrepare) { dispatch_group_wait(_backgroundPrepare, DISPATCH_TIME_FOREVER); _backgroundPrepare = nil; }
	_running = _windowsDirty = _frontDirty = _statusScanPending = NO;
	_statusScanQueued = _sourceLayoutsDeferred = _inputRegionsDeferred = _topologyRetryPending = NO;
	mak4_status_startup_finish(&_statusStartup);
	[self cancelStatusStartupWatch];
	[_statusPending removeAllObjects];
	_fallbackItems = nil;
	if (!_menubarOnly) { [_badges stop]; _badges = nil; }
	[_statusRebinds removeAllObjects];
	_keyboardActive = NO;
	_trayPixelPort = MACH_PORT_NULL;
	[_trayPixels removeAllObjects];
	[self stopOwnedHandles];
	[self postSourceLayouts];
	[self stopEventHandles];
	_docked = NO;
	mak4_panel_bg_set_docked(NO);
	_floatingAnimation = (struct mak4_panel_motion){1, 1, 0};
	mak4_panel_bg_set_floatingness(1.0);
	_frontsSent = nil;
	mak4_update_cancel(&_updates);
	_generation++;
	distPost(@"org.mak4.panel.overview", @"0");

	for (NSArray *pair in _observers) [pair[0] removeObserver:pair[1]];
	_observers = nil;
	[_traySurfaces removeAllObjects];
	[_sourceLayouts clear];
	[_fadeSources updateSurfaces:_traySurfaces];
	_trayLayout = nil;
	[_menuSurfaces removeAllObjects];
	[self closeWindows:_windows finishMenu:YES];
	[_windows removeAllObjects];
	[_unoccludedWindows removeAllObjects];
	_coverageSpaces = _spaceCoverage = nil;
	[self publishFadeWindows];
	[_background clear];
	mak4_popup_material_remove();
}
@end

static NSDictionary *panelConfiguration(NSString *root, BOOL menubarOnly) {
	const char *env = getenv("MAK4_MENU_CONFIG");
	id parsed = (menubarOnly && (!env || !*env)) ?
	    mak4_surface_read([root stringByAppendingPathComponent:@"config/menubar.json"], 0) :
	    mak4_surface_configuration(root, 0);
	host_need([parsed isKindOfClass:NSDictionary.class],
	    menubarOnly ? "config/menubar.json is missing or invalid" : "config/panel.json is missing or invalid");
	const char *error = mak4_surface_validate(parsed);
	host_need(!error, error);
	return parsed;
}

static CFDataRef hostStatusReply(CFMessagePortRef local, SInt32 message, CFDataRef request, void *context) {
	MAK4PanelHost *host = (__bridge MAK4PanelHost *)context;
	NSString *arg = request ? [[NSString alloc] initWithData:(__bridge NSData *)request encoding:NSUTF8StringEncoding] : nil;
	NSString *text = nil;
	(void)local;
	@try {
		if (message == 1) text = [host status];
		else if (message == 8) return host.menubarOnly ? NULL : mak4_minimize_targets_query((__bridge void *)host, request);
		else if (message == 6 && arg) [host menuChanged:arg];
		else if (message == 4 && arg) {
			NSDictionary *decoded = mak4_remote_decode(arg);
			if ([decoded isKindOfClass:NSDictionary.class]) [host remoteChanged:decoded[@"message"] kind:decoded[@"kind"]];
		} else if (message == 2 && arg) text = [host snapshot:arg];
	} @catch (NSException *error) {
		fprintf(stderr, "Panel exception (hostStatusReply %d): %s\n",
		    (int)message, error.reason.UTF8String ?: "unknown");
		return NULL;
	}
	if (!text) return NULL;
	NSData *data = [text dataUsingEncoding:NSUTF8StringEncoding];
	return CFDataCreate(NULL, (const UInt8 *)data.bytes, (CFIndex)data.length);
}

int panelHostStatus(int message, NSString *argument) {
	CFMessagePortRef remote = CFMessagePortCreateRemote(NULL, hostPortName);
	if (!remote) {
		fputs("ERROR: panel host endpoint unavailable; restart with mak4 panel on.\n", stderr);
		return 1;
	}
	NSData *payload = [argument dataUsingEncoding:NSUTF8StringEncoding];
	CFDataRef reply = NULL;
	SInt32 result = CFMessagePortSendRequest(remote, message, (__bridge CFDataRef)payload,
	    1, 5, kCFRunLoopDefaultMode, &reply);
	CFRelease(remote);
	if (result != kCFMessagePortSuccess || !reply) {
		if (reply) CFRelease(reply);
		fputs("ERROR: panel host is not responding.\n", stderr);
		return 1;
	}
	fwrite(CFDataGetBytePtr(reply), 1, (size_t)CFDataGetLength(reply), stdout);
	CFRelease(reply);
	return 0;
}

static int runHost(NSString *root, double duration, int thickness, BOOL menubarOnly) {
	hostStarted = NSProcessInfo.processInfo.systemUptime;
	[NSApplication sharedApplication];
	[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
	NSDictionary *configuration = panelConfiguration(root, menubarOnly);
	if (thickness) {
		NSMutableDictionary *override = [configuration mutableCopy];
		override[@"thickness"] = @(thickness);
		configuration = override;
	}
	host_need(NSScreen.screens.count > 0, "No display available");
	struct mak4_panel_config config = mak4_surface_config(configuration);
	host_need(config.location == MAK4_PANEL_LOCATION_TOP && config.length == MAK4_PANEL_FILL,
	    "The replacement panel uses the full-width top edge");
	MAK4PanelHost *host = [[MAK4PanelHost alloc] initWithRoot:root configuration:configuration menubarOnly:menubarOnly];
	CFMessagePortContext context = {0, (__bridge void *)host, NULL, NULL, NULL};
	CFMessagePortRef port = CFMessagePortCreateLocal(NULL, hostPortName, hostStatusReply, &context, NULL);
	host_need(port != NULL, "Another panel host already owns the session endpoint");
	host.ownsSessionEndpoint = YES;
	milestone("configured");
	CFRunLoopSourceRef source = CFMessagePortCreateRunLoopSource(NULL, port, 0);
	CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
	[host start];
	milestone("started");
	fprintf(stderr, "%s, build %s %s, %d pt body, %s desktop / attached fullscreen.\nStop with Ctrl-C (or SIGTERM).\n",
	    menubarOnly ? "KDE menu bar" : "KDE integrated panel",
	    __DATE__, __TIME__, config.thickness, config.floating ? "floating" : "attached");
	runUntilStopped(duration);
	[host stop];
	CFMessagePortInvalidate(port);
	CFRunLoopRemoveSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
	CFRelease(source); CFRelease(port);
	mak4_panel_cache_clear();
	return 0;
}

int runIntegratedPanel(NSString *root, double duration, int thickness) { return runHost(root, duration, thickness, NO); }
int runMenuBarPanel(NSString *root, double duration, int thickness) { return runHost(root, duration, thickness, YES); }
