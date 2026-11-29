#import <AppKit/AppKit.h>
#import <CoreServices/CoreServices.h>
#include <dlfcn.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include <unistd.h>

#include "app-windows.h"
#include "dock-options.h"
#include "dock-spaces.h"

static NSURL *resolveBookmark(id b) {
	if (![b isKindOfClass:NSData.class]) return nil;
	return [NSURL URLByResolvingBookmarkData:b
	    options:NSURLBookmarkResolutionWithoutUI |
		NSURLBookmarkResolutionWithoutMounting
	    relativeToURL:nil bookmarkDataIsStale:nil error:nil];
}

NSArray<NSURL *> *mak4_dock_recent_documents_at(NSString *directory,
    NSString *bundle, NSUInteger limit) {
	NSData *data;
	NSSet *classes;
	NSDictionary *root;
	NSMutableArray<NSURL *> *urls;

	if (!directory.length || !bundle.length) return @[];
	data = [NSData dataWithContentsOfFile:
	    [NSString stringWithFormat:@"%@/%@.sfl4", directory,
	        bundle.lowercaseString]] ?:
	    [NSData dataWithContentsOfFile:
	        [NSString stringWithFormat:@"%@/%@.sfl3", directory,
	            bundle.lowercaseString]];
	if (!data) return @[];
	classes = [NSSet setWithObjects:NSDictionary.class, NSArray.class,
	    NSString.class, NSData.class, NSNumber.class, NSUUID.class, nil];
	root = [NSKeyedUnarchiver unarchivedObjectOfClasses:classes
	    fromData:data error:nil];
	if (![root isKindOfClass:NSDictionary.class] ||
	    ![root[@"items"] isKindOfClass:NSArray.class])
		return @[];
	urls = [NSMutableArray new];
	for (NSDictionary *item in root[@"items"]) {
		NSURL *url;
		if (urls.count >= limit) break;
		if (![item isKindOfClass:NSDictionary.class] ||
		    [item[@"visibility"] intValue])
			continue;
		url = resolveBookmark(item[@"Bookmark"]);
		if (url.isFileURL &&
		    [NSFileManager.defaultManager fileExistsAtPath:url.path])
			[urls addObject:url];
	}
	return urls;
}

NSArray<NSURL *> *mak4_dock_recent_documents(NSString *bundle,
    NSUInteger limit) {
	NSString *dir = [NSString stringWithFormat:
	    @"%@/Library/Application Support/com.apple.sharedfilelist/"
	    @"com.apple.LSSharedFileList.ApplicationRecentDocuments",
	    NSHomeDirectory()];
	return mak4_dock_recent_documents_at(dir, bundle, limit);
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

static LSSharedFileListItemRef login_item(LSSharedFileListRef list, NSURL *app,
    NSArray **keep) {
	UInt32 seed = 0;
	NSArray *items = CFBridgingRelease(
	    LSSharedFileListCopySnapshot(list, &seed));
	*keep = items;
	for (id item in items) {
		CFURLRef url = LSSharedFileListItemCopyResolvedURL(
		    (__bridge LSSharedFileListItemRef)item,
		    kLSSharedFileListNoUserInteraction |
		        kLSSharedFileListDoNotMountVolumes,
		    NULL);
		BOOL same = url &&
		    [[(__bridge NSURL *)url URLByStandardizingPath]
		        isEqual:[app URLByStandardizingPath]];
		if (url) CFRelease(url);
		if (same) return (__bridge LSSharedFileListItemRef)item;
	}
	return NULL;
}

int mak4_dock_opens_at_login(NSURL *app) {
	LSSharedFileListRef list = LSSharedFileListCreate(NULL,
	    kLSSharedFileListSessionLoginItems, NULL);
	NSArray *keep = nil;
	int found;

	if (!list) return 0;
	found = app && login_item(list, app, &keep) != NULL;
	CFRelease(list);
	return found;
}

void mak4_dock_set_opens_at_login(NSURL *app, int on) {
	LSSharedFileListRef list = app ?
	    LSSharedFileListCreate(NULL, kLSSharedFileListSessionLoginItems,
	        NULL) :
	    NULL;
	NSArray *keep = nil;
	LSSharedFileListItemRef existing, added;

	if (!list) return;
	existing = login_item(list, app, &keep);
	if (on && !existing) {
		if ((added = LSSharedFileListInsertItemURL(list,
		         kLSSharedFileListItemLast, NULL, NULL,
		         (__bridge CFURLRef)app, NULL, NULL)))
			CFRelease(added);
	} else if (!on && existing) {
		LSSharedFileListItemRemove(list, existing);
	}
	CFRelease(list);
}

#pragma clang diagnostic pop

NSString *mak4_dock_current_space(void) {
	NSArray *displays = CFBridgingRelease(mak4_dock_copy_display_spaces());
	NSScreen *main = NSScreen.mainScreen;
	NSString *wanted = nil;

	if (!displays) return nil;
	if (main) {
		CFUUIDRef uuid = CGDisplayCreateUUIDFromDisplayID(
		    [main.deviceDescription[@"NSScreenNumber"]
		        unsignedIntValue]);
		if (uuid) {
			wanted = CFBridgingRelease(
			    CFUUIDCreateString(NULL, uuid));
			CFRelease(uuid);
		}
	}
	for (NSDictionary *d in displays) {
		id uuid;
		if (![d isKindOfClass:NSDictionary.class]) continue;
		if (wanted && displays.count > 1 &&
		    ![d[@"Display Identifier"] isEqual:wanted] &&
		    ![d[@"Display Identifier"] isEqual:@"Main"])
			continue;
		uuid = [d[@"Current Space"] isKindOfClass:NSDictionary.class] ?
		    d[@"Current Space"][@"uuid"] :
		    nil;
		if ([uuid isKindOfClass:NSString.class]) return uuid;
	}
	return nil;
}

static id readAppPref(CFStringRef app, CFStringRef key) {
	return CFBridgingRelease(CFPreferencesCopyAppValue(key, app));
}

static void postDockPrefChanged(void) {
	[NSDistributedNotificationCenter.defaultCenter
	    postNotificationName:@"com.apple.dock.prefchanged"
	                  object:nil
	                userInfo:nil
	      deliverImmediately:YES];
}

NSString *mak4_dock_space_binding(NSString *bundle) {
	id b, v;

	if (!bundle.length) return nil;
	CFPreferencesAppSynchronize(CFSTR("com.apple.spaces"));
	b = readAppPref(CFSTR("com.apple.spaces"), CFSTR("app-bindings"));
	v = [b isKindOfClass:NSDictionary.class] ?
	    b[bundle.lowercaseString] :
	    nil;
	return [v isKindOfClass:NSString.class] ? v : nil;
}

void mak4_dock_set_space_binding_for_pids(NSString *bundle, NSString *value,
    NSArray<NSNumber *> *pids) {
	id old;
	NSMutableDictionary *b;
	NSString *key;
	pid_t pid_buf[64];
	size_t count = 0;

	if (!bundle.length) return;
	key = bundle.lowercaseString;
	CFPreferencesAppSynchronize(CFSTR("com.apple.spaces"));
	old = readAppPref(CFSTR("com.apple.spaces"), CFSTR("app-bindings"));
	b = [old isKindOfClass:NSDictionary.class] ? [old mutableCopy] :
	    [NSMutableDictionary new];
	if (value.length) b[key] = value;
	else [b removeObjectForKey:key];
	CFPreferencesSetAppValue(CFSTR("app-bindings"),
	    (__bridge CFDictionaryRef)b, CFSTR("com.apple.spaces"));
	CFPreferencesAppSynchronize(CFSTR("com.apple.spaces"));
	for (NSNumber *n in pids) {
		pid_t pid = [n intValue];
		if (pid > 0 && count < 64) pid_buf[count++] = pid;
	}
	mak4_dock_spaces_push_live((__bridge CFDictionaryRef)b,
	    (__bridge CFStringRef)(value.length ? value : nil),
	    pid_buf, count);
}

void mak4_dock_set_space_binding(NSString *bundle, NSString *value) {
	NSMutableArray<NSNumber *> *pids;
	NSString *lower;

	if (!bundle.length) return;
	lower = bundle.lowercaseString;
	pids = [NSMutableArray new];
	for (NSRunningApplication *app in
	    NSWorkspace.sharedWorkspace.runningApplications) {
		if (!app.terminated && app.processIdentifier > 0 &&
		    [app.bundleIdentifier.lowercaseString isEqual:lower])
			[pids addObject:@(app.processIdentifier)];
	}
	mak4_dock_set_space_binding_for_pids(bundle, value, pids);
}

static NSString *normalizedURLKey(NSURL *url) {
	if (!url) return nil;
	return url.isFileURL ?
	    [NSURL fileURLWithPath:url.URLByStandardizingPath.path
	               isDirectory:NO].absoluteString :
	    url.absoluteString;
}

static int same_tile(NSDictionary *row, NSURL *target, NSString *bundle) {
	NSDictionary *data = [row isKindOfClass:NSDictionary.class] &&
		[row[@"tile-data"] isKindOfClass:NSDictionary.class] ?
	    row[@"tile-data"] :
	    nil;
	NSURL *resolved;
	NSString *wanted;

	if (!data) return 0;
	if (bundle.length && [data[@"bundle-identifier"] isEqual:bundle])
		return 1;
	wanted = normalizedURLKey(target);
	if (!wanted) return 0;
	resolved = resolveBookmark(data[@"book"]);
	if (!resolved && [data[@"file-data"] isKindOfClass:NSDictionary.class] &&
	    [data[@"file-data"][@"_CFURLString"] isKindOfClass:NSString.class])
		resolved = [NSURL URLWithString:data[@"file-data"][@"_CFURLString"]];
	if (!resolved && [data[@"url"] isKindOfClass:NSDictionary.class] &&
	    [data[@"url"][@"_CFURLString"] isKindOfClass:NSString.class])
		resolved = [NSURL URLWithString:data[@"url"][@"_CFURLString"]];
	return [normalizedURLKey(resolved) isEqual:wanted];
}

void mak4_dock_set_kept(NSURL *app, NSString *bundle, NSString *label,
    int keep) {
	id old;
	NSMutableArray *rows;
	NSUInteger found;

	if (!app) return;
	CFPreferencesAppSynchronize(CFSTR("com.apple.dock"));
	old = readAppPref(CFSTR("com.apple.dock"), CFSTR("persistent-apps"));
	rows = [old isKindOfClass:NSArray.class] ? [old mutableCopy] :
	    [NSMutableArray new];
	found = [rows indexOfObjectPassingTest:^BOOL(id row, NSUInteger idx,
	    BOOL *stop) {
		(void)idx;
		(void)stop;
		return same_tile(row, app, bundle) != 0;
	}];
	if (keep && found == NSNotFound) {
		NSMutableDictionary *data = [@{
		    @"file-data": @{
		        @"_CFURLString": app.absoluteString,
		        @"_CFURLStringType": @15
		    },
		    @"file-label": label ?:
		        app.URLByDeletingPathExtension.lastPathComponent,
		    @"file-type": @41,
		} mutableCopy];
		NSData *book = [app bookmarkDataWithOptions:0
		             includingResourceValuesForKeys:nil
		                              relativeToURL:nil
		                                      error:nil];
		if (bundle.length) data[@"bundle-identifier"] = bundle;
		if (book) data[@"book"] = book;
		[rows addObject:@{
		    @"GUID": @(arc4random()),
		    @"tile-data": data,
		    @"tile-type": @"file-tile"
		}];
	} else if (!keep && found != NSNotFound) {
		[rows removeObjectAtIndex:found];
	} else {
		return;
	}
	CFPreferencesSetAppValue(CFSTR("persistent-apps"),
	    (__bridge CFArrayRef)rows, CFSTR("com.apple.dock"));
	CFPreferencesAppSynchronize(CFSTR("com.apple.dock"));
	postDockPrefChanged();
}

NSArray *mak4_dock_update_other_rows(NSArray *rows, NSURL *target,
    NSString *key, NSNumber *value, int remove) {
	NSMutableArray *next;
	NSUInteger found;

	if (!target || ![rows isKindOfClass:NSArray.class]) return nil;
	next = [rows mutableCopy];
	found = [next indexOfObjectPassingTest:^BOOL(id row, NSUInteger idx,
	    BOOL *stop) {
		(void)idx;
		(void)stop;
		return same_tile(row, target, nil) != 0;
	}];
	if (found == NSNotFound) return nil;
	if (remove) {
		[next removeObjectAtIndex:found];
		return [next copy];
	}
	if (!key.length || !value) return nil;
	{
		NSMutableDictionary *rowCopy = [next[found] mutableCopy];
		NSMutableDictionary *dataCopy =
		    [rowCopy[@"tile-data"] isKindOfClass:NSDictionary.class] ?
		    [rowCopy[@"tile-data"] mutableCopy] :
		    [NSMutableDictionary new];
		dataCopy[key] = value;
		rowCopy[@"tile-data"] = dataCopy;
		next[found] = rowCopy;
	}
	return [next copy];
}

void mak4_dock_set_other_option(NSURL *target, NSString *key,
    NSNumber *value) {
	id old;
	NSArray *updated;

	if (!target || !key.length || !value) return;
	CFPreferencesAppSynchronize(CFSTR("com.apple.dock"));
	old = readAppPref(CFSTR("com.apple.dock"), CFSTR("persistent-others"));
	updated = mak4_dock_update_other_rows(old, target, key, value, 0);
	if (!updated) return;
	CFPreferencesSetAppValue(CFSTR("persistent-others"),
	    (__bridge CFArrayRef)updated, CFSTR("com.apple.dock"));
	CFPreferencesAppSynchronize(CFSTR("com.apple.dock"));
	postDockPrefChanged();
}

void mak4_dock_remove_other(NSURL *target) {
	id old;
	NSArray *updated;

	if (!target) return;
	CFPreferencesAppSynchronize(CFSTR("com.apple.dock"));
	old = readAppPref(CFSTR("com.apple.dock"), CFSTR("persistent-others"));
	updated = mak4_dock_update_other_rows(old, target, nil, nil, 1);
	if (!updated) return;
	CFPreferencesSetAppValue(CFSTR("persistent-others"),
	    (__bridge CFArrayRef)updated, CFSTR("com.apple.dock"));
	CFPreferencesAppSynchronize(CFSTR("com.apple.dock"));
	postDockPrefChanged();
}

NSArray<NSMenuItem *> *mak4_dock_plugin_items(NSURL *app) {
	static NSMutableDictionary<NSString *, id<NSDockTilePlugIn>> *plugins;
	NSBundle *bundle = app ? [NSBundle bundleWithURL:app] : nil;
	NSString *name;
	id<NSDockTilePlugIn> plugin;
	NSMenu *menu = nil;
	NSMutableArray<NSMenuItem *> *items = [NSMutableArray new];

	name = [bundle.infoDictionary[@"NSDockTilePlugIn"]
	    isKindOfClass:NSString.class] ?
	    bundle.infoDictionary[@"NSDockTilePlugIn"] :
	    nil;
	if (!name.length) return @[];
	if (!plugins) plugins = [NSMutableDictionary new];
	@try {
		if (!(plugin = plugins[app.path])) {
			NSURL *plugURL = [bundle.builtInPlugInsURL
			    URLByAppendingPathComponent:name];
			NSBundle *code = plugURL ?
			    [NSBundle bundleWithURL:plugURL] :
			    nil;
			Class type = [code load] ? code.principalClass : Nil;

			if (![type conformsToProtocol:@protocol(NSDockTilePlugIn)])
				return @[];
			plugin = [type new];
			[plugin setDockTile:NSApp.dockTile];
			plugins[app.path] = plugin;
		}
		if ([plugin respondsToSelector:@selector(dockMenu)])
			menu = [plugin dockMenu];
		for (NSMenuItem *item in menu.itemArray)
			[items addObject:[item copy]];
	} @catch (NSException *exception) {
		(void)exception;
		return @[];
	}
	return items;
}

/*
 * Direct Dock-free Show All Windows (App Expose) dispatch:
 * CoreDockSendNotification("com.apple.expose.front.awake", 0) relays through
 * com.apple.dock.server, while WindowManager.AdminXPCListener gates direct
 * WindowManager.ExposeCoordinator access on com.apple.private.windowmanager.
 * Instead we activate the target application directly and post WindowManager's
 * App Expose symbolic hotkey (33) via CGEventPost.
 */
void mak4_dock_show_all_windows(NSRunningApplication *app) {
	NSNotificationCenter *center;
	pid_t pid;
	__weak NSNotificationCenter *weakCenter;
	__block id token = nil;
	__block BOOL fired = NO;

	if (!app || app.terminated) return;
	pid = app.processIdentifier;
	if (app.active) {
		if (!mak4_app_trigger_expose_hotkey())
			mak4_app_focus_window(pid, 0);
		return;
	}
	center = NSWorkspace.sharedWorkspace.notificationCenter;
	weakCenter = center;
	token = [center addObserverForName:
	    NSWorkspaceDidActivateApplicationNotification
	    object:nil queue:NSOperationQueue.mainQueue
	    usingBlock:^(NSNotification *n) {
		NSRunningApplication *a = n.userInfo[NSWorkspaceApplicationKey];
		if (fired || a.processIdentifier != pid) return;
		fired = YES;
		if (token) [weakCenter removeObserver:token];
		token = nil;
		if (!mak4_app_trigger_expose_hotkey())
			mak4_app_focus_window(pid, 0);
	}];
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW,
	    (int64_t)(1500 * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{
		if (fired) return;
		fired = YES;
		if (token) [weakCenter removeObserver:token];
		token = nil;
	});
	if (app.hidden) [app unhide];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	[app activateWithOptions:NSApplicationActivateIgnoringOtherApps];
#pragma clang diagnostic pop
}

void mak4_dock_hide_others(NSArray<NSNumber *> *keepPids) {
	NSSet *keep = [NSSet setWithArray:keepPids ?: @[]];

	for (NSRunningApplication *app in
	    NSWorkspace.sharedWorkspace.runningApplications) {
		if (app.activationPolicy != NSApplicationActivationPolicyRegular ||
		    app.terminated || app.hidden)
			continue;
		if ([keep containsObject:@(app.processIdentifier)]) continue;
		[app hide];
	}
}

void mak4_dock_relaunch_finder(NSRunningApplication *finder) {
	NSURL *url = finder.bundleURL ?:
	    [NSURL fileURLWithPath:@"/System/Library/CoreServices/Finder.app"];
	pid_t pid;
	BOOL unresponsive;

	if (!finder || finder.terminated) {
		[NSWorkspace.sharedWorkspace openApplicationAtURL:url
		    configuration:NSWorkspaceOpenConfiguration.configuration
		    completionHandler:nil];
		return;
	}
	pid = finder.processIdentifier;
	unresponsive = mak4_app_is_unresponsive(pid) != 0;
	if (unresponsive) [finder forceTerminate];
	else [finder terminate];
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
	^{
		int i;
		for (i = 0; i < 20 && !finder.terminated; i++) {
			if (i == 10) [finder forceTerminate];
			usleep(50000);
		}
		dispatch_async(dispatch_get_main_queue(), ^{
			[NSWorkspace.sharedWorkspace openApplicationAtURL:url
			    configuration:
			        NSWorkspaceOpenConfiguration.configuration
			    completionHandler:nil];
		});
	});
}
