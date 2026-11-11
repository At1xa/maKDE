// Task model (src/panel/dock-items.mm): pinned Dock preferences merged with running
// applications, event coalescing and bookmark resolution, on fixture inputs.
#import "../src/panel/dock-items.h"
#include "../src/panel/app-activate.h"
#include "check.hpp"
#include <unistd.h>
static NSDictionary *row(NSString *url,NSString *bundle,NSString *type=@"file-tile"){
    return @{@"tile-type":type,@"tile-data":@{@"file-data":@{@"_CFURLString":url},@"bundle-identifier":bundle,@"file-label":bundle}};
}
static NSDictionary *app(NSString *url,NSString *bundle,int pid,bool active=false,bool hidden=false){
    return @{@"url":url,@"bundleIdentifier":bundle,@"pid":@(pid),@"active":@(active),@"hidden":@(hidden)};
}
static NSDictionary *find(NSArray *items,NSString *url){for(NSDictionary *item in items)if([item[@"url"] isEqual:url])return item;return nil;}
@interface MAK4DockItems (TestInputs)
- (NSArray *)snapshot;
@end
@interface FixtureItems : MAK4DockItems
@property(nonatomic,copy) NSArray *fixture;
@property(nonatomic,copy) NSString *lastKind;
@property(nonatomic,copy) NSDictionary *sourcePreferences;
@property(nonatomic,copy) NSArray *sourceApplications;
@property(nonatomic) NSUInteger preferenceReads;
@property(nonatomic,strong) NSURL *lastURL;
@property(nonatomic,strong) NSWorkspaceOpenConfiguration *lastConfiguration;
@property(nonatomic) int fakeDockRunning;
@property(nonatomic) enum mak4_app_window_state fakeWindowState;
@property(nonatomic) pid_t presentedPID;
@end
@implementation FixtureItems
- (NSArray *)snapshot{return self.fixture ?: [super snapshot];}
- (NSDictionary *)readPreferences {++self.preferenceReads;return self.sourcePreferences ?: @{};}
- (NSArray *)runningApplications {return self.sourceApplications ?: @[];}
- (int)nativeDockRunning {return self.fakeDockRunning;}
- (enum mak4_app_window_state)windowStateForPID:(pid_t)pid {(void)pid;return self.fakeWindowState;}
- (void)presentWindowForPID:(pid_t)pid {__atomic_store_n(&_presentedPID,pid,__ATOMIC_RELEASE);}
- (pid_t)loadedPresentedPID {return __atomic_load_n(&_presentedPID,__ATOMIC_ACQUIRE);}
- (void)revealURL:(NSURL *)url {self.lastKind=@"reveal";self.lastURL=url;self.lastConfiguration=nil;}
- (void)openApplication:(NSURL *)url configuration:(NSWorkspaceOpenConfiguration *)configuration completion:(void (^)(NSRunningApplication *,NSError *))completion {
 self.lastKind=@"application";self.lastURL=url;self.lastConfiguration=configuration;completion(nil,nil);
}
- (void)openURL:(NSURL *)url configuration:(NSWorkspaceOpenConfiguration *)configuration completion:(void (^)(NSRunningApplication *,NSError *))completion {
 self.lastKind=@"url";self.lastURL=url;self.lastConfiguration=configuration;completion(nil,nil);
}
@end
static void pump(){
 __block BOOL drained=NO;
 CFAbsoluteTime deadline=CFAbsoluteTimeGetCurrent()+2;
 dispatch_async(dispatch_get_main_queue(),^{drained=YES;});
 while(!drained && CFAbsoluteTimeGetCurrent()<deadline)
  CFRunLoopRunInMode(kCFRunLoopDefaultMode,.01,false);
 if(!drained)throw std::runtime_error("Task model main queue did not drain");
}
int main(){@autoreleasepool{
    NSDictionary *prefs=@{@"persistent-apps":@[row(@"file:///Apps/A.app/",@"test.a"),row(@"file:///Apps/B.app",@"test.b")],@"recent-apps":@[row(@"file:///Apps/A.app",@"test.a"),row(@"file:///Apps/C.app/",@"test.c")],@"persistent-others":@[row(@"file:///tmp/folder",@"",@"directory-tile"),row(@"https://example.org/",@"",@"url-tile"),row(@"file:///tmp/trash",@"",@"trash-tile")]};
    NSArray *running=@[app(@"file:///Apps/A.app",@"test.a",101,false,true),app(@"file:///Apps/A.app/",@"test.a",102,true,false),app(@"file:///Other/A.app",@"test.a",103),app(@"file:///Apps/D.app",@"test.d",104)];
    NSArray *items=mak4_dock_merge(prefs,running);NSDictionary *a=find(items,@"file:///Apps/A.app");
    check::that(items.count==8,"Finder, pinned/recent/transient apps and other items retain region ordering");
    check::that([a[@"pids"] isEqual:@[@101,@102]] && [a[@"persistent"] boolValue] && [a[@"recent"] boolValue],"Trailing slash and recent/pinned duplicates share one app identity");
    check::that([a[@"active"] boolValue] && ![a[@"hidden"] boolValue],"Multi-process activation and hidden state are aggregated");
    check::that([find(items,@"file:///Other/A.app")[@"pids"] isEqual:@[@103]],"Same bundle ID at another URL stays separate");
    check::that([items[1][@"url"] isEqual:@"file:///Apps/A.app"] && [items[2][@"url"] isEqual:@"file:///Apps/B.app"] && [items[6][@"role"] isEqual:@"directory"],"Native pinned order precedes transient apps and folders");
    check::that(!find(items,@"file:///tmp/trash"),"Trash is excluded");
    NSDictionary *nativeURL=@{@"tile-type":@"url-tile",@"tile-data":@{@"url":@{@"_CFURLString":@"https://example.org/native"},@"label":@"Native link"}};
    NSMutableDictionary *folderData=[row(@"file:///tmp/stack",@"",@"directory-tile") mutableCopy];
    NSMutableDictionary *settings=[folderData[@"tile-data"] mutableCopy];
    [settings addEntriesFromDictionary:@{@"showas":@1,@"displayas":@2,@"arrangement":@3,@"preferreditemsize":@64}];folderData[@"tile-data"]=settings;
    NSArray *native=mak4_dock_merge(@{@"persistent-others":@[nativeURL,folderData]},@[]);
    check::that([find(native,@"https://example.org/native")[@"label"] isEqual:@"Native link"],"URL tiles use native url/label property-list fields");
    NSDictionary *stack=find(native,@"file:///tmp/stack");
    check::that([stack[@"showas"] isEqual:@1] && [stack[@"displayas"] isEqual:@2] && [stack[@"arrangement"] isEqual:@3] && [stack[@"preferreditemsize"] isEqual:@64],"All four native folder stack settings survive the model boundary");
    NSMutableDictionary *noRecents=[prefs mutableCopy];noRecents[@"show-recents"]=@NO;
    check::that(!find(mak4_dock_merge(noRecents,running),@"file:///Apps/C.app"),"Disabled recent apps do not reserve a slot");
    NSArray *stopped=mak4_dock_merge(prefs,@[]);
    check::that(![find(stopped,@"file:///Apps/A.app")[@"running"] boolValue] && !find(stopped,@"file:///Apps/D.app"),"Termination clears running state and removes transient apps");
    check::that([find(items,@"file:///Apps/A.app")[@"pids"] isEqual:@[@101,@102]],"Published snapshots stay unchanged after subsequent merges");
    check::that([mak4_dock_merge(prefs,running) isEqual:items],"Unchanged input yields an equal snapshot");
    NSDictionary *spacers=@{@"persistent-apps":@[@{@"tile-type":@"spacer-tile",@"GUID":@11},@{@"tile-type":@"spacer-tile",@"GUID":@12}]};
    NSArray *spaced=mak4_dock_merge(spacers,@[]);
    check::that(spaced.count==3 && ![spaced[1][@"id"] isEqual:spaced[2][@"id"]],"Native spacer identities remain distinct");
    check::that(mak4_dock_merge(@{@"persistent-apps":@[@1,NSNull.null,@{@"tile-data":@42}],@"persistent-others":NSNull.null},@[]).count==1,"Malformed preference records are ignored safely");
    FixtureItems *model=[FixtureItems new];model.fixture=items;__block NSUInteger changes=0;
    model.changed=^(NSArray *,NSUInteger){++changes;};[model refresh];NSUInteger revision=model.revision;
    [model refresh];check::that(model.revision==revision && changes==1,"Unchanged refresh does not publish or increment revision");
    __block BOOL rejected=NO;[model openItem:@"missing:identity" completion:^(NSError *error){rejected=error!=nil;}];
    check::that(rejected,"Stale/unknown activation targets fail without opening an app");
    __block BOOL opened=NO;[model openItem:find(items,@"file:///Apps/A.app")[@"id"] completion:^(NSError *error){opened=error==nil;}];pump();
    check::that(opened && [model.lastKind isEqual:@"application"] && [model.lastURL.absoluteString isEqual:@"file:///Apps/A.app"],"Running app clicks use application open/reopen delivery");
    check::that(!model.lastConfiguration.createsNewApplicationInstance && !model.lastConfiguration.allowsRunningApplicationSubstitution,"Activation reuses the selected installation and cannot substitute another version");
    model.fakeDockRunning=0;model.fakeWindowState=MAK4_APP_WINDOWS_OFFSCREEN;model.presentedPID=0;
    opened=NO;[model openItem:find(items,@"file:///Apps/A.app")[@"id"] completion:^(NSError *error){opened=error==nil;}];pump();
    for(int i=0;i<50 && ![model loadedPresentedPID];++i)usleep(10000);
    check::that(opened && [model loadedPresentedPID]==101,"Dock-absent activation presents a window when the app only has off-screen windows");
    model.fakeDockRunning=1;model.presentedPID=0;
    opened=NO;[model openItem:find(items,@"file:///Apps/A.app")[@"id"] completion:^(NSError *error){opened=error==nil;}];pump();usleep(50000);
    check::that(opened && [model loadedPresentedPID]==0,"Native Dock running skips the off-screen window fallback");
    model.fakeDockRunning=0;model.fakeWindowState=MAK4_APP_WINDOWS_ONSCREEN;model.presentedPID=0;
    opened=NO;[model openItem:find(items,@"file:///Apps/A.app")[@"id"] completion:^(NSError *error){opened=error==nil;}];pump();usleep(50000);
    check::that(opened && [model loadedPresentedPID]==0,"On-screen windows skip the off-screen window fallback");
    model.fakeWindowState=MAK4_APP_WINDOWS_NONE;
    check::that([model.lastConfiguration.environment[@"ELECTRON_RUN_AS_NODE"] isEqual:@""],"Application launches override an inherited Electron worker mode");
    check::that([model.lastConfiguration.environment[@"PATH"] isEqual:NSProcessInfo.processInfo.environment[@"PATH"]],"Application launches preserve the user's executable search path");
    opened=NO;[model openItem:@"https://example.org/" completion:^(NSError *error){opened=error==nil;}];pump();
    check::that(opened && [model.lastKind isEqual:@"url"] && model.lastConfiguration.allowsRunningApplicationSubstitution,"Non-application targets retain the native URL-opening policy");
    opened=NO;[model performAction:MAK4DockActionReveal item:a[@"id"] completion:^(NSError *error){opened=error==nil;}];
    check::that(opened && [model.lastKind isEqual:@"reveal"] && [model.lastURL.absoluteString isEqual:a[@"url"]] && !model.lastConfiguration,"Reveal selects the exact application installation without launching it");
    opened=NO;[model performAction:MAK4DockActionReveal item:@"file:///tmp/folder" completion:^(NSError *error){opened=error==nil;}];
    check::that(opened && [model.lastURL.absoluteString isEqual:@"file:///tmp/folder"],"Folder reveal selects the folder itself");
    NSURL *previous=model.lastURL;rejected=NO;
    [model performAction:MAK4DockActionReveal item:@"https://example.org/" completion:^(NSError *error){rejected=error!=nil;}];
    check::that(rejected && model.lastURL==previous,"Non-file reveal fails without invoking Finder or a URL handler");
    rejected=NO;[model performAction:MAK4DockActionReveal item:@"missing:identity" completion:^(NSError *error){rejected=error!=nil;}];
    check::that(rejected && model.lastURL==previous,"Removed targets cannot be revealed");
    rejected=NO;[model performAction:(MAK4DockAction)999 item:a[@"id"] completion:^(NSError *error){rejected=error!=nil;}];
    check::that(rejected && model.lastURL==previous,"Unknown actions cannot accidentally open an application");
    [model start];[model start];model.fixture=stopped;
    for(int i=0;i<5;++i)[NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidTerminateApplicationNotification object:nil];
    pump();check::that(model.revision==revision+1 && changes==2,"Workspace event bursts publish one updated snapshot");
    model.fixture=items;
    [NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidLaunchApplicationNotification object:nil];
    [model stop];[model stop];pump();
    check::that(model.revision==revision+1 && changes==2,"Queued notifications cannot publish after stop");
    [model start];check::that(model.revision==revision+2 && changes==3,"Restart reads the current state once");[model stop];
    NSString *temporary=[[NSTemporaryDirectory() stringByResolvingSymlinksInPath] stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
    NSURL *original=[NSURL fileURLWithPath:[temporary stringByAppendingPathComponent:@"Original.app"] isDirectory:NO];
    NSURL *moved=[NSURL fileURLWithPath:[temporary stringByAppendingPathComponent:@"Moved.app"] isDirectory:NO];
    NSURL *again=[NSURL fileURLWithPath:[temporary stringByAppendingPathComponent:@"Again.app"] isDirectory:NO];
    NSFileManager *files=NSFileManager.defaultManager;NSError *fileError=nil;
    BOOL made=[files createDirectoryAtURL:original withIntermediateDirectories:YES attributes:nil error:&fileError];
    NSData *bookmark=[original bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:&fileError];
    check::that(made && bookmark.length && !fileError,"Real filesystem bookmark fixture is available");
    if(bookmark){
        NSDictionary *bookRow=@{@"tile-type":@"file-tile",@"tile-data":@{@"file-data":@{@"_CFURLString":original.absoluteString},@"book":bookmark,@"bundle-identifier":@"test.moved",@"file-label":@"Moved app"}};
        NSDictionary *bookPreferences=@{@"persistent-apps":@[bookRow]};
        BOOL renamed=[files moveItemAtURL:original toURL:moved error:&fileError];
        NSArray *bookItems=mak4_dock_merge(bookPreferences,@[app(moved.absoluteString,@"test.moved",123)]);
        NSDictionary *bookItem=find(bookItems,moved.absoluteString);
        check::that(renamed && bookItem && [bookItem[@"pids"] isEqual:@[@123]] && !find(bookItems,original.absoluteString),"Bookmark follows a moved app and merges its running process");
        FixtureItems *bookModel=[FixtureItems new];bookModel.sourcePreferences=bookPreferences;
        [bookModel start];NSString *identity=find(bookModel.items,moved.absoluteString)[@"id"];
        check::that(identity!=nil,"Persistent model resolves a bookmark before publishing its first snapshot");
        BOOL movedAgain=[files moveItemAtURL:moved toURL:again error:&fileError];
        NSUInteger reads=bookModel.preferenceReads;NSUInteger version=bookModel.revision;
        [NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidActivateApplicationNotification object:nil];pump();
        check::that(movedAgain && bookModel.preferenceReads==reads && bookModel.revision==version,"Focus events reuse prepared preferences without resolving bookmarks again");
        opened=NO;[bookModel openItem:identity completion:^(NSError *error){opened=error==nil;}];pump();
        check::that(opened && [bookModel.lastURL isEqual:again],"Explicit opening re-resolves a moved target without waiting for preference changes");
        opened=NO;[bookModel performAction:MAK4DockActionReveal item:identity completion:^(NSError *error){opened=error==nil;}];
        check::that(opened && [bookModel.lastKind isEqual:@"reveal"] && [bookModel.lastURL isEqual:again],"Explicit Finder reveal also follows the current bookmark target");
        [NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidLaunchApplicationNotification object:nil];pump();
        check::that(find(bookModel.items,again.absoluteString)!=nil && bookModel.preferenceReads==reads,"Launch events refresh bookmark locations without rereading preferences");
        [bookModel stop];
        NSMutableDictionary *badData=[bookRow[@"tile-data"] mutableCopy];badData[@"book"]=[@"invalid bookmark" dataUsingEncoding:NSUTF8StringEncoding];
        check::that(find(mak4_dock_merge(@{@"persistent-apps":@[@{@"tile-type":@"file-tile",@"tile-data":badData}]},@[]),original.absoluteString)!=nil,"Invalid bookmark data falls back to the serialized URL");
    }
    [files removeItemAtPath:temporary error:nil];
    return check::finish("Task model");
}}
