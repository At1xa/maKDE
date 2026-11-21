/*
 * The Dock's per-app options, kept in the same places the Dock keeps them:
 * recent documents (shared file list), login items, Space bindings
 * (com.apple.spaces app-bindings), and kept apps (com.apple.dock
 * persistent-apps).
 */
#import <AppKit/AppKit.h>
#import <CoreServices/CoreServices.h>
#include <dlfcn.h>

#include "dock-options.h"

NSArray<NSURL *> *
mak4_dock_recent_documents(NSString *bundle, NSUInteger limit)
{
	NSString *path;
	NSData *data;
	NSSet *classes;
	NSDictionary *root;
	NSArray *items;
	NSMutableArray<NSURL *> *urls;

	if (!bundle.length)
		return @[];
	path = [NSString stringWithFormat:
	    @"%@/Library/Application Support/com.apple.sharedfilelist/"
	    @"com.apple.LSSharedFileList.ApplicationRecentDocuments/%@.sfl3",
	    NSHomeDirectory(), bundle.lowercaseString];
	data = [NSData dataWithContentsOfFile:path];
	if (!data)
		return @[];
	classes = [NSSet setWithObjects:NSDictionary.class, NSArray.class,
	    NSString.class, NSData.class, NSNumber.class, NSUUID.class, nil];
	root = [NSKeyedUnarchiver unarchivedObjectOfClasses:classes
	    fromData:data error:nil];
	items = [root isKindOfClass:NSDictionary.class] &&
	    [root[@"items"] isKindOfClass:NSArray.class] ?
	    root[@"items"] : @[];
	urls = [NSMutableArray new];
	for (NSDictionary *item in items) {
		NSURL *url;

		if (urls.count >= limit)
			break;
		if (![item isKindOfClass:NSDictionary.class] ||
		    ![item[@"Bookmark"] isKindOfClass:NSData.class] ||
		    [item[@"visibility"] intValue])
			continue;
		url = [NSURL URLByResolvingBookmarkData:item[@"Bookmark"]
		    options:NSURLBookmarkResolutionWithoutUI |
		        NSURLBookmarkResolutionWithoutMounting
		    relativeToURL:nil bookmarkDataIsStale:nil error:nil];
		if (url.isFileURL &&
		    [NSFileManager.defaultManager fileExistsAtPath:url.path])
			[urls addObject:url];
	}
	return urls;
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

static LSSharedFileListItemRef
login_item(LSSharedFileListRef list, NSURL *app, NSArray **keep)
{
	UInt32 seed = 0;
	NSArray *items = CFBridgingRelease(
	    LSSharedFileListCopySnapshot(list, &seed));

	*keep = items;
	for (id item in items) {
		CFURLRef url = LSSharedFileListItemCopyResolvedURL(
		    (__bridge LSSharedFileListItemRef)item,
		    kLSSharedFileListNoUserInteraction |
		        kLSSharedFileListDoNotMountVolumes, NULL);
		BOOL same = url &&
		    [[(__bridge NSURL *)url URLByStandardizingPath]
		    isEqual:[app URLByStandardizingPath]];

		if (url)
			CFRelease(url);
		if (same)
			return (__bridge LSSharedFileListItemRef)item;
	}
	return NULL;
}

int
mak4_dock_opens_at_login(NSURL *app)
{
	LSSharedFileListRef list;
	NSArray *keep = nil;
	int found;

	list = LSSharedFileListCreate(NULL,
	    kLSSharedFileListSessionLoginItems, NULL);
	if (!list)
		return 0;
	found = app && login_item(list, app, &keep) != NULL;
	CFRelease(list);
	return found;
}

void
mak4_dock_set_opens_at_login(NSURL *app, int on)
{
	LSSharedFileListRef list;
	NSArray *keep = nil;
	LSSharedFileListItemRef existing, added;

	list = app ? LSSharedFileListCreate(NULL,
	    kLSSharedFileListSessionLoginItems, NULL) : NULL;
	if (!list)
		return;
	existing = login_item(list, app, &keep);
	if (on && !existing) {
		added = LSSharedFileListInsertItemURL(list,
		    kLSSharedFileListItemLast, NULL, NULL,
		    (__bridge CFURLRef)app, NULL, NULL);
		if (added)
			CFRelease(added);
	} else if (!on && existing) {
		LSSharedFileListItemRemove(list, existing);
	}
	CFRelease(list);
}

#pragma clang diagnostic pop

NSString *
mak4_dock_current_space(void)
{
	typedef int (*Connection)(void);
	typedef CFArrayRef (*Copy)(int);
	static Connection connection;
	static Copy copy;
	static int looked;
	NSArray *displays;
	NSScreen *main;
	NSString *wanted = nil;

	if (!looked) {
		connection = (Connection)dlsym(RTLD_DEFAULT,
		    "SLSMainConnectionID");
		copy = (Copy)dlsym(RTLD_DEFAULT,
		    "SLSCopyManagedDisplaySpaces");
		looked = 1;
	}
	if (!connection || !copy)
		return nil;
	displays = CFBridgingRelease(copy(connection()));
	main = NSScreen.mainScreen;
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
	for (NSDictionary *display in displays) {
		id uuid;

		if (![display isKindOfClass:NSDictionary.class])
			continue;
		if (wanted && displays.count > 1 &&
		    ![display[@"Display Identifier"] isEqual:wanted] &&
		    ![display[@"Display Identifier"] isEqual:@"Main"])
			continue;
		uuid = [display[@"Current Space"]
		    isKindOfClass:NSDictionary.class] ?
		    display[@"Current Space"][@"uuid"] : nil;
		if ([uuid isKindOfClass:NSString.class])
			return uuid;
	}
	return nil;
}

NSString *
mak4_dock_space_binding(NSString *bundle)
{
	NSDictionary *bindings;
	id value;

	if (!bundle.length)
		return nil;
	bindings = CFBridgingRelease(CFPreferencesCopyAppValue(
	    CFSTR("app-bindings"), CFSTR("com.apple.spaces")));
	value = [bindings isKindOfClass:NSDictionary.class] ?
	    bindings[bundle.lowercaseString] : nil;
	return [value isKindOfClass:NSString.class] ? value : nil;
}

void
mak4_dock_set_space_binding(NSString *bundle, NSString *value)
{
	NSDictionary *old;
	NSMutableDictionary *bindings;

	if (!bundle.length)
		return;
	old = CFBridgingRelease(CFPreferencesCopyAppValue(
	    CFSTR("app-bindings"), CFSTR("com.apple.spaces")));
	bindings = [old isKindOfClass:NSDictionary.class] ?
	    [old mutableCopy] : [NSMutableDictionary new];
	if (value)
		bindings[bundle.lowercaseString] = value;
	else
		[bindings removeObjectForKey:bundle.lowercaseString];
	CFPreferencesSetAppValue(CFSTR("app-bindings"),
	    (__bridge CFDictionaryRef)bindings, CFSTR("com.apple.spaces"));
	CFPreferencesAppSynchronize(CFSTR("com.apple.spaces"));
}

static int
same_tile(NSDictionary *row, NSURL *app, NSString *bundle)
{
	NSDictionary *data;
	id file;
	NSURL *url;

	data = [row isKindOfClass:NSDictionary.class] &&
	    [row[@"tile-data"] isKindOfClass:NSDictionary.class] ?
	    row[@"tile-data"] : nil;
	if (bundle.length && [data[@"bundle-identifier"] isEqual:bundle])
		return 1;
	file = [data[@"file-data"] isKindOfClass:NSDictionary.class] ?
	    data[@"file-data"][@"_CFURLString"] : nil;
	url = [file isKindOfClass:NSString.class] ?
	    [NSURL URLWithString:file] : nil;
	return url.isFileURL && app &&
	    [url.URLByStandardizingPath.path
	    isEqual:app.URLByStandardizingPath.path];
}

void
mak4_dock_set_kept(NSURL *app, NSString *bundle, NSString *label, int keep)
{
	NSArray *old;
	NSMutableArray *rows;
	NSUInteger found;

	if (!app)
		return;
	CFPreferencesAppSynchronize(CFSTR("com.apple.dock"));
	old = CFBridgingRelease(CFPreferencesCopyAppValue(
	    CFSTR("persistent-apps"), CFSTR("com.apple.dock")));
	rows = [old isKindOfClass:NSArray.class] ?
	    [old mutableCopy] : [NSMutableArray new];
	found = [rows indexOfObjectPassingTest:
	    ^BOOL(id row, NSUInteger index, BOOL *stop) {
		(void)index;
		(void)stop;
		return same_tile(row, app, bundle) != 0;
	}];
	if (keep && found == NSNotFound) {
		NSMutableDictionary *data = [@{
			@"file-data": @{
				@"_CFURLString": app.absoluteString,
				@"_CFURLStringType": @15,
			},
			@"file-label": label ?:
			    app.URLByDeletingPathExtension.lastPathComponent,
			@"file-type": @41,
		} mutableCopy];
		NSData *book;

		if (bundle.length)
			data[@"bundle-identifier"] = bundle;
		book = [app bookmarkDataWithOptions:0
		    includingResourceValuesForKeys:nil relativeToURL:nil
		    error:nil];
		if (book)
			data[@"book"] = book;
		[rows addObject:@{
			@"GUID": @(arc4random()),
			@"tile-data": data,
			@"tile-type": @"file-tile",
		}];
	} else if (!keep && found != NSNotFound) {
		[rows removeObjectAtIndex:found];
	} else {
		return;
	}
	CFPreferencesSetAppValue(CFSTR("persistent-apps"),
	    (__bridge CFArrayRef)rows, CFSTR("com.apple.dock"));
	CFPreferencesAppSynchronize(CFSTR("com.apple.dock"));
	[NSDistributedNotificationCenter.defaultCenter
	    postNotificationName:@"com.apple.dock.prefchanged" object:nil
	    userInfo:nil deliverImmediately:YES];
}

NSArray<NSMenuItem *> *
mak4_dock_plugin_items(NSURL *app)
{
	static NSMutableDictionary<NSString *, id<NSDockTilePlugIn>> *plugins;
	NSBundle *bundle, *code;
	NSString *name;
	id<NSDockTilePlugIn> plugin;
	NSMenu *menu;
	NSMutableArray<NSMenuItem *> *items;

	bundle = app ? [NSBundle bundleWithURL:app] : nil;
	name = [bundle.infoDictionary[@"NSDockTilePlugIn"]
	    isKindOfClass:NSString.class] ?
	    bundle.infoDictionary[@"NSDockTilePlugIn"] : nil;
	if (!name.length)
		return @[];
	if (!plugins)
		plugins = [NSMutableDictionary new];
	plugin = plugins[app.path];
	if (!plugin) {
		Class type;

		code = [NSBundle bundleWithURL:
		    [bundle.builtInPlugInsURL
		    URLByAppendingPathComponent:name]];
		type = [code load] ? code.principalClass : Nil;
		if (![type conformsToProtocol:@protocol(NSDockTilePlugIn)])
			return @[];
		plugin = [type new];
		[plugin setDockTile:NSApp.dockTile];
		plugins[app.path] = plugin;
	}
	menu = [plugin respondsToSelector:@selector(dockMenu)] ?
	    [plugin dockMenu] : nil;
	items = [NSMutableArray new];
	for (NSMenuItem *item in menu.itemArray)
		[items addObject:[item copy]];
	return items;
}

void
mak4_dock_show_all_windows(NSRunningApplication *app)
{
	typedef void (*Send)(CFStringRef, int);
	static Send send;
	NSNotificationCenter *center;
	pid_t pid;
	__block id token;

	if (!send && !(send = (Send)dlsym(RTLD_DEFAULT,
	    "CoreDockSendNotification"))) {
		NSLog(@"mak4: CoreDockSendNotification missing");
		abort();
	}
	if (!app)
		return;
	if (app.active) {
		send(CFSTR("com.apple.expose.front.awake"), 0);
		return;
	}
	pid = app.processIdentifier;
	center = NSWorkspace.sharedWorkspace.notificationCenter;
	token = [center addObserverForName:
	    NSWorkspaceDidActivateApplicationNotification object:nil
	    queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) {
		NSRunningApplication *a = n.userInfo[NSWorkspaceApplicationKey];

		if (a.processIdentifier != pid)
			return;
		[center removeObserver:token];
		send(CFSTR("com.apple.expose.front.awake"), 0);
	}];
	[app activateWithOptions:NSApplicationActivateIgnoringOtherApps];
}
