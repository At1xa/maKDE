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
	return [b isKindOfClass:NSData.class] ?
	    [NSURL URLByResolvingBookmarkData:b options:NSURLBookmarkResolutionWithoutUI | NSURLBookmarkResolutionWithoutMounting
	        relativeToURL:nil bookmarkDataIsStale:nil error:nil] : nil;
}
static id readPref(CFStringRef app, CFStringRef key) {
	CFPreferencesAppSynchronize(app);
	return CFBridgingRelease(CFPreferencesCopyAppValue(key, app));
}
static void writePref(CFStringRef app, CFStringRef key, id val, int notify) {
	CFPreferencesSetAppValue(key, (__bridge CFPropertyListRef)val, app);
	CFPreferencesAppSynchronize(app);
	if (notify) [NSDistributedNotificationCenter.defaultCenter postNotificationName:@"com.apple.dock.prefchanged" object:nil userInfo:nil deliverImmediately:YES];
}
static void openApp(NSURL *u) {
	[NSWorkspace.sharedWorkspace openApplicationAtURL:u configuration:NSWorkspaceOpenConfiguration.configuration completionHandler:nil];
}

NSArray<NSURL *> *mak4_dock_recent_documents_at(NSString *dir, NSString *bundle, NSUInteger limit) {
	NSData *data;
	NSSet *cls;
	NSDictionary *root;
	NSMutableArray<NSURL *> *urls;
	NSString *low;

	if (!dir.length || !bundle.length) return @[];
	low = bundle.lowercaseString;
	data = [NSData dataWithContentsOfFile:[NSString stringWithFormat:@"%@/%@.sfl4", dir, low]] ?:
	    [NSData dataWithContentsOfFile:[NSString stringWithFormat:@"%@/%@.sfl3", dir, low]];
	if (!data) return @[];
	cls = [NSSet setWithObjects:NSDictionary.class, NSArray.class, NSString.class, NSData.class, NSNumber.class, NSUUID.class, nil];
	root = [NSKeyedUnarchiver unarchivedObjectOfClasses:cls fromData:data error:nil];
	if (![root isKindOfClass:NSDictionary.class] || ![root[@"items"] isKindOfClass:NSArray.class]) return @[];
	urls = [NSMutableArray new];
	for (NSDictionary *it in root[@"items"]) {
		NSURL *url;
		if (urls.count >= limit) break;
		if (![it isKindOfClass:NSDictionary.class] || [it[@"visibility"] intValue]) continue;
		url = resolveBookmark(it[@"Bookmark"]);
		if (url.isFileURL && [NSFileManager.defaultManager fileExistsAtPath:url.path]) [urls addObject:url];
	}
	return urls;
}

NSArray<NSURL *> *mak4_dock_recent_documents(NSString *bundle, NSUInteger limit) {
	return mak4_dock_recent_documents_at(
	    [NSString stringWithFormat:@"%@/Library/Application Support/com.apple.sharedfilelist/com.apple.LSSharedFileList.ApplicationRecentDocuments",
	        NSHomeDirectory()], bundle, limit);
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

static LSSharedFileListItemRef login_item(LSSharedFileListRef list, NSURL *app, NSArray **keep) {
	UInt32 seed = 0;
	NSArray *items = CFBridgingRelease(LSSharedFileListCopySnapshot(list, &seed));
	*keep = items;
	for (id item in items) {
		CFURLRef url = LSSharedFileListItemCopyResolvedURL((__bridge LSSharedFileListItemRef)item,
		    kLSSharedFileListNoUserInteraction | kLSSharedFileListDoNotMountVolumes, NULL);
		BOOL same = url && [[(__bridge NSURL *)url URLByStandardizingPath] isEqual:app.URLByStandardizingPath];
		if (url) CFRelease(url);
		if (same) return (__bridge LSSharedFileListItemRef)item;
	}
	return NULL;
}

int mak4_dock_opens_at_login(NSURL *app) {
	LSSharedFileListRef list = app ? LSSharedFileListCreate(NULL, kLSSharedFileListSessionLoginItems, NULL) : NULL;
	NSArray *keep = nil;
	int found;

	if (!list) return 0;
	found = login_item(list, app, &keep) != NULL;
	CFRelease(list);
	return found;
}

void mak4_dock_set_opens_at_login(NSURL *app, int on) {
	LSSharedFileListRef list = app ? LSSharedFileListCreate(NULL, kLSSharedFileListSessionLoginItems, NULL) : NULL;
	NSArray *keep = nil;
	LSSharedFileListItemRef ex, add;

	if (!list) return;
	ex = login_item(list, app, &keep);
	if (on && !ex && (add = LSSharedFileListInsertItemURL(list, kLSSharedFileListItemLast, NULL, NULL, (__bridge CFURLRef)app, NULL, NULL)))
		CFRelease(add);
	else if (!on && ex)
		LSSharedFileListItemRemove(list, ex);
	CFRelease(list);
}

#pragma clang diagnostic pop

NSString *mak4_dock_current_space(void) {
	NSArray *ds = CFBridgingRelease(mak4_dock_copy_display_spaces());
	NSScreen *main = NSScreen.mainScreen;
	NSString *want = nil;

	if (!ds) return nil;
	if (main) {
		CFUUIDRef u = CGDisplayCreateUUIDFromDisplayID([main.deviceDescription[@"NSScreenNumber"] unsignedIntValue]);
		if (u) { want = CFBridgingRelease(CFUUIDCreateString(NULL, u)); CFRelease(u); }
	}
	for (NSDictionary *d in ds) {
		id u;
		if (![d isKindOfClass:NSDictionary.class]) continue;
		if (want && ds.count > 1 && ![d[@"Display Identifier"] isEqual:want] && ![d[@"Display Identifier"] isEqual:@"Main"]) continue;
		u = [d[@"Current Space"] isKindOfClass:NSDictionary.class] ? d[@"Current Space"][@"uuid"] : nil;
		if ([u isKindOfClass:NSString.class]) return u;
	}
	return nil;
}

NSString *mak4_dock_space_binding(NSString *bundle) {
	id b, v;

	if (!bundle.length) return nil;
	b = readPref(CFSTR("com.apple.spaces"), CFSTR("app-bindings"));
	v = [b isKindOfClass:NSDictionary.class] ? b[bundle.lowercaseString] : nil;
	return [v isKindOfClass:NSString.class] ? v : nil;
}

void mak4_dock_set_space_binding_for_pids(NSString *bundle, NSString *value, NSArray<NSNumber *> *pids) {
	id old;
	NSMutableDictionary *b;
	NSString *key;
	pid_t pbuf[64];
	size_t n = 0;

	if (!bundle.length) return;
	key = bundle.lowercaseString;
	old = readPref(CFSTR("com.apple.spaces"), CFSTR("app-bindings"));
	b = [old isKindOfClass:NSDictionary.class] ? [old mutableCopy] : [NSMutableDictionary new];
	if (value.length) b[key] = value; else [b removeObjectForKey:key];
	writePref(CFSTR("com.apple.spaces"), CFSTR("app-bindings"), b, 0);
	for (NSNumber *num in pids) { pid_t pid = [num intValue]; if (pid > 0 && n < 64) pbuf[n++] = pid; }
	mak4_dock_spaces_push_live((__bridge CFDictionaryRef)b, (__bridge CFStringRef)(value.length ? value : nil), pbuf, n);
}

void mak4_dock_set_space_binding(NSString *bundle, NSString *value) {
	NSMutableArray<NSNumber *> *pids;
	NSString *low;

	if (!bundle.length) return;
	low = bundle.lowercaseString;
	pids = [NSMutableArray new];
	for (NSRunningApplication *a in NSWorkspace.sharedWorkspace.runningApplications)
		if (!a.terminated && a.processIdentifier > 0 && [a.bundleIdentifier.lowercaseString isEqual:low])
			[pids addObject:@(a.processIdentifier)];
	mak4_dock_set_space_binding_for_pids(bundle, value, pids);
}

static NSString *normURLKey(NSURL *u) {
	return !u ? nil : u.isFileURL ? [NSURL fileURLWithPath:u.URLByStandardizingPath.path isDirectory:NO].absoluteString : u.absoluteString;
}

static int same_tile(NSDictionary *row, NSURL *target, NSString *bundle) {
	NSDictionary *d = [row isKindOfClass:NSDictionary.class] && [row[@"tile-data"] isKindOfClass:NSDictionary.class] ? row[@"tile-data"] : nil;
	NSURL *res;
	NSString *want;

	if (!d) return 0;
	if (bundle.length && [d[@"bundle-identifier"] isEqual:bundle]) return 1;
	if (!(want = normURLKey(target))) return 0;
	res = resolveBookmark(d[@"book"]);
	for (NSString *k in @[@"file-data", @"url"])
		if (!res && [d[k] isKindOfClass:NSDictionary.class] && [d[k][@"_CFURLString"] isKindOfClass:NSString.class])
			res = [NSURL URLWithString:d[k][@"_CFURLString"]];
	return [normURLKey(res) isEqual:want];
}

static NSUInteger find_tile(NSArray *rows, NSURL *target, NSString *bundle) {
	return [rows indexOfObjectPassingTest:^BOOL(id r, NSUInteger i, BOOL *s) { (void)i; (void)s; return same_tile(r, target, bundle) != 0; }];
}

void mak4_dock_set_kept(NSURL *app, NSString *bundle, NSString *label, int keep) {
	id old;
	NSMutableArray *rows;
	NSUInteger found;

	if (!app) return;
	old = readPref(CFSTR("com.apple.dock"), CFSTR("persistent-apps"));
	rows = [old isKindOfClass:NSArray.class] ? [old mutableCopy] : [NSMutableArray new];
	found = find_tile(rows, app, bundle);
	if (keep && found == NSNotFound) {
		NSMutableDictionary *d = [@{
		    @"file-data": @{@"_CFURLString": app.absoluteString, @"_CFURLStringType": @15},
		    @"file-label": label ?: app.URLByDeletingPathExtension.lastPathComponent, @"file-type": @41
		} mutableCopy];
		NSData *book = [app bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:nil];
		if (bundle.length) d[@"bundle-identifier"] = bundle;
		if (book) d[@"book"] = book;
		[rows addObject:@{@"GUID": @(arc4random()), @"tile-data": d, @"tile-type": @"file-tile"}];
	} else if (!keep && found != NSNotFound) {
		[rows removeObjectAtIndex:found];
	} else {
		return;
	}
	writePref(CFSTR("com.apple.dock"), CFSTR("persistent-apps"), rows, 1);
}

NSArray *mak4_dock_update_other_rows(NSArray *rows, NSURL *target, NSString *key, NSNumber *value, int remove) {
	NSMutableArray *next;
	NSUInteger found;
	NSMutableDictionary *rc, *dc;

	if (!target || ![rows isKindOfClass:NSArray.class]) return nil;
	next = [rows mutableCopy];
	if ((found = find_tile(next, target, nil)) == NSNotFound) return nil;
	if (remove) { [next removeObjectAtIndex:found]; return [next copy]; }
	if (!key.length || !value) return nil;
	rc = [next[found] mutableCopy];
	dc = [rc[@"tile-data"] isKindOfClass:NSDictionary.class] ? [rc[@"tile-data"] mutableCopy] : [NSMutableDictionary new];
	dc[key] = value; rc[@"tile-data"] = dc; next[found] = rc;
	return [next copy];
}

static void mutateOther(NSURL *target, NSString *key, NSNumber *val, int rem) {
	NSArray *u;

	if (!target || (!rem && (!key.length || !val))) return;
	if ((u = mak4_dock_update_other_rows(readPref(CFSTR("com.apple.dock"), CFSTR("persistent-others")), target, key, val, rem)))
		writePref(CFSTR("com.apple.dock"), CFSTR("persistent-others"), u, 1);
}
void mak4_dock_set_other_option(NSURL *target, NSString *key, NSNumber *value) { mutateOther(target, key, value, 0); }
void mak4_dock_remove_other(NSURL *target) { mutateOther(target, nil, nil, 1); }

NSArray<NSMenuItem *> *mak4_dock_plugin_items(NSURL *app) {
	static NSMutableDictionary<NSString *, id<NSDockTilePlugIn>> *plugins;
	NSBundle *bundle = app ? [NSBundle bundleWithURL:app] : nil;
	NSString *name = [bundle.infoDictionary[@"NSDockTilePlugIn"] isKindOfClass:NSString.class] ? bundle.infoDictionary[@"NSDockTilePlugIn"] : nil;
	id<NSDockTilePlugIn> plugin;
	NSMenu *menu = nil;
	NSMutableArray<NSMenuItem *> *items = [NSMutableArray new];

	if (!name.length) return @[];
	if (!plugins) plugins = [NSMutableDictionary new];
	@try {
		if (!(plugin = plugins[app.path])) {
			NSURL *u = [bundle.builtInPlugInsURL URLByAppendingPathComponent:name];
			NSBundle *c = u ? [NSBundle bundleWithURL:u] : nil;
			Class type = [c load] ? c.principalClass : Nil;

			if (![type conformsToProtocol:@protocol(NSDockTilePlugIn)]) return @[];
			plugin = [type new]; [plugin setDockTile:NSApp.dockTile]; plugins[app.path] = plugin;
		}
		if ([plugin respondsToSelector:@selector(dockMenu)]) menu = [plugin dockMenu];
		for (NSMenuItem *item in menu.itemArray) [items addObject:[item copy]];
	} @catch (NSException *ex) { (void)ex; return @[]; }
	return items;
}

void mak4_dock_show_all_windows(NSRunningApplication *app) {
	NSNotificationCenter *center;
	pid_t pid;
	__weak NSNotificationCenter *wc;
	__block id token = nil;
	__block BOOL fired = NO;
	void (^done)(BOOL);

	if (!app || app.terminated) return;
	pid = app.processIdentifier;
	if (app.active) { if (!mak4_app_trigger_expose_hotkey()) mak4_app_focus_window(pid, 0); return; }
	center = NSWorkspace.sharedWorkspace.notificationCenter;
	wc = center;
	done = ^(BOOL trigger) {
		if (fired) return;
		fired = YES;
		if (token) [wc removeObserver:token];
		token = nil;
		if (trigger && !mak4_app_trigger_expose_hotkey()) mak4_app_focus_window(pid, 0);
	};
	token = [center addObserverForName:NSWorkspaceDidActivateApplicationNotification object:nil queue:NSOperationQueue.mainQueue
	    usingBlock:^(NSNotification *n) {
		if (((NSRunningApplication *)n.userInfo[NSWorkspaceApplicationKey]).processIdentifier == pid) done(YES);
	}];
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1500 * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{ done(NO); });
	if (app.hidden) [app unhide];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	[app activateWithOptions:NSApplicationActivateIgnoringOtherApps];
#pragma clang diagnostic pop
}

void mak4_dock_hide_others(NSArray<NSNumber *> *keepPids) {
	NSSet *keep = [NSSet setWithArray:keepPids ?: @[]];

	for (NSRunningApplication *a in NSWorkspace.sharedWorkspace.runningApplications)
		if (a.activationPolicy == NSApplicationActivationPolicyRegular && !a.terminated && !a.hidden && ![keep containsObject:@(a.processIdentifier)])
			[a hide];
}

void mak4_dock_relaunch_finder(NSRunningApplication *finder) {
	NSURL *u = finder.bundleURL ?: [NSURL fileURLWithPath:@"/System/Library/CoreServices/Finder.app"];

	if (!finder || finder.terminated) { openApp(u); return; }
	if (mak4_app_is_unresponsive(finder.processIdentifier)) [finder forceTerminate]; else [finder terminate];
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		int i;
		for (i = 0; i < 20 && !finder.terminated; i++) { if (i == 10) [finder forceTerminate]; usleep(50000); }
		dispatch_async(dispatch_get_main_queue(), ^{ openApp(u); });
	});
}
