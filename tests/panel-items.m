/*
 * Task model (src/panel/dock-items.m): pinned Dock preferences merged with
 * running applications, event coalescing and bookmark resolution, on fixture
 * inputs.
 */
#define TEST_APPKIT
#import "../src/panel/dock-items.h"
#import "../src/panel/dock-options.h"
#include "../src/dock/app-menu.h"
#include "../src/panel/app-activate.h"
#include "check.h"
#include "helpers.h"
#include <unistd.h>

static NSDictionary *
row_typed(NSString *url, NSString *bundle, NSString *type)
{
	return @{
		@"tile-type": type,
		@"tile-data": @{
			@"file-data": @{@"_CFURLString": url},
			@"bundle-identifier": bundle,
			@"file-label": bundle
		}
	};
}

static NSDictionary *
row(NSString *url, NSString *bundle)
{
	return row_typed(url, bundle, @"file-tile");
}

static NSDictionary *
app_state(NSString *url, NSString *bundle, int pid, BOOL active, BOOL hidden)
{
	return @{
		@"url": url,
		@"bundleIdentifier": bundle,
		@"pid": @(pid),
		@"active": @(active),
		@"hidden": @(hidden)
	};
}

static NSDictionary *
app(NSString *url, NSString *bundle, int pid)
{
	return app_state(url, bundle, pid, NO, NO);
}

static NSDictionary *
find(NSArray *items, NSString *url)
{
	NSDictionary *item;

	for (item in items)
		if ([item[@"url"] isEqual:url])
			return item;
	return nil;
}

@interface MAK4DockItems (TestInputs)
- (NSArray *)snapshot;
@end

@interface FixtureItems : MAK4DockItems
@property(nonatomic, copy) NSArray *fixture;
@property(nonatomic, copy) NSString *lastKind;
@property(nonatomic, copy) NSDictionary *sourcePreferences;
@property(nonatomic, copy) NSArray *sourceApplications;
@property(nonatomic) NSUInteger preferenceReads;
@property(nonatomic, strong) NSURL *lastURL;
@property(nonatomic, strong) NSWorkspaceOpenConfiguration *lastConfiguration;
@property(nonatomic) int fakeDockRunning;
@property(nonatomic) enum mak4_app_window_state fakeWindowState;
@property(nonatomic) pid_t presentedPID;
@end

@implementation FixtureItems
- (NSArray *)snapshot
{
	return self.fixture ?: [super snapshot];
}

- (NSDictionary *)readPreferences
{
	++self.preferenceReads;
	return self.sourcePreferences ?: @{};
}

- (NSArray *)runningApplications
{
	return self.sourceApplications ?: @[];
}

- (int)nativeDockRunning
{
	return self.fakeDockRunning;
}

- (enum mak4_app_window_state)windowStateForPID:(pid_t)pid
{
	(void)pid;
	return self.fakeWindowState;
}

- (void)presentWindowForPID:(pid_t)pid
{
	__atomic_store_n(&_presentedPID, pid, __ATOMIC_RELEASE);
}

- (pid_t)loadedPresentedPID
{
	return __atomic_load_n(&_presentedPID, __ATOMIC_ACQUIRE);
}

- (void)revealURL:(NSURL *)url
{
	self.lastKind = @"reveal";
	self.lastURL = url;
	self.lastConfiguration = nil;
}

- (void)openApplication:(NSURL *)url
    configuration:(NSWorkspaceOpenConfiguration *)configuration
    completion:(void (^)(NSRunningApplication *, NSError *))completion
{
	self.lastKind = @"application";
	self.lastURL = url;
	self.lastConfiguration = configuration;
	completion(nil, nil);
}

- (void)openURL:(NSURL *)url
    configuration:(NSWorkspaceOpenConfiguration *)configuration
    completion:(void (^)(NSRunningApplication *, NSError *))completion
{
	self.lastKind = @"url";
	self.lastURL = url;
	self.lastConfiguration = configuration;
	completion(nil, nil);
}
@end

static void
pump(void)
{
	REQUIRE(test_drain_main_queue(2.0), "Task model main queue did not drain");
}

int
main(void)
{
	@autoreleasepool {
		NSDictionary *prefs = @{
			@"persistent-apps": @[
				row(@"file:///Apps/A.app/", @"test.a"),
				row(@"file:///Apps/B.app", @"test.b")
			],
			@"recent-apps": @[
				row(@"file:///Apps/A.app", @"test.a"),
				row(@"file:///Apps/C.app/", @"test.c")
			],
			@"persistent-others": @[
				row_typed(@"file:///tmp/folder", @"",
				    @"directory-tile"),
				row_typed(@"https://example.org/", @"",
				    @"url-tile"),
				row_typed(@"file:///tmp/trash", @"",
				    @"trash-tile")
			]
		};
		NSArray *running = @[
			app_state(@"file:///Apps/A.app", @"test.a", 101,
			    NO, YES),
			app_state(@"file:///Apps/A.app/", @"test.a", 102,
			    YES, NO),
			app(@"file:///Other/A.app", @"test.a", 103),
			app(@"file:///Apps/D.app", @"test.d", 104)
		];
		NSArray *items = mak4_dock_merge(prefs, running);
		NSDictionary *a = find(items, @"file:///Apps/A.app");
		NSDictionary *nativeURL, *stack, *spacers;
		NSMutableDictionary *folderData, *settings, *noRecents;
		NSArray *native, *stopped, *spaced;
		FixtureItems *model;
		__block NSUInteger changes = 0;
		NSUInteger revision;
		__block BOOL rejected = NO;
		__block BOOL opened = NO;
		NSURL *previous, *original, *moved, *again;
		NSString *temporary;
		NSFileManager *files;
		NSError *fileError = nil;
		BOOL made;
		NSData *bookmark;
		int i;

		check_that(items.count == 8,
		    "Finder, pinned/recent/transient apps and other items "
		    "retain region ordering");
		check_that([a[@"pids"] isEqual:@[@101, @102]] &&
		    [a[@"persistent"] boolValue] && [a[@"recent"] boolValue],
		    "Trailing slash and recent/pinned duplicates share one "
		    "app identity");
		check_that([a[@"active"] boolValue] &&
		    ![a[@"hidden"] boolValue],
		    "Multi-process activation and hidden state are aggregated");
		check_that([find(items, @"file:///Other/A.app")[@"pids"]
		    isEqual:@[@103]],
		    "Same bundle ID at another URL stays separate");
		check_that([items[1][@"url"] isEqual:@"file:///Apps/A.app"] &&
		    [items[2][@"url"] isEqual:@"file:///Apps/B.app"] &&
		    [items[6][@"role"] isEqual:@"directory"],
		    "Native pinned order precedes transient apps and folders");
		check_that(!find(items, @"file:///tmp/trash"),
		    "Trash is excluded");

		nativeURL = @{
			@"tile-type": @"url-tile",
			@"tile-data": @{
				@"url": @{@"_CFURLString":
				    @"https://example.org/native"},
				@"label": @"Native link"
			}
		};
		folderData = [row_typed(@"file:///tmp/stack", @"",
		    @"directory-tile") mutableCopy];
		settings = [folderData[@"tile-data"] mutableCopy];
		[settings addEntriesFromDictionary:@{
			@"showas": @1,
			@"displayas": @2,
			@"arrangement": @3,
			@"preferreditemsize": @64
		}];
		folderData[@"tile-data"] = settings;
		native = mak4_dock_merge(@{
			@"persistent-others": @[nativeURL, folderData]
		}, @[]);
		check_that([find(native, @"https://example.org/native")[
		    @"label"] isEqual:@"Native link"],
		    "URL tiles use native url/label property-list fields");
		stack = find(native, @"file:///tmp/stack");
		check_that([stack[@"showas"] isEqual:@1] &&
		    [stack[@"displayas"] isEqual:@2] &&
		    [stack[@"arrangement"] isEqual:@3] &&
		    [stack[@"preferreditemsize"] isEqual:@64],
		    "All four native folder stack settings survive the "
		    "model boundary");

		noRecents = [prefs mutableCopy];
		noRecents[@"show-recents"] = @NO;
		check_that(!find(mak4_dock_merge(noRecents, running),
		    @"file:///Apps/C.app"),
		    "Disabled recent apps do not reserve a slot");
		stopped = mak4_dock_merge(prefs, @[]);
		check_that(![find(stopped, @"file:///Apps/A.app")[@"running"]
		    boolValue] && !find(stopped, @"file:///Apps/D.app"),
		    "Termination clears running state and removes transient "
		    "apps");
		check_that([find(items, @"file:///Apps/A.app")[@"pids"]
		    isEqual:@[@101, @102]],
		    "Published snapshots stay unchanged after subsequent "
		    "merges");
		check_that([mak4_dock_merge(prefs, running) isEqual:items],
		    "Unchanged input yields an equal snapshot");

		spacers = @{
			@"persistent-apps": @[
				@{@"tile-type": @"spacer-tile", @"GUID": @11},
				@{@"tile-type": @"spacer-tile", @"GUID": @12}
			]
		};
		spaced = mak4_dock_merge(spacers, @[]);
		check_that(spaced.count == 3 &&
		    ![spaced[1][@"id"] isEqual:spaced[2][@"id"]],
		    "Native spacer identities remain distinct");
		check_that(mak4_dock_merge(@{
			@"persistent-apps": @[
				@1, NSNull.null, @{@"tile-data": @42}
			],
			@"persistent-others": NSNull.null
		}, @[]).count == 1,
		    "Malformed preference records are ignored safely");

		model = [FixtureItems new];
		model.fixture = items;
		model.changed = ^(NSArray *unused, NSUInteger rev) {
			(void)unused;
			(void)rev;
			++changes;
		};
		[model refresh];
		revision = model.revision;
		[model refresh];
		check_that(model.revision == revision && changes == 1,
		    "Unchanged refresh does not publish or increment revision");

		[model openItem:@"missing:identity"
		    completion:^(NSError *error) {
			rejected = error != nil;
		    }];
		check_that(rejected,
		    "Stale/unknown activation targets fail without opening "
		    "an app");

		[model openItem:find(items, @"file:///Apps/A.app")[@"id"]
		    completion:^(NSError *error) {
			opened = error == nil;
		    }];
		pump();
		check_that(opened && [model.lastKind isEqual:@"application"] &&
		    [model.lastURL.absoluteString
		    isEqual:@"file:///Apps/A.app"],
		    "Running app clicks use application open/reopen delivery");
		check_that(!model.lastConfiguration.createsNewApplicationInstance &&
		    !model.lastConfiguration.allowsRunningApplicationSubstitution,
		    "Activation reuses the selected installation and cannot "
		    "substitute another version");

		model.fakeDockRunning = 0;
		model.fakeWindowState = MAK4_APP_WINDOWS_OFFSCREEN;
		model.presentedPID = 0;
		opened = NO;
		[model openItem:find(items, @"file:///Apps/A.app")[@"id"]
		    completion:^(NSError *error) {
			opened = error == nil;
		    }];
		pump();
		for (i = 0; i < 50 && ![model loadedPresentedPID]; ++i)
			usleep(10000);
		check_that(opened && [model loadedPresentedPID] == 101,
		    "Dock-absent activation presents a window when the app "
		    "only has off-screen windows");

		model.fakeDockRunning = 1;
		model.presentedPID = 0;
		opened = NO;
		[model openItem:find(items, @"file:///Apps/A.app")[@"id"]
		    completion:^(NSError *error) {
			opened = error == nil;
		    }];
		pump();
		usleep(50000);
		check_that(opened && [model loadedPresentedPID] == 0,
		    "Native Dock running skips the off-screen window fallback");

		model.fakeDockRunning = 0;
		model.fakeWindowState = MAK4_APP_WINDOWS_ONSCREEN;
		model.presentedPID = 0;
		opened = NO;
		[model openItem:find(items, @"file:///Apps/A.app")[@"id"]
		    completion:^(NSError *error) {
			opened = error == nil;
		    }];
		pump();
		usleep(50000);
		check_that(opened && [model loadedPresentedPID] == 0,
		    "On-screen windows skip the off-screen window fallback");

		model.fakeWindowState = MAK4_APP_WINDOWS_NONE;
		check_that([model.lastConfiguration.environment[
		    @"ELECTRON_RUN_AS_NODE"] isEqual:@""],
		    "Application launches override an inherited Electron "
		    "worker mode");
		check_that([model.lastConfiguration.environment[@"PATH"]
		    isEqual:NSProcessInfo.processInfo.environment[@"PATH"]],
		    "Application launches preserve the user's executable "
		    "search path");

		opened = NO;
		[model openItem:@"https://example.org/"
		    completion:^(NSError *error) {
			opened = error == nil;
		    }];
		pump();
		check_that(opened && [model.lastKind isEqual:@"url"] &&
		    model.lastConfiguration.allowsRunningApplicationSubstitution,
		    "Non-application targets retain the native URL-opening "
		    "policy");

		opened = NO;
		[model performAction:MAK4DockActionReveal item:a[@"id"]
		    completion:^(NSError *error) {
			opened = error == nil;
		    }];
		check_that(opened && [model.lastKind isEqual:@"reveal"] &&
		    [model.lastURL.absoluteString isEqual:a[@"url"]] &&
		    !model.lastConfiguration,
		    "Reveal selects the exact application installation "
		    "without launching it");

		opened = NO;
		[model performAction:MAK4DockActionReveal
		    item:@"file:///tmp/folder"
		    completion:^(NSError *error) {
			opened = error == nil;
		    }];
		check_that(opened && [model.lastURL.absoluteString
		    isEqual:@"file:///tmp/folder"],
		    "Folder reveal selects the folder itself");

		previous = model.lastURL;
		rejected = NO;
		[model performAction:MAK4DockActionReveal
		    item:@"https://example.org/"
		    completion:^(NSError *error) {
			rejected = error != nil;
		    }];
		check_that(rejected && model.lastURL == previous,
		    "Non-file reveal fails without invoking Finder or a URL "
		    "handler");
		rejected = NO;
		[model performAction:MAK4DockActionReveal
		    item:@"missing:identity"
		    completion:^(NSError *error) {
			rejected = error != nil;
		    }];
		check_that(rejected && model.lastURL == previous,
		    "Removed targets cannot be revealed");
		rejected = NO;
		[model performAction:(MAK4DockAction)999 item:a[@"id"]
		    completion:^(NSError *error) {
			rejected = error != nil;
		    }];
		check_that(rejected && model.lastURL == previous,
		    "Unknown actions cannot accidentally open an application");

		[model start];
		[model start];
		model.fixture = stopped;
		for (i = 0; i < 5; ++i)
			[NSWorkspace.sharedWorkspace.notificationCenter
			    postNotificationName:
			    NSWorkspaceDidTerminateApplicationNotification
			    object:nil];
		pump();
		check_that(model.revision == revision + 1 && changes == 2,
		    "Workspace event bursts publish one updated snapshot");

		model.fixture = items;
		[NSWorkspace.sharedWorkspace.notificationCenter
		    postNotificationName:
		    NSWorkspaceDidLaunchApplicationNotification object:nil];
		[model stop];
		[model stop];
		pump();
		check_that(model.revision == revision + 1 && changes == 2,
		    "Queued notifications cannot publish after stop");
		[model start];
		check_that(model.revision == revision + 2 && changes == 3,
		    "Restart reads the current state once");
		[model stop];

		temporary = [[NSTemporaryDirectory()
		    stringByResolvingSymlinksInPath]
		    stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
		original = [NSURL fileURLWithPath:
		    [temporary stringByAppendingPathComponent:@"Original.app"]
		    isDirectory:NO];
		moved = [NSURL fileURLWithPath:
		    [temporary stringByAppendingPathComponent:@"Moved.app"]
		    isDirectory:NO];
		again = [NSURL fileURLWithPath:
		    [temporary stringByAppendingPathComponent:@"Again.app"]
		    isDirectory:NO];
		files = NSFileManager.defaultManager;
		made = [files createDirectoryAtURL:original
		    withIntermediateDirectories:YES attributes:nil
		    error:&fileError];
		bookmark = [original bookmarkDataWithOptions:0
		    includingResourceValuesForKeys:nil relativeToURL:nil
		    error:&fileError];
		check_that(made && bookmark.length && !fileError,
		    "Real filesystem bookmark fixture is available");
		if (bookmark) {
			NSDictionary *bookRow = @{
				@"tile-type": @"file-tile",
				@"tile-data": @{
					@"file-data": @{
						@"_CFURLString":
						    original.absoluteString
					},
					@"book": bookmark,
					@"bundle-identifier": @"test.moved",
					@"file-label": @"Moved app"
				}
			};
			NSDictionary *bookPreferences = @{
				@"persistent-apps": @[bookRow]
			};
			BOOL renamed = [files moveItemAtURL:original toURL:moved
			    error:&fileError];
			NSArray *bookItems = mak4_dock_merge(bookPreferences,
			    @[app(moved.absoluteString, @"test.moved", 123)]);
			NSDictionary *bookItem = find(bookItems,
			    moved.absoluteString);
			FixtureItems *bookModel;
			NSString *identity;
			BOOL movedAgain;
			NSUInteger reads, version;
			NSMutableDictionary *badData;

			check_that(renamed && bookItem &&
			    [bookItem[@"pids"] isEqual:@[@123]] &&
			    !find(bookItems, original.absoluteString),
			    "Bookmark follows a moved app and merges its "
			    "running process");
			bookModel = [FixtureItems new];
			bookModel.sourcePreferences = bookPreferences;
			[bookModel start];
			identity = find(bookModel.items,
			    moved.absoluteString)[@"id"];
			check_that(identity != nil,
			    "Persistent model resolves a bookmark before "
			    "publishing its first snapshot");
			movedAgain = [files moveItemAtURL:moved toURL:again
			    error:&fileError];
			reads = bookModel.preferenceReads;
			version = bookModel.revision;
			[NSWorkspace.sharedWorkspace.notificationCenter
			    postNotificationName:
			    NSWorkspaceDidActivateApplicationNotification
			    object:nil];
			pump();
			check_that(movedAgain &&
			    bookModel.preferenceReads == reads &&
			    bookModel.revision == version,
			    "Focus events reuse prepared preferences without "
			    "resolving bookmarks again");
			opened = NO;
			[bookModel openItem:identity
			    completion:^(NSError *error) {
				opened = error == nil;
			    }];
			pump();
			check_that(opened && [bookModel.lastURL isEqual:again],
			    "Explicit opening re-resolves a moved target "
			    "without waiting for preference changes");
			opened = NO;
			[bookModel performAction:MAK4DockActionReveal
			    item:identity
			    completion:^(NSError *error) {
				opened = error == nil;
			    }];
			check_that(opened &&
			    [bookModel.lastKind isEqual:@"reveal"] &&
			    [bookModel.lastURL isEqual:again],
			    "Explicit Finder reveal also follows the current "
			    "bookmark target");
			[NSWorkspace.sharedWorkspace.notificationCenter
			    postNotificationName:
			    NSWorkspaceDidLaunchApplicationNotification
			    object:nil];
			pump();
			check_that(find(bookModel.items,
			    again.absoluteString) != nil &&
			    bookModel.preferenceReads == reads,
			    "Launch events refresh bookmark locations without "
			    "rereading preferences");
			[bookModel stop];
			badData = [bookRow[@"tile-data"] mutableCopy];
			badData[@"book"] = [@"invalid bookmark"
			    dataUsingEncoding:NSUTF8StringEncoding];
			check_that(find(mak4_dock_merge(@{
				@"persistent-apps": @[@{
					@"tile-type": @"file-tile",
					@"tile-data": badData
				}]
			}, @[]), original.absoluteString) != nil,
			    "Invalid bookmark data falls back to the "
			    "serialized URL");
		}
		{
			NSString *recentDir = [temporary
			    stringByAppendingPathComponent:@"recent"];
			NSURL *doc4 = [NSURL fileURLWithPath:[recentDir
			    stringByAppendingPathComponent:@"doc4.txt"]];
			NSURL *doc3 = [NSURL fileURLWithPath:[recentDir
			    stringByAppendingPathComponent:@"doc3.txt"]];
			NSData *bm4, *bm3, *arch4, *arch3;
			NSString *sfl4 = [recentDir
			    stringByAppendingPathComponent:@"test.bundle.sfl4"];
			NSString *sfl3 = [recentDir
			    stringByAppendingPathComponent:@"test.bundle.sfl3"];
			NSArray<NSURL *> *found;

			check_that(mak4_app_menu_client_port_slot() != NULL,
			    "HIServices Dock client port slot resolves on "
			    "this macOS build");
			[files createDirectoryAtPath:recentDir
			    withIntermediateDirectories:YES attributes:nil
			    error:nil];
			[@"four" writeToURL:doc4 atomically:YES
			    encoding:NSUTF8StringEncoding error:nil];
			[@"three" writeToURL:doc3 atomically:YES
			    encoding:NSUTF8StringEncoding error:nil];
			bm4 = [doc4 bookmarkDataWithOptions:0
			    includingResourceValuesForKeys:nil
			    relativeToURL:nil error:nil];
			bm3 = [doc3 bookmarkDataWithOptions:0
			    includingResourceValuesForKeys:nil
			    relativeToURL:nil error:nil];
			arch4 = [NSKeyedArchiver
			    archivedDataWithRootObject:@{
				@"items": @[@{
					@"visibility": @0,
					@"Bookmark": bm4
				}]
			    } requiringSecureCoding:NO error:nil];
			arch3 = [NSKeyedArchiver
			    archivedDataWithRootObject:@{
				@"items": @[@{
					@"visibility": @0,
					@"Bookmark": bm3
				}]
			    } requiringSecureCoding:NO error:nil];
			[arch4 writeToFile:sfl4 atomically:YES];
			[arch3 writeToFile:sfl3 atomically:YES];
			found = mak4_dock_recent_documents_at(recentDir,
			    @"Test.Bundle", 10);
			check_that(found.count == 1 &&
			    [[found[0] URLByStandardizingPath]
			    isEqual:[doc4 URLByStandardizingPath]],
			    "Recent documents prefer .sfl4 over .sfl3 when "
			    "both exist");
			[files removeItemAtPath:sfl4 error:nil];
			found = mak4_dock_recent_documents_at(recentDir,
			    @"Test.Bundle", 10);
			check_that(found.count == 1 &&
			    [[found[0] URLByStandardizingPath]
			    isEqual:[doc3 URLByStandardizingPath]],
			    "Recent documents fall back to .sfl3 when .sfl4 "
			    "is absent");
			[files removeItemAtPath:recentDir error:nil];
		}
		[files removeItemAtPath:temporary error:nil];
		return check_finish("Task model");
	}
}
