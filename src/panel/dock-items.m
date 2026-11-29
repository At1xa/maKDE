#import "dock-items.h"
#import <ApplicationServices/ApplicationServices.h>
#import <CoreFoundation/CoreFoundation.h>
#include "../dock/app-menu.h"
#include "app-activate.h"
#include "app-windows.h"
#import "dock-options.h"
#include "dock-spaces.h"
#include "launch-environment.h"
#include <fcntl.h>
#include <objc/message.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

static NSString *strVal(id v) {
	return [v isKindOfClass:NSString.class] ? [v copy] : nil;
}
static NSArray *arrVal(id v) {
	return [v isKindOfClass:NSArray.class] ? v : @[];
}
static NSDictionary *dictVal(id v) {
	return [v isKindOfClass:NSDictionary.class] ? v : @{};
}
static NSString *normalizedURL(id value) {
	NSString *text = strVal(value);
	NSURL *url;
	if (!text.length) return nil;
	url = [NSURL URLWithString:text];
	if (!url.scheme.length) return nil;
	return url.isFileURL ?
	    [NSURL fileURLWithPath:url.URLByStandardizingPath.path
	               isDirectory:NO].absoluteString :
	    url.absoluteString;
}
static NSString *bookmarkTarget(id bookmark) {
	NSURL *resolved;
	if (![bookmark isKindOfClass:NSData.class]) return nil;
	resolved = [NSURL URLByResolvingBookmarkData:bookmark
	    options:NSURLBookmarkResolutionWithoutUI |
		NSURLBookmarkResolutionWithoutMounting
	    relativeToURL:nil bookmarkDataIsStale:nil error:nil];
	return normalizedURL(resolved.absoluteString);
}
static NSString *targetURL(NSDictionary *data) {
	return bookmarkTarget(data[@"book"]) ?:
	    normalizedURL(dictVal(data[@"file-data"])[@"_CFURLString"]) ?:
	    normalizedURL(dictVal(data[@"url"])[@"_CFURLString"]);
}
static NSDictionary *preparedPreferences(NSDictionary *preferences,
    NSMutableDictionary *bookmarks) {
	NSMutableDictionary *prepared = [preferences mutableCopy];
	[bookmarks removeAllObjects];
	for (NSString *region in
	    @[@"persistent-apps", @"recent-apps", @"persistent-others"]) {
		NSMutableArray *rows = [NSMutableArray new];
		for (id raw in arrVal(preferences[region])) {
			NSDictionary *row = dictVal(raw);
			NSDictionary *data = dictVal(row[@"tile-data"]);
			NSString *url;
			NSMutableDictionary *resolved, *copy;
			if (![data[@"book"] isKindOfClass:NSData.class]) {
				[rows addObject:row];
				continue;
			}
			url = targetURL(data);
			if (url) bookmarks[url] = data[@"book"];
			resolved = [data mutableCopy];
			[resolved removeObjectForKey:@"book"];
			if (url) resolved[@"file-data"] = @{@"_CFURLString": url};
			copy = [row mutableCopy];
			copy[@"tile-data"] = resolved;
			[rows addObject:copy];
		}
		prepared[region] = rows;
	}
	return prepared;
}

static NSImage *scaledMenuIcon(NSImage *source) {
	NSImage *copy;
	if (!source) return nil;
	copy = [source copy];
	copy.size = NSMakeSize(16, 16);
	return copy;
}

static void ensureMenuItemImageVisible(NSMenuItem *item) {
	SEL sel;
	if (!item || !item.image) return;
	sel = @selector(setPreferredImageVisibility:);
	if ([item respondsToSelector:sel])
		((void (*)(id, SEL, NSInteger))objc_msgSend)(item, sel, 1);
}

static void ensureMenuImagesVisible(NSMenu *menu) {
	if (!menu) return;
	for (NSMenuItem *item in menu.itemArray) {
		ensureMenuItemImageVisible(item);
		if (item.hasSubmenu) ensureMenuImagesVisible(item.submenu);
	}
}

static NSImage *iconForSystemType(OSType code) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	return [NSWorkspace.sharedWorkspace
	    iconForFileType:NSFileTypeForHFSTypeCode(code)];
#pragma clang diagnostic pop
}

static NSImage *windowMenuIcon(void) {
	static NSImage *icon;
	if (!icon) icon = scaledMenuIcon(iconForSystemType(0x6777696e));
	return icon;
}

static NSImage *minimizedDiamondImage(void) {
	return [NSImage imageWithSystemSymbolName:@"diamond.fill"
	                 accessibilityDescription:@"Minimized"];
}

static NSImage *editedBulletImage(void) {
	NSImage *dot = [NSImage imageWithSystemSymbolName:@"circle.fill"
	                         accessibilityDescription:@"Edited"];
	if (!dot) return nil;
	if (@available(macOS 12.0, *)) {
		NSImageSymbolConfiguration *cfg =
		    [NSImageSymbolConfiguration
		        configurationWithPointSize:6.0
		                            weight:NSFontWeightBold];
		return [dot imageWithSymbolConfiguration:cfg] ?: dot;
	}
	return dot;
}

static NSMenuItem *menuSectionHeader(NSString *title) {
	NSMenuItem *item;
	if ([NSMenuItem respondsToSelector:@selector(sectionHeaderWithTitle:)])
		return [NSMenuItem sectionHeaderWithTitle:title ?: @""];
	item = [[NSMenuItem alloc] initWithTitle:title ?: @""
	                                  action:nil
	                           keyEquivalent:@""];
	item.enabled = NO;
	return item;
}

static uint32_t carbonModifierFlags(NSEventModifierFlags flags) {
	uint32_t carbon = 0;
	if (flags & NSEventModifierFlagCommand) carbon |= 0x100u;
	if (flags & NSEventModifierFlagShift) carbon |= 0x200u;
	if (flags & NSEventModifierFlagOption) carbon |= 0x800u;
	if (flags & NSEventModifierFlagControl) carbon |= 0x1000u;
	return carbon;
}

static BOOL arrayHasWindowCommand(NSArray *items) {
	for (NSDictionary *entry in items) {
		if (![entry isKindOfClass:NSDictionary.class]) continue;
		if ([entry[@"command"] isKindOfClass:NSNumber.class] &&
		    [entry[@"command"] unsignedIntValue] == 1)
			return YES;
	}
	return NO;
}

NSArray<NSDictionary *> *mak4_dock_merge(NSDictionary *preferences,
    NSArray<NSDictionary *> *applications) {
	NSMutableArray<NSMutableDictionary *> *items = [NSMutableArray new];
	NSMutableDictionary<NSString *, NSMutableDictionary *> *byURL =
	    [NSMutableDictionary new];
	NSMutableDictionary *(^insert)(NSString *, NSString *, NSString *,
	    NSString *, BOOL, BOOL, NSString *) = ^(NSString *url,
	    NSString *role, NSString *label, NSString *bundle, BOOL persistent,
	    BOOL recent, NSString *fallback) {
		NSMutableDictionary *item = url ? byURL[url] : nil;
		if (!item) {
			item = [@{
			    @"id": url ?: fallback,
			    @"role": role,
			    @"label": label ?: @"",
			    @"pids": @[],
			    @"running": @NO,
			    @"active": @NO,
			    @"hidden": @NO,
			    @"persistent": @NO,
			    @"recent": @NO
			} mutableCopy];
			if (url) {
				item[@"url"] = url;
				byURL[url] = item;
			}
			if (bundle.length) item[@"bundleIdentifier"] = bundle;
			[items addObject:item];
		}
		if (persistent) item[@"persistent"] = @YES;
		if (recent) item[@"recent"] = @YES;
		return item;
	};
	insert(normalizedURL(@"file:///System/Library/CoreServices/Finder.app/"),
	    @"application", @"Finder", @"com.apple.finder", true, false,
	    @"finder");
	for (NSString *region in @[@"persistent-apps", @"recent-apps"]) {
		NSUInteger index = 0;
		if ([region isEqual:@"recent-apps"] &&
		    [preferences[@"show-recents"] isKindOfClass:NSNumber.class] &&
		    ![preferences[@"show-recents"] boolValue])
			continue;
		for (id raw in arrVal(preferences[region])) {
			NSDictionary *row = dictVal(raw);
			NSDictionary *data = dictVal(row[@"tile-data"]);
			NSString *type = strVal(row[@"tile-type"]);
			if (![type isEqual:@"trash-tile"]) {
				NSString *url = targetURL(data);
				NSString *bundle =
				    strVal(data[@"bundle-identifier"]);
				if ([type isEqual:@"spacer-tile"] ||
				    [type isEqual:@"small-spacer-tile"])
					insert(nil, @"spacer", @"", nil,
					    [region isEqual:@"persistent-apps"],
					    false,
					    [NSString stringWithFormat:
					        @"%@:spacer:%@", region,
					        row[@"GUID"] ?: @(index)]);
				else if (url || bundle.length)
					insert(url, @"application",
					    strVal(data[@"file-label"]), bundle,
					    [region isEqual:@"persistent-apps"],
					    [region isEqual:@"recent-apps"],
					    [@"bundle:"
					        stringByAppendingString:bundle
					            ?: @""]);
			}
			++index;
		}
	}
	for (id raw in applications) {
		NSDictionary *app = dictVal(raw);
		NSString *url = normalizedURL(app[@"url"]);
		NSString *bundle = strVal(app[@"bundleIdentifier"]);
		NSNumber *pid = app[@"pid"];
		NSMutableDictionary *item;
		NSMutableArray *pids;
		bool wasRunning;
		NSString *badge;

		if (![pid isKindOfClass:NSNumber.class] || pid.intValue <= 0 ||
		    (!url && !bundle.length))
			continue;
		item = url ? byURL[url] : nil;
		if (!url)
			for (NSMutableDictionary *cand in items)
				if ([cand[@"bundleIdentifier"] isEqual:bundle]) {
					if (item) {
						item = nil;
						break;
					}
					item = cand;
				}
		if (!item)
			item = insert(url, @"application", strVal(app[@"label"]),
			    bundle, false, false,
			    [@"bundle:" stringByAppendingString:bundle ?: @""]);
		pids = [item[@"pids"] mutableCopy];
		if (![pids containsObject:pid]) [pids addObject:pid];
		item[@"pids"] = pids;
		wasRunning = [item[@"running"] boolValue];
		item[@"running"] = @YES;
		item[@"active"] = @([item[@"active"] boolValue] ||
		    [app[@"active"] boolValue]);
		item[@"hidden"] = @((!wasRunning ||
		                        [item[@"hidden"] boolValue]) &&
		    [app[@"hidden"] boolValue]);
		badge = strVal(app[@"badge"]);
		if (badge.length && !item[@"badge"]) item[@"badge"] = badge;
	}
	{
		NSUInteger index = 0;
		for (id raw in arrVal(preferences[@"persistent-others"])) {
			NSDictionary *row = dictVal(raw);
			NSDictionary *data = dictVal(row[@"tile-data"]);
			NSString *type = strVal(row[@"tile-type"]);
			NSString *url = targetURL(data);
			if (![type isEqual:@"trash-tile"]) {
				if ([type isEqual:@"spacer-tile"] ||
				    [type isEqual:@"small-spacer-tile"])
					insert(nil, @"spacer", @"", nil, true,
					    false,
					    [NSString stringWithFormat:
					        @"other:spacer:%@",
					        row[@"GUID"] ?: @(index)]);
				else if (url) {
					NSString *role =
					    [type isEqual:@"directory-tile"] ?
					    @"directory" :
					    ([type isEqual:@"url-tile"] ?
					            @"url" :
					            @"file");
					NSMutableDictionary *item = insert(url,
					    role,
					    strVal(data[@"file-label"]) ?:
					        strVal(data[@"label"]),
					    nil, true, false, @"");
					for (NSString *key in @[
					    @"arrangement", @"displayas",
					    @"showas", @"preferreditemsize"
					])
						if ([data[key] isKindOfClass:
						        NSNumber.class])
							item[key] = data[key];
				}
			}
			++index;
		}
	}
	{
		NSMutableArray *snapshot = [NSMutableArray new];
		for (NSMutableDictionary *item in items) {
			item[@"pids"] = [item[@"pids"] copy];
			[snapshot addObject:[item copy]];
		}
		return [snapshot copy];
	}
}

NSDictionary *mak4_dock_preferences(void) {
	NSArray *keys;
	CFPreferencesSynchronize(CFSTR("com.apple.dock"),
	    kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
	keys = @[
	    @"persistent-apps", @"persistent-others", @"recent-apps",
	    @"show-recents"
	];
	return CFBridgingRelease(CFPreferencesCopyMultiple(
	           (__bridge CFArrayRef)keys, CFSTR("com.apple.dock"),
	           kCFPreferencesCurrentUser, kCFPreferencesAnyHost)) ?:
	    @{};
}

NSArray<NSDictionary *> *mak4_dock_applications(void) {
	NSMutableArray *apps = [NSMutableArray new];
	NSWorkspace *workspace = NSWorkspace.sharedWorkspace;
	pid_t active = workspace.frontmostApplication.processIdentifier;

	for (NSRunningApplication *app in workspace.runningApplications) {
		NSMutableDictionary *record;
		if (app.activationPolicy != NSApplicationActivationPolicyRegular ||
		    app.terminated)
			continue;
		record = [@{
		    @"pid": @(app.processIdentifier),
		    @"label": app.localizedName ?: @"",
		    @"active": @(app.processIdentifier == active),
		    @"hidden": @(app.hidden)
		} mutableCopy];
		if (app.bundleURL) record[@"url"] = app.bundleURL.absoluteString;
		if (app.bundleIdentifier)
			record[@"bundleIdentifier"] = app.bundleIdentifier;
		[apps addObject:record];
	}
	[apps sortUsingComparator:^NSComparisonResult(NSDictionary *a,
	    NSDictionary *b) {
		return [a[@"pid"] compare:b[@"pid"]];
	}];
	return apps;
}

@implementation MAK4DockItems {
	NSArray<NSDictionary *> *_items;
	NSMutableArray *_workspaceObservers;
	id _preferencesObserver;
	dispatch_source_t _preferencesDirectory;
	struct stat _preferencesStat;
	NSString *_preferencesPath;
	BOOL _started, _pending, _preferencesDirty, _bookmarksDirty, _manualStart;
	NSMutableDictionary *_subscribers, *_bookmarks;
	NSDictionary *_cachedPreferences, *_resolvedPreferences;
	NSUInteger _revision, _generation;
	NSDictionary<NSNumber *, NSString *> *_badges;
	struct mak4_task_model_state _modelState;
}
- (instancetype)init {
	if ((self = [super init])) {
		_items = @[];
		_subscribers = [NSMutableDictionary new];
	}
	return self;
}
- (NSArray<NSDictionary *> *)items { return _items; }
- (NSUInteger)revision { return _revision; }
- (NSDictionary *)readPreferences { return mak4_dock_preferences(); }
- (NSArray *)runningApplications { return mak4_dock_applications(); }
- (NSRunningApplication *)activeApplication {
	return NSWorkspace.sharedWorkspace.frontmostApplication;
}
- (NSDictionary<NSNumber *, NSString *> *)badges { return _badges ?: @{}; }
- (NSDictionary *)itemWithID:(NSString *)identity {
	for (NSDictionary *c in _items)
		if ([c[@"id"] isEqual:identity]) return c;
	return nil;
}
- (NSArray *)snapshot {
	NSArray *applications;
	if (_preferencesDirty || !_cachedPreferences) {
		_cachedPreferences = [self readPreferences];
		_preferencesDirty = NO;
		_bookmarksDirty = YES;
	}
	if (_bookmarksDirty || !_resolvedPreferences) {
		if (!_bookmarks) _bookmarks = [NSMutableDictionary new];
		_resolvedPreferences =
		    preparedPreferences(_cachedPreferences, _bookmarks);
		_bookmarksDirty = NO;
	}
	applications = [self runningApplications];
	if (_badges.count) {
		NSMutableArray *badged =
		    [NSMutableArray arrayWithCapacity:applications.count];
		for (NSDictionary *app in applications) {
			NSString *badge = _badges[app[@"pid"]];
			NSMutableDictionary *copy;
			if (!badge) {
				[badged addObject:app];
				continue;
			}
			copy = [app mutableCopy];
			copy[@"badge"] = badge;
			[badged addObject:copy];
		}
		applications = badged;
	}
	return mak4_dock_merge(_resolvedPreferences, applications);
}
- (void)setBadges:(NSDictionary<NSNumber *, NSString *> *)badges {
	if (!NSThread.isMainThread) {
		NSDictionary *copy = [badges copy];
		__weak MAK4DockItems *weak = self;
		fprintf(stderr, "Panel: setBadges called off main thread; dispatching\n");
		dispatch_async(dispatch_get_main_queue(), ^{ [weak setBadges:copy]; });
		return;
	}
	if ([badges isEqual:_badges]) return;
	_badges = [badges copy];
	mak4_task_model_changed(&_modelState);
	[self schedule];
}
- (void)refresh {
	_preferencesDirty = YES;
	mak4_task_model_changed(&_modelState);
	[self publish];
}
- (void)publish {
	NSArray *next = nil;
	if (!NSThread.isMainThread) {
		__weak MAK4DockItems *weak = self;
		fprintf(stderr, "Panel: publish called off main thread; dispatching\n");
		dispatch_async(dispatch_get_main_queue(), ^{ [weak publish]; });
		return;
	}
	if (!mak4_task_model_prepare(&_modelState, self, &next)) return;
	_items = next;
	++_revision;
	@try {
		if (self.changed) self.changed(_items, _revision);
		for (id token in [_subscribers.allKeys copy]) {
			void (^cb)(NSArray *, NSUInteger) = _subscribers[token];
			if (cb) cb(_items, _revision);
		}
	} @catch (NSException *error) {
		fprintf(stderr, "Panel exception (dock-items publish): %s\n",
		    error.reason.UTF8String ?: "unknown");
	}
}
- (void)schedule {
	NSUInteger generation;
	__weak MAK4DockItems *weak;
	if (!_started || _pending) return;
	_pending = YES;
	generation = _generation;
	weak = self;
	dispatch_async(dispatch_get_main_queue(), ^{
		MAK4DockItems *owner = weak;
		if (!owner || owner->_generation != generation) return;
		owner->_pending = NO;
		@try {
			if (owner->_started) [owner publish];
		} @catch (NSException *error) {
			fprintf(stderr, "Panel exception (dock-items schedule): %s\n",
			    error.reason.UTF8String ?: "unknown");
		}
	});
}
- (void)preferencesChanged {
	_preferencesDirty = YES;
	mak4_task_model_changed(&_modelState);
	[self schedule];
}
- (BOOL)preferencesFileChanged {
	struct stat current = {};
	BOOL changed;
	stat(_preferencesPath.fileSystemRepresentation, &current);
	changed = current.st_ino != _preferencesStat.st_ino ||
	    current.st_size != _preferencesStat.st_size ||
	    current.st_mtimespec.tv_sec != _preferencesStat.st_mtimespec.tv_sec ||
	    current.st_mtimespec.tv_nsec !=
	        _preferencesStat.st_mtimespec.tv_nsec ||
	    current.st_ctimespec.tv_sec != _preferencesStat.st_ctimespec.tv_sec ||
	    current.st_ctimespec.tv_nsec !=
	        _preferencesStat.st_ctimespec.tv_nsec;
	_preferencesStat = current;
	return changed;
}
- (id)subscribe:(void (^)(NSArray<NSDictionary *> *, NSUInteger))callback {
	NSString *token;
	if (!NSThread.isMainThread) {
		fprintf(stderr, "Panel: subscribe called off main thread\n");
		return nil;
	}
	[self beginObserving];
	token = NSUUID.UUID.UUIDString;
	_subscribers[token] = [callback copy];
	if (callback) callback(_items, _revision);
	return token;
}
- (void)unsubscribe:(id)token {
	if (!NSThread.isMainThread) {
		__weak MAK4DockItems *weak = self;
		fprintf(stderr, "Panel: unsubscribe called off main thread; dispatching\n");
		dispatch_async(dispatch_get_main_queue(), ^{ [weak unsubscribe:token]; });
		return;
	}
	if (token) [_subscribers removeObjectForKey:token];
	if (!_manualStart && !_subscribers.count) [self endObserving];
}
- (void)start {
	_manualStart = YES;
	[self beginObserving];
}
- (void)stop {
	_manualStart = NO;
	if (!_subscribers.count) [self endObserving];
}
- (void)beginObserving {
	__weak MAK4DockItems *weak;
	NSNotificationCenter *center;
	NSString *directory;
	int fd;

	if (!NSThread.isMainThread) {
		fprintf(stderr, "Panel: beginObserving called off main thread\n");
		return;
	}
	if (_started) return;
	_started = YES;
	++_generation;
	_workspaceObservers = [NSMutableArray new];
	weak = self;
	center = NSWorkspace.sharedWorkspace.notificationCenter;
	for (NSString *name in @[
	    NSWorkspaceDidLaunchApplicationNotification,
	    NSWorkspaceDidTerminateApplicationNotification,
	    NSWorkspaceDidActivateApplicationNotification,
	    NSWorkspaceDidDeactivateApplicationNotification,
	    NSWorkspaceDidHideApplicationNotification,
	    NSWorkspaceDidUnhideApplicationNotification
	])
		[_workspaceObservers addObject:[center addObserverForName:name
		    object:nil queue:NSOperationQueue.mainQueue
		    usingBlock:^(NSNotification *note) {
			MAK4DockItems *owner = weak;
			(void)note;
			if (!owner) return;
			@try {
				if ([name isEqual:
				        NSWorkspaceDidLaunchApplicationNotification] ||
				    [name isEqual:
				        NSWorkspaceDidTerminateApplicationNotification])
					owner->_bookmarksDirty = YES;
				mak4_task_model_notice(&owner->_modelState, name);
				[owner schedule];
			} @catch (NSException *error) {
				fprintf(stderr, "Panel exception (workspace observer): %s\n",
				    error.reason.UTF8String ?: "unknown");
			}
		}]];
	_preferencesObserver = [NSDistributedNotificationCenter.defaultCenter
	    addObserverForName:@"com.apple.dock.prefchanged"
	                object:nil
	                 queue:NSOperationQueue.mainQueue
	            usingBlock:^(NSNotification *note) {
		(void)note;
		@try {
			[weak preferencesChanged];
		} @catch (NSException *error) {
			fprintf(stderr, "Panel exception (dock pref observer): %s\n",
			    error.reason.UTF8String ?: "unknown");
		}
	}];
	directory = [NSHomeDirectory()
	    stringByAppendingPathComponent:@"Library/Preferences"];
	_preferencesPath =
	    [directory stringByAppendingPathComponent:@"com.apple.dock.plist"];
	[self preferencesFileChanged];
	fd = open(directory.fileSystemRepresentation, O_EVTONLY | O_CLOEXEC);
	if (fd >= 0) {
		_preferencesDirectory = dispatch_source_create(
		    DISPATCH_SOURCE_TYPE_VNODE, fd, DISPATCH_VNODE_WRITE,
		    dispatch_get_main_queue());
		if (_preferencesDirectory) {
			dispatch_source_set_event_handler(_preferencesDirectory, ^{
				MAK4DockItems *owner = weak;
				@try {
					if (owner && [owner preferencesFileChanged])
						[owner preferencesChanged];
				} @catch (NSException *error) {
					fprintf(stderr, "Panel exception (dock pref vnode): %s\n",
					    error.reason.UTF8String ?: "unknown");
				}
			});
			dispatch_source_set_cancel_handler(_preferencesDirectory, ^{
				close(fd);
			});
			dispatch_resume(_preferencesDirectory);
		} else {
			close(fd);
		}
	}
	[self refresh];
}
- (void)removeObservers {
	for (id token in _workspaceObservers)
		[NSWorkspace.sharedWorkspace.notificationCenter
		    removeObserver:token];
	_workspaceObservers = nil;
	if (_preferencesObserver)
		[NSDistributedNotificationCenter.defaultCenter
		    removeObserver:_preferencesObserver];
	_preferencesObserver = nil;
	if (_preferencesDirectory) {
		dispatch_source_cancel(_preferencesDirectory);
		_preferencesDirectory = nil;
	}
}
- (void)endObserving {
	if (!NSThread.isMainThread) {
		__weak MAK4DockItems *weak = self;
		fprintf(stderr, "Panel: endObserving called off main thread; dispatching\n");
		dispatch_async(dispatch_get_main_queue(), ^{ [weak endObserving]; });
		return;
	}
	_started = _pending = NO;
	++_generation;
	_cachedPreferences = _resolvedPreferences = nil;
	_bookmarks = nil;
	[self removeObservers];
}
- (void)dealloc { [self removeObservers]; }
- (void)openItem:(NSString *)identity completion:(void (^)(NSError *))done {
	[self performAction:MAK4DockActionOpen item:identity completion:done];
}

/* Overridable system & dispatch seams for direct actions and unit tests. */
- (NSArray *)appMenuEntriesForPID:(pid_t)pid {
	mach_port_t port = mak4_app_menu_port_for_pid(pid);
	CFAbsoluteTime start;
	NSArray *own;

	if (!port) return nil;
	start = CFAbsoluteTimeGetCurrent();
	own = CFBridgingRelease(mak4_app_menu_copy(port, 300));
	if (own || (CFAbsoluteTimeGetCurrent() - start) >= 0.05) return own;
	mak4_app_menu_invalidate_pid(pid);
	port = mak4_app_menu_port_for_pid(pid);
	return port ? CFBridgingRelease(mak4_app_menu_copy(port, 300)) : nil;
}
- (NSArray<NSDictionary *> *)fallbackWindowsForPID:(pid_t)pid
                                            active:(BOOL)active {
	struct mak4_app_window wins[64];
	size_t n = mak4_app_window_list(pid, active ? 1 : 0, wins, 64);
	NSMutableArray *list = [NSMutableArray arrayWithCapacity:n];
	size_t i;

	for (i = 0; i < n && i < 64; i++) {
		[list addObject:@{
		    @"wid": @(wins[i].wid),
		    @"space": @(wins[i].space_id),
		    @"minimized": @(wins[i].minimized != 0),
		    @"active": @(wins[i].active != 0),
		    @"title": [NSString stringWithUTF8String:wins[i].title] ?:
		        @""
		}];
	}
	return list;
}
- (BOOL)isPIDUnresponsive:(pid_t)pid {
	return mak4_app_is_unresponsive(pid) != 0;
}
- (NSArray<NSURL *> *)recentDocumentsForBundle:(NSString *)bundle {
	return mak4_dock_recent_documents(bundle, 10);
}
- (NSArray<NSMenuItem *> *)pluginItemsForURL:(NSURL *)app {
	return mak4_dock_plugin_items(app);
}
- (BOOL)opensAtLoginForURL:(NSURL *)app {
	return mak4_dock_opens_at_login(app) != 0;
}
- (CFArrayRef)copyManagedDisplaySpaces {
	return mak4_dock_copy_display_spaces();
}
- (NSString *)spaceBindingForBundle:(NSString *)bundle {
	return mak4_dock_space_binding(bundle);
}
- (NSEventModifierFlags)currentModifierFlags {
	return NSEvent.modifierFlags;
}
- (NSUInteger)visibleOtherApplicationCountForItem:(NSDictionary *)item {
	NSSet *own = [NSSet setWithArray:arrVal(item[@"pids"])];
	NSUInteger count = 0;

	for (NSRunningApplication *app in
	    NSWorkspace.sharedWorkspace.runningApplications) {
		if (app.activationPolicy != NSApplicationActivationPolicyRegular ||
		    app.terminated || app.hidden)
			continue;
		if (![own containsObject:@(app.processIdentifier)]) ++count;
	}
	return count;
}
- (CGDirectDisplayID)resolvedDisplayID:(CGDirectDisplayID)displayID {
	NSPoint loc;
	if (displayID) return displayID;
	loc = NSEvent.mouseLocation;
	for (NSScreen *screen in NSScreen.screens) {
		if (NSPointInRect(loc, screen.frame))
			return [screen.deviceDescription[@"NSScreenNumber"]
			    unsignedIntValue];
	}
	return [NSScreen.mainScreen.deviceDescription[@"NSScreenNumber"]
	    unsignedIntValue];
}
- (void)performAppMenuPID:(pid_t)pid
                  command:(uint32_t)cmd
                      tag:(uint64_t)tag
                modifiers:(uint32_t)mods
                  display:(int32_t)display
                    title:(NSString *)title {
	mach_port_t port = mak4_app_menu_port_for_pid(pid);
	if (port &&
	    mak4_app_menu_perform_with_display(port, cmd, tag, mods,
	        display) != 0) {
		mak4_app_menu_invalidate_pid(pid);
		port = mak4_app_menu_port_for_pid(pid);
		if (port)
			mak4_app_menu_perform_with_display(port, cmd, tag, mods,
			    display);
	}
	if (cmd == 1 && title.length)
		mak4_app_focus_window_by_title(pid, title.UTF8String);
}
- (void)focusWindowPID:(pid_t)pid wid:(uint32_t)wid {
	mak4_app_focus_window(pid, wid);
}
- (void)setOtherOption:(NSString *)key
                 value:(NSNumber *)value
                forURL:(NSURL *)url {
	mak4_dock_set_other_option(url, key, value);
}
- (void)removeOtherURL:(NSURL *)url { mak4_dock_remove_other(url); }
- (void)setSpaceBinding:(NSString *)spaceUUID
              forBundle:(NSString *)bundle
                   pids:(NSArray<NSNumber *> *)pids {
	mak4_dock_set_space_binding_for_pids(bundle, spaceUUID, pids);
}
- (void)setKept:(BOOL)keep
         forURL:(NSURL *)app
         bundle:(NSString *)bundle
          label:(NSString *)label {
	mak4_dock_set_kept(app, bundle, label, keep ? 1 : 0);
}
- (void)setOpensAtLogin:(BOOL)on forURL:(NSURL *)app {
	mak4_dock_set_opens_at_login(app, on ? 1 : 0);
}
- (void)hideOthersKeepingPIDs:(NSArray<NSNumber *> *)pids {
	mak4_dock_hide_others(pids);
}
- (void)relaunchFinderPID:(pid_t)pid {
	NSRunningApplication *proc =
	    [NSRunningApplication runningApplicationWithProcessIdentifier:pid];
	mak4_dock_relaunch_finder(proc);
}
- (void)forceQuitPID:(pid_t)pid {
	NSRunningApplication *proc =
	    [NSRunningApplication runningApplicationWithProcessIdentifier:pid];
	if (proc && ![proc forceTerminate]) kill(pid, SIGKILL);
}
- (void)showAllWindowsForApp:(NSRunningApplication *)app {
	mak4_dock_show_all_windows(app);
}

- (NSMenu *)contextMenuForItem:(NSString *)identity {
	return [self contextMenuForItem:identity displayID:0];
}

- (void)addOptionsSectionTo:(NSMenu *)options
                       item:(NSDictionary *)item
                        app:(NSURL *)app
                     bundle:(NSString *)bundle
                   isFinder:(BOOL)isFinder {
	NSString *identity = item[@"id"];
	BOOL persistent = [item[@"persistent"] boolValue];
	NSMenuItem *(^add)(NSString *, NSString *, BOOL, id) =
	    ^(NSString *title, NSString *action, BOOL on, id extra) {
		NSMenuItem *entry = [[NSMenuItem alloc]
		    initWithTitle:title
		           action:@selector(contextAction:)
		    keyEquivalent:@""];
		NSMutableDictionary *payload = [@{
		    @"id": identity,
		    @"action": action
		} mutableCopy];
		if (extra) payload[@"extra"] = extra;
		entry.target = self;
		entry.state = on ? NSControlStateValueOn : NSControlStateValueOff;
		entry.representedObject = payload;
		[options addItem:entry];
		return entry;
	};

	if (!isFinder && app) {
		if (persistent) add(@"Remove from Dock", @"remove", NO, nil);
		else add(@"Keep in Panel", @"keep", NO, nil);
		add(@"Open at Login", @"login", [self opensAtLoginForURL:app],
		    nil);
		add(@"Show in Finder", @"reveal", NO, nil);
	}
	if (bundle.length) {
		CFArrayRef spaces = [self copyManagedDisplaySpaces];
		NSString *bound = [self spaceBindingForBundle:bundle];
		struct mak4_space_choice choices[16];
		int visible = 0;
		size_t n = spaces ?
		    mak4_dock_space_menu_build(spaces,
		        (__bridge CFStringRef)bound, choices, 16, &visible) :
		    0;
		if (spaces) CFRelease(spaces);
		if (visible && n > 0) {
			size_t i;
			NSMenuItem *hdr;
			if (options.numberOfItems)
				[options addItem:NSMenuItem.separatorItem];
			hdr = [[NSMenuItem alloc] initWithTitle:@"Assign To"
			                                 action:nil
			                          keyEquivalent:@""];
			hdr.enabled = NO;
			[options addItem:hdr];
			for (i = 0; i < n && i < 16; i++) {
				NSString *t = [NSString
				    stringWithUTF8String:choices[i].title];
				NSString *suuid = [NSString
				    stringWithUTF8String:choices[i].space_uuid];
				NSMenuItem *entry = add(t ?: @"",
				    @"assign-space", choices[i].checked != 0,
				    suuid ?: @"");
				entry.indentationLevel = 1;
			}
		}
	}
}

- (NSMenu *)contextMenuForOtherItem:(NSDictionary *)item
                               role:(NSString *)role {
	NSString *identity = item[@"id"];
	NSString *label = strVal(item[@"label"]) ?: @"";
	NSMenu *menu = [[NSMenu alloc] initWithTitle:label];
	NSString *openTitle;
	NSMenuItem *(^add)(NSMenu *, NSString *, NSString *, BOOL, id) =
	    ^(NSMenu *into, NSString *title, NSString *action, BOOL on,
	        id extra) {
		NSMenuItem *entry = [[NSMenuItem alloc]
		    initWithTitle:title
		           action:@selector(contextAction:)
		    keyEquivalent:@""];
		NSMutableDictionary *payload = [@{
		    @"id": identity,
		    @"action": action
		} mutableCopy];
		if (extra) payload[@"extra"] = extra;
		entry.target = self;
		entry.state = on ? NSControlStateValueOn : NSControlStateValueOff;
		entry.representedObject = payload;
		[into addItem:entry];
		return entry;
	};
	void (^separate)(NSMenu *) = ^(NSMenu *into) {
		if (into.numberOfItems &&
		    !into.itemArray.lastObject.isSeparatorItem)
			[into addItem:NSMenuItem.separatorItem];
	};

	menu.autoenablesItems = NO;
	if ([role isEqual:@"directory"]) {
		NSInteger curSort = [item[@"arrangement"] isKindOfClass:
		        NSNumber.class] ?
		    [item[@"arrangement"] integerValue] :
		    1;
		NSInteger curDisp = [item[@"displayas"] isKindOfClass:
		        NSNumber.class] ?
		    [item[@"displayas"] integerValue] :
		    0;
		NSInteger curShow = [item[@"showas"] isKindOfClass:
		        NSNumber.class] ?
		    [item[@"showas"] integerValue] :
		    0;
		NSArray *sorts = @[
		    @[@"Name", @1], @[@"Date Added", @2],
		    @[@"Date Modified", @3], @[@"Date Created", @4],
		    @[@"Kind", @5]
		];
		NSArray *displays = @[@[@"Folder", @1], @[@"Stack", @0]];
		NSArray *views = @[
		    @[@"Fan", @1], @[@"Grid", @2], @[@"List", @3],
		    @[@"Automatic", @0]
		];
		NSMenu *options = [[NSMenu alloc] initWithTitle:@"Options"];
		options.autoenablesItems = NO;

		[menu addItem:menuSectionHeader(@"Sort by")];
		for (NSArray *pair in sorts)
			add(menu, pair[0], @"other-option",
			    [pair[1] integerValue] == curSort,
			    @{@"key": @"arrangement", @"value": pair[1]});
		separate(menu);
		[menu addItem:menuSectionHeader(@"Display as")];
		for (NSArray *pair in displays)
			add(menu, pair[0], @"other-option",
			    [pair[1] integerValue] == curDisp,
			    @{@"key": @"displayas", @"value": pair[1]});
		separate(menu);
		[menu addItem:menuSectionHeader(@"View content as")];
		for (NSArray *pair in views)
			add(menu, pair[0], @"other-option",
			    [pair[1] integerValue] == curShow,
			    @{@"key": @"showas", @"value": pair[1]});
		separate(menu);
		add(options, @"Remove from Dock", @"other-remove", NO, nil);
		add(options, @"Show in Finder", @"reveal", NO, nil);
		[menu addItemWithTitle:@"Options" action:nil keyEquivalent:@""]
		    .submenu = options;
	} else if ([role isEqual:@"file"]) {
		NSURL *url = [NSURL URLWithString:item[@"url"] ?: @""];
		NSMenu *options = [[NSMenu alloc] initWithTitle:@"Options"];
		options.autoenablesItems = NO;
		add(options, @"Remove from Dock", @"other-remove", NO, nil);
		if (url.isFileURL)
			add(options, @"Open at Login", @"login",
			    [self opensAtLoginForURL:url], nil);
		add(options, @"Show in Finder", @"reveal", NO, nil);
		[menu addItemWithTitle:@"Options" action:nil keyEquivalent:@""]
		    .submenu = options;
	} else {
		add(menu, @"Remove from Dock", @"other-remove", NO, nil);
		separate(menu);
		add(menu, @"Open", @"open", NO, nil);
		return menu;
	}
	separate(menu);
	openTitle = label.length ?
	    [NSString stringWithFormat:@"Open \u201c%@\u201d", label] :
	    @"Open";
	add(menu, openTitle, @"open", NO, nil);
	return menu;
}

- (NSMenu *)contextMenuForItem:(NSString *)identity
                     displayID:(CGDirectDisplayID)displayID {
	@try {
		return [self buildContextMenuForItem:identity displayID:displayID];
	} @catch (NSException *error) {
		fprintf(stderr, "Panel exception (contextMenuForItem): %s\n",
		    error.reason.UTF8String ?: "unknown");
		return nil;
	}
}

- (NSMenu *)buildContextMenuForItem:(NSString *)identity
                          displayID:(CGDirectDisplayID)displayID {
	NSDictionary *item = [self itemWithID:identity];
	NSString *role;
	NSMenu *menu;
	NSURL *app;
	NSString *bundle;
	BOOL running, isFinder, unresponsive = NO, hidden;
	CGDirectDisplayID targetDisplay;
	NSArray<NSURL *> *recents;
	NSMenu *options;
	NSEventModifierFlags modFlags;

	if (!item || [item[@"role"] isEqual:@"spacer"]) return nil;
	role = strVal(item[@"role"]) ?: @"application";
	if ([role isEqual:@"directory"] || [role isEqual:@"file"] ||
	    [role isEqual:@"url"])
		return [self contextMenuForOtherItem:item role:role];

	menu = [[NSMenu alloc] initWithTitle:item[@"label"] ?: @""];
	menu.autoenablesItems = NO;
	app = [NSURL URLWithString:item[@"url"] ?: @""];
	if (!app.isFileURL) app = nil;
	bundle = strVal(item[@"bundleIdentifier"]);
	running = [item[@"running"] boolValue];
	isFinder = [bundle isEqual:@"com.apple.finder"];
	hidden = [item[@"hidden"] boolValue];
	targetDisplay = [self resolvedDisplayID:displayID];

	NSMenuItem *(^add)(NSMenu *, NSString *, NSString *, BOOL, id) =
	    ^(NSMenu *into, NSString *title, NSString *action, BOOL on,
	        id extra) {
		NSMenuItem *entry = [[NSMenuItem alloc]
		    initWithTitle:title
		           action:@selector(contextAction:)
		    keyEquivalent:@""];
		NSMutableDictionary *payload = [@{
		    @"id": identity,
		    @"action": action
		} mutableCopy];
		if ([extra isKindOfClass:NSURL.class])
			payload[@"document"] = extra;
		else if (extra)
			payload[@"extra"] = extra;
		entry.target = self;
		entry.state = on ? NSControlStateValueOn : NSControlStateValueOff;
		entry.representedObject = payload;
		[into addItem:entry];
		return entry;
	};
	void (^separate)(NSMenu *) = ^(NSMenu *into) {
		if (into.numberOfItems &&
		    !into.itemArray.lastObject.isSeparatorItem)
			[into addItem:NSMenuItem.separatorItem];
	};

	if (running) {
		for (NSNumber *pid in arrVal(item[@"pids"])) {
			if ([self isPIDUnresponsive:pid.intValue]) {
				unresponsive = YES;
				break;
			}
		}
		if (unresponsive) {
			NSMenuItem *anr = [[NSMenuItem alloc]
			    initWithTitle:@"Application Not Responding"
			           action:nil
			    keyEquivalent:@""];
			anr.enabled = NO;
			[menu addItem:anr];
		} else {
			for (NSNumber *pid in arrVal(item[@"pids"])) {
				NSArray *own =
				    [self appMenuEntriesForPID:pid.intValue];
				BOOL hasWindows = arrayHasWindowCommand(own);
				if (!hasWindows) {
					NSArray<NSDictionary *> *fb = [self
					    fallbackWindowsForPID:pid.intValue
					                   active:
					                       [item[@"active"]
					                           boolValue]];
					for (NSDictionary *w in fb) {
						NSString *title =
						    strVal(w[@"title"]);
						NSMenuItem *winItem;
						if (!title.length)
							title =
							    strVal(
							        item[@"label"])
							        ?: @"Window";
						winItem = add(menu, title,
						    @"focus-window",
						    [w[@"active"] boolValue],
						    @{
						        @"pid": pid,
						        @"wid": w[@"wid"] ?: @0
						    });
						winItem.image =
						    windowMenuIcon();
						ensureMenuItemImageVisible(
						    winItem);
						if ([w[@"minimized"]
						        boolValue]) {
							winItem.state =
							    NSControlStateValueMixed;
							winItem.mixedStateImage =
							    minimizedDiamondImage();
						}
					}
					if (fb.count && own.count)
						separate(menu);
				}
				if (own.count) {
					BOOL dummy = NO;
					[self addAppItems:own
					               to:menu
					              pid:pid
					         identity:identity
					        displayID:targetDisplay
					    hasWindowsOut:&dummy];
				}
			}
		}
	} else {
		for (NSMenuItem *entry in [self pluginItemsForURL:app]) {
			ensureMenuItemImageVisible(entry);
			if (entry.hasSubmenu)
				ensureMenuImagesVisible(entry.submenu);
			[menu addItem:entry];
		}
	}

	recents = (!isFinder && bundle.length) ?
	    [self recentDocumentsForBundle:bundle] :
	    @[];
	if (recents.count) {
		separate(menu);
		for (NSURL *doc in recents) {
			NSMenuItem *entry;
			if (!doc.path.length) continue;
			entry = add(menu,
			    [NSFileManager.defaultManager
			        displayNameAtPath:doc.path],
			    @"recent", NO, doc);
			entry.image = scaledMenuIcon(
			    [NSWorkspace.sharedWorkspace iconForFile:doc.path]);
			ensureMenuItemImageVisible(entry);
		}
	}

	options = [[NSMenu alloc] initWithTitle:@"Options"];
	options.autoenablesItems = NO;
	[self addOptionsSectionTo:options
	                     item:item
	                      app:app
	                   bundle:bundle
	                 isFinder:isFinder];
	if (options.numberOfItems) {
		separate(menu);
		[menu addItemWithTitle:@"Options" action:nil keyEquivalent:@""]
		    .submenu = options;
	}

	separate(menu);
	if (running) {
		NSMenuItem *hideEntry, *hideOthers;
		BOOL hasOthers;
		add(menu, @"Show All Windows", @"windows", NO, nil);
		if (hidden) {
			add(menu, @"Show", @"show", NO, nil);
		} else {
			hasOthers =
			    [self visibleOtherApplicationCountForItem:item] > 0;
			hideEntry = add(menu, @"Hide", @"hide", NO, nil);
			hideEntry.keyEquivalentModifierMask = 0;
			hideEntry.enabled = YES;
			hideOthers = add(menu, @"Hide Others", @"hide-others",
			    NO, nil);
			hideOthers.alternate = YES;
			hideOthers.keyEquivalentModifierMask =
			    NSEventModifierFlagOption;
			hideOthers.enabled = hasOthers;
		}
		modFlags = [self currentModifierFlags];
		if (isFinder) {
			if (unresponsive ||
			    (modFlags & NSEventModifierFlagOption))
				add(menu, @"Relaunch", @"relaunch", NO, nil);
		} else if (unresponsive) {
			add(menu, @"Force Quit", @"force-quit", NO, nil);
		} else {
			NSMenuItem *quitEntry, *force;
			quitEntry = add(menu, @"Quit", @"quit", NO, nil);
			quitEntry.keyEquivalentModifierMask = 0;
			force = add(menu, @"Force Quit", @"force-quit", NO,
			    nil);
			force.alternate = YES;
			force.keyEquivalentModifierMask =
			    NSEventModifierFlagOption;
		}
	} else {
		add(menu, @"Open", @"open", NO, nil);
	}
	ensureMenuImagesVisible(menu);
	return menu;
}

- (void)addAppItems:(NSArray *)items
                 to:(NSMenu *)menu
                pid:(NSNumber *)pid
           identity:(NSString *)identity
          displayID:(CGDirectDisplayID)displayID
      hasWindowsOut:(BOOL *)hasWindowsOut {
	BOOL inDynamicGroup = NO;

	for (NSDictionary *item in items) {
		NSString *name;
		NSMenuItem *entry;
		BOOL hasSub, parentSelectable, iconEnabled;
		NSImage *icon = nil;

		if (![item isKindOfClass:NSDictionary.class]) continue;
		if ([item[@"separator"] boolValue]) {
			[menu addItem:NSMenuItem.separatorItem];
			inDynamicGroup = NO;
			continue;
		}
		name = strVal(item[@"name"]) ?: @"";
		if ([item[@"header"] boolValue]) {
			entry = menuSectionHeader(name);
			if ([item[@"indent"] isKindOfClass:NSNumber.class] &&
			    [item[@"indent"] integerValue] > 0)
				entry.indentationLevel =
				    [item[@"indent"] integerValue];
			[menu addItem:entry];
			inDynamicGroup = NO;
			continue;
		}
		if ([item[@"dynamic-break"] boolValue]) inDynamicGroup = NO;

		entry = [[NSMenuItem alloc] initWithTitle:name
		                                   action:nil
		                            keyEquivalent:@""];
		hasSub = [item[@"sub"] isKindOfClass:NSArray.class];
		parentSelectable = [item[@"parent-selectable"] boolValue];
		if (hasSub) {
			NSMenu *submenu = [[NSMenu alloc] initWithTitle:name];
			submenu.autoenablesItems = NO;
			[self addAppItems:item[@"sub"]
			               to:submenu
			              pid:pid
			         identity:identity
			        displayID:displayID
			    hasWindowsOut:hasWindowsOut];
			entry.submenu = submenu;
		}
		if ([item[@"command"] isKindOfClass:NSNumber.class] &&
		    (!hasSub || parentSelectable)) {
			uint32_t cmd = [item[@"command"] unsignedIntValue];
			if (cmd == 1 && hasWindowsOut) *hasWindowsOut = YES;
			entry.target = self;
			entry.action = @selector(appMenuAction:);
			entry.representedObject = @{
			    @"id": identity ?: @"",
			    @"pid": pid,
			    @"command": @(cmd),
			    @"tag": [item[@"tag"] isKindOfClass:NSNumber.class] ?
			        item[@"tag"] :
			        @0,
			    @"display": @(displayID),
			    @"title": name
			};
		}
		entry.enabled = !item[@"enabled"] ||
		    [item[@"enabled"] boolValue];
		if ([item[@"indent"] isKindOfClass:NSNumber.class] &&
		    [item[@"indent"] integerValue] > 0)
			entry.indentationLevel = [item[@"indent"] integerValue];

		if ([item[@"mark"] isKindOfClass:NSNumber.class]) {
			int mark = [item[@"mark"] intValue];
			if (mark == 1) {
				entry.state = NSControlStateValueMixed;
			} else if (mark == 2) {
				entry.state = NSControlStateValueOn;
			} else if (mark == 3) {
				entry.state = NSControlStateValueMixed;
				entry.mixedStateImage = minimizedDiamondImage();
			} else if (mark == 4) {
				entry.state = NSControlStateValueMixed;
				entry.mixedStateImage = editedBulletImage();
			}
		} else if ([item[@"mark"] isKindOfClass:NSString.class]) {
			NSString *m = item[@"mark"];
			if ([m isEqual:@"\u2713"])
				entry.state = NSControlStateValueOn;
			else if (m.length)
				entry.state = NSControlStateValueMixed;
		}

		iconEnabled = !item[@"icon-enabled"] ||
		    [item[@"icon-enabled"] boolValue];
		if (iconEnabled) {
			if ([item[@"icon-path"] isKindOfClass:NSString.class] &&
			    [item[@"icon-path"] length]) {
				NSString *path = item[@"icon-path"];
				icon = [[NSImage alloc]
				    initWithContentsOfFile:path];
				if (!icon &&
				    [NSFileManager.defaultManager
				        fileExistsAtPath:path])
					icon = [NSWorkspace.sharedWorkspace
					    iconForFile:path];
			} else if ([item[@"system-icon"]
			             isKindOfClass:NSNumber.class])
				icon = iconForSystemType(
				    [item[@"system-icon"] unsignedIntValue]);
			else if ([item[@"flat-icon"]
			             isKindOfClass:NSData.class])
				icon = [[NSImage alloc]
				    initWithData:item[@"flat-icon"]];
			if (icon) {
				entry.image = scaledMenuIcon(icon);
				ensureMenuItemImageVisible(entry);
			}
		}

		if ([item[@"dynamic"] isKindOfClass:NSNumber.class]) {
			uint32_t dyn = [item[@"dynamic"] unsignedIntValue];
			uint32_t mask =
			    mak4_app_menu_decode_dynamic_modifiers(dyn);
			if (mask != 0 && inDynamicGroup) {
				entry.alternate = YES;
				entry.keyEquivalent = @"";
				entry.keyEquivalentModifierMask = mask;
			} else {
				entry.keyEquivalentModifierMask = 0;
				inDynamicGroup = YES;
			}
		} else {
			inDynamicGroup = NO;
		}
		[menu addItem:entry];
	}
}

- (void)appMenuAction:(NSMenuItem *)sender {
	@try {
		NSDictionary *payload = sender.representedObject;
		NSString *identity = payload[@"id"];
		uint32_t mods;

		if (identity.length && ![self itemWithID:identity]) return;
		mods = carbonModifierFlags([self currentModifierFlags]);
		[self performAppMenuPID:[payload[@"pid"] intValue]
		                command:[payload[@"command"] unsignedIntValue]
		                    tag:[payload[@"tag"] unsignedLongLongValue]
		              modifiers:mods
		                display:[payload[@"display"] intValue]
		                  title:strVal(payload[@"title"])];
	} @catch (NSException *error) {
		fprintf(stderr, "Panel exception (appMenuAction): %s\n",
		    error.reason.UTF8String ?: "unknown");
	}
}

- (void)contextAction:(NSMenuItem *)sender {
	@try {
		[self handleContextAction:sender];
	} @catch (NSException *error) {
		fprintf(stderr, "Panel exception (contextAction): %s\n",
		    error.reason.UTF8String ?: "unknown");
	}
}

- (void)handleContextAction:(NSMenuItem *)sender {
	NSDictionary *payload = sender.representedObject;
	NSDictionary *item = [self itemWithID:payload[@"id"]];
	NSString *action, *bundle;
	NSURL *app, *targetURLObj;

	if (!item) return;
	action = payload[@"action"];
	bundle = item[@"bundleIdentifier"];
	targetURLObj = [NSURL URLWithString:bookmarkTarget(_bookmarks[item[@"id"]])
	    ?: item[@"url"] ?: @""];
	app = targetURLObj.isFileURL ? targetURLObj : nil;

	if ([action isEqual:@"focus-window"]) {
		NSDictionary *extra = dictVal(payload[@"extra"]);
		[self focusWindowPID:[extra[@"pid"] intValue]
		                 wid:[extra[@"wid"] unsignedIntValue]];
		return;
	}
	if ([action isEqual:@"recent"] && app &&
	    [payload[@"document"] isKindOfClass:NSURL.class]) {
		[NSWorkspace.sharedWorkspace openURLs:@[payload[@"document"]]
		                 withApplicationAtURL:app
		                        configuration:
		                            NSWorkspaceOpenConfiguration
		                                .configuration
		                    completionHandler:nil];
		return;
	}
	if ([action isEqual:@"keep"]) {
		[self setKept:YES
		       forURL:app
		       bundle:bundle
		        label:item[@"label"]];
		return;
	}
	if ([action isEqual:@"remove"]) {
		[self setKept:NO
		       forURL:app
		       bundle:bundle
		        label:item[@"label"]];
		return;
	}
	if ([action isEqual:@"login"]) {
		[self setOpensAtLogin:sender.state != NSControlStateValueOn
		               forURL:app];
		return;
	}
	if ([action isEqual:@"assign-space"]) {
		NSString *suuid = strVal(payload[@"extra"]);
		[self setSpaceBinding:suuid.length ? suuid : nil
		            forBundle:bundle
		                 pids:arrVal(item[@"pids"])];
		return;
	}
	if ([action isEqual:@"other-option"]) {
		NSDictionary *extra = dictVal(payload[@"extra"]);
		[self setOtherOption:strVal(extra[@"key"])
		               value:extra[@"value"]
		              forURL:targetURLObj];
		return;
	}
	if ([action isEqual:@"other-remove"]) {
		[self removeOtherURL:targetURLObj];
		return;
	}
	if ([action isEqual:@"hide-others"]) {
		[self hideOthersKeepingPIDs:arrVal(item[@"pids"])];
		return;
	}
	if ([action isEqual:@"open"] || [action isEqual:@"reveal"]) {
		[self performAction:[action isEqual:@"reveal"] ?
		        MAK4DockActionReveal :
		        MAK4DockActionOpen
		               item:item[@"id"]
		         completion:^(NSError *error) {
			if (error)
				fprintf(stderr, "Panel action: %s\n",
				    error.localizedDescription.UTF8String);
		}];
		return;
	}
	for (NSNumber *pid in arrVal(item[@"pids"])) {
		NSRunningApplication *proc = [NSRunningApplication
		    runningApplicationWithProcessIdentifier:pid.intValue];
		if ([action isEqual:@"relaunch"] &&
		    [bundle isEqual:@"com.apple.finder"]) {
			[self relaunchFinderPID:pid.intValue];
			return;
		}
		if ([action isEqual:@"force-quit"] &&
		    ![bundle isEqual:@"com.apple.finder"]) {
			[self forceQuitPID:pid.intValue];
			continue;
		}
		if (!proc || proc.terminated) continue;
		if (item[@"url"] &&
		    ![normalizedURL(proc.bundleURL.absoluteString)
		        isEqual:normalizedURL(item[@"url"])])
			continue;
		if ([action isEqual:@"windows"]) {
			[self showAllWindowsForApp:proc];
			return;
		}
		if ([action isEqual:@"hide"]) [proc hide];
		else if ([action isEqual:@"show"]) {
			[proc unhide];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
			[proc activateWithOptions:
			    NSApplicationActivateIgnoringOtherApps];
#pragma clang diagnostic pop
		} else if ([action isEqual:@"quit"] &&
		    ![proc.bundleIdentifier isEqual:@"com.apple.finder"]) {
			[proc terminate];
		}
	}
}

- (void)performAction:(MAK4DockAction)action
                 item:(NSString *)identity
           completion:(void (^)(NSError *))completion {
	NSError *(^err)(NSInteger, NSString *) =
	    ^(NSInteger code, NSString *msg) {
		return [NSError errorWithDomain:@"mak4.panel"
		                           code:code
		                       userInfo:@{
		                           NSLocalizedDescriptionKey: msg
		                       }];
	};
	NSDictionary *item;
	NSURL *url;
	NSWorkspaceOpenConfiguration *configuration;

	if (!NSThread.isMainThread) {
		void (^done)(NSError *) = [completion copy];
		NSString *idCopy = [identity copy];
		__weak MAK4DockItems *weak = self;
		fprintf(stderr, "Panel: performAction called off main thread; dispatching\n");
		dispatch_async(dispatch_get_main_queue(), ^{
			MAK4DockItems *owner = weak;
			if (owner) [owner performAction:action item:idCopy completion:done];
			else if (done) done(nil);
		});
		return;
	}
	if (action != MAK4DockActionOpen && action != MAK4DockActionReveal) {
		if (completion) completion(err(3, @"Unsupported panel action"));
		return;
	}
	item = [self itemWithID:identity];
	if (!item || [item[@"role"] isEqual:@"spacer"]) {
		if (completion) completion(err(1, @"Panel target is unavailable"));
		return;
	}
	url = [NSURL URLWithString:bookmarkTarget(_bookmarks[identity]) ?:
	    item[@"url"] ?: @""];
	if (!url) {
		if (completion) completion(err(2, @"Panel target has no resolved URL"));
		return;
	}
	if (action == MAK4DockActionReveal) {
		if (!url.isFileURL) {
			if (completion)
				completion(err(4,
				    @"Only file targets can be revealed in Finder"));
			return;
		}
		[self revealURL:url];
		if (completion) completion(nil);
		return;
	}
	configuration = NSWorkspaceOpenConfiguration.configuration;
	configuration.environment = CFBridgingRelease(mak4_launch_environment(
	    (__bridge CFDictionaryRef)NSProcessInfo.processInfo.environment));
	configuration.createsNewApplicationInstance = NO;
	if ([item[@"role"] isEqual:@"application"]) {
		pid_t fallbackPid = 0;
		__weak MAK4DockItems *weak;
		configuration.allowsRunningApplicationSubstitution = NO;
		if ([item[@"running"] boolValue] &&
		    ![item[@"hidden"] boolValue]) {
			int dockRunning = [self nativeDockRunning];
			for (NSNumber *entry in arrVal(item[@"pids"])) {
				pid_t pid = [entry intValue];
				enum mak4_app_window_state state;
				if (pid <= 0) continue;
				state = [self windowStateForPID:pid];
				if (state == MAK4_APP_WINDOWS_ONSCREEN) {
					fallbackPid = 0;
					break;
				}
				if (!fallbackPid &&
				    mak4_app_needs_window_fallback(dockRunning,
				        state))
					fallbackPid = pid;
			}
		}
		weak = self;
		[self openApplication:url
		        configuration:configuration
		           completion:^(NSRunningApplication *app,
		               NSError *error) {
			pid_t targetPid = app.processIdentifier ?: fallbackPid;
			if (!error && fallbackPid > 0 && targetPid > 0)
				dispatch_async(dispatch_get_global_queue(
				    QOS_CLASS_USER_INITIATED, 0), ^{
					[weak presentWindowForPID:targetPid];
				});
			dispatch_async(dispatch_get_main_queue(), ^{
				if (completion) completion(error);
			});
		}];
	} else {
		[self openURL:url
		    configuration:configuration
		       completion:^(NSRunningApplication *app, NSError *error) {
			(void)app;
			dispatch_async(dispatch_get_main_queue(), ^{
				if (completion) completion(error);
			});
		}];
	}
}
- (int)nativeDockRunning {
	return [NSRunningApplication
	    runningApplicationsWithBundleIdentifier:@"com.apple.dock"].count > 0;
}
- (enum mak4_app_window_state)windowStateForPID:(pid_t)pid {
	return mak4_app_window_state(pid);
}
- (void)presentWindowForPID:(pid_t)pid { mak4_app_present_window(pid); }
- (void)revealURL:(NSURL *)url {
	[NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[url]];
}
- (void)openApplication:(NSURL *)url
          configuration:(NSWorkspaceOpenConfiguration *)cfg
             completion:(void (^)(NSRunningApplication *, NSError *))done {
	[NSWorkspace.sharedWorkspace openApplicationAtURL:url
	                                    configuration:cfg
	                                completionHandler:done];
}
- (void)openURL:(NSURL *)url
    configuration:(NSWorkspaceOpenConfiguration *)cfg
       completion:(void (^)(NSRunningApplication *, NSError *))done {
	[NSWorkspace.sharedWorkspace openURL:url
	                       configuration:cfg
	                   completionHandler:done];
}
@end
