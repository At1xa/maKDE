#import "../src/panel/dock-items.hpp"
#include <cstdio>
static unsigned failures;
static void check(bool pass,const char *name){printf("%s: %s\n",pass?"PASS":"FAIL",name);if(!pass)++failures;}
static NSDictionary *row(NSString *url,NSString *bundle,NSString *type=@"file-tile"){
    return @{@"tile-type":type,@"tile-data":@{@"file-data":@{@"_CFURLString":url},@"bundle-identifier":bundle,@"file-label":bundle}};
}
static NSDictionary *app(NSString *url,NSString *bundle,int pid,bool active=false,bool hidden=false){
    return @{@"url":url,@"bundleIdentifier":bundle,@"pid":@(pid),@"active":@(active),@"hidden":@(hidden)};
}
static NSDictionary *find(NSArray *items,NSString *url){for(NSDictionary *item in items)if([item[@"url"] isEqual:url])return item;return nil;}
@interface FixtureItems : MAK4DockItems
@property(nonatomic,copy) NSArray *fixture;
@end
@implementation FixtureItems
- (NSArray *)snapshot{return self.fixture;}
@end
static void pump(){[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];}
int main(){@autoreleasepool{
    NSDictionary *prefs=@{@"persistent-apps":@[row(@"file:///Apps/A.app/",@"test.a"),row(@"file:///Apps/B.app",@"test.b")],@"recent-apps":@[row(@"file:///Apps/A.app",@"test.a"),row(@"file:///Apps/C.app/",@"test.c")],@"persistent-others":@[row(@"file:///tmp/folder",@"",@"directory-tile"),row(@"https://example.org/",@"",@"url-tile"),row(@"file:///tmp/trash",@"",@"trash-tile")]};
    NSArray *running=@[app(@"file:///Apps/A.app",@"test.a",101,false,true),app(@"file:///Apps/A.app/",@"test.a",102,true,false),app(@"file:///Other/A.app",@"test.a",103),app(@"file:///Apps/D.app",@"test.d",104)];
    NSArray *items=panelDock::merge(prefs,running);NSDictionary *a=find(items,@"file:///Apps/A.app");
    check(items.count==8,"Finder, pinned/recent/transient apps and other items retain region ordering");
    check([a[@"pids"] isEqual:@[@101,@102]] && [a[@"persistent"] boolValue] && [a[@"recent"] boolValue],"Trailing slash and recent/pinned duplicates share one app identity");
    check([a[@"active"] boolValue] && ![a[@"hidden"] boolValue],"Multi-process activation and hidden state are aggregated");
    check([find(items,@"file:///Other/A.app")[@"pids"] isEqual:@[@103]],"Same bundle ID at another URL stays separate");
    check([items[1][@"url"] isEqual:@"file:///Apps/A.app"] && [items[2][@"url"] isEqual:@"file:///Apps/B.app"] && [items[6][@"role"] isEqual:@"directory"],"Native pinned order precedes transient apps and folders");
    check(!find(items,@"file:///tmp/trash"),"Trash is excluded");
    NSDictionary *nativeURL=@{@"tile-type":@"url-tile",@"tile-data":@{@"url":@{@"_CFURLString":@"https://example.org/native"},@"label":@"Native link"}};
    NSMutableDictionary *folderData=[row(@"file:///tmp/stack",@"",@"directory-tile") mutableCopy];
    NSMutableDictionary *settings=[folderData[@"tile-data"] mutableCopy];
    [settings addEntriesFromDictionary:@{@"showas":@1,@"displayas":@2,@"arrangement":@3,@"preferreditemsize":@64}];folderData[@"tile-data"]=settings;
    NSArray *native=panelDock::merge(@{@"persistent-others":@[nativeURL,folderData]},@[]);
    check([find(native,@"https://example.org/native")[@"label"] isEqual:@"Native link"],"URL tiles use native url/label property-list fields");
    NSDictionary *stack=find(native,@"file:///tmp/stack");
    check([stack[@"showas"] isEqual:@1] && [stack[@"displayas"] isEqual:@2] && [stack[@"arrangement"] isEqual:@3] && [stack[@"preferreditemsize"] isEqual:@64],"All four native folder stack settings survive the model boundary");
    NSMutableDictionary *noRecents=[prefs mutableCopy];noRecents[@"show-recents"]=@NO;
    check(!find(panelDock::merge(noRecents,running),@"file:///Apps/C.app"),"Disabled recent apps do not reserve a slot");
    NSArray *stopped=panelDock::merge(prefs,@[]);
    check(![find(stopped,@"file:///Apps/A.app")[@"running"] boolValue] && !find(stopped,@"file:///Apps/D.app"),"Termination clears running state and removes transient apps");
    check([find(items,@"file:///Apps/A.app")[@"pids"] isEqual:@[@101,@102]],"Published snapshots stay unchanged after subsequent merges");
    check([panelDock::merge(prefs,running) isEqual:items],"Unchanged input yields an equal snapshot");
    NSDictionary *spacers=@{@"persistent-apps":@[@{@"tile-type":@"spacer-tile",@"GUID":@11},@{@"tile-type":@"spacer-tile",@"GUID":@12}]};
    NSArray *spaced=panelDock::merge(spacers,@[]);
    check(spaced.count==3 && ![spaced[1][@"id"] isEqual:spaced[2][@"id"]],"Native spacer identities remain distinct");
    check(panelDock::merge(@{@"persistent-apps":@[@1,NSNull.null,@{@"tile-data":@42}],@"persistent-others":NSNull.null},@[]).count==1,"Malformed preference records are ignored safely");
    FixtureItems *model=[FixtureItems new];model.fixture=items;__block NSUInteger changes=0;
    model.changed=^(NSArray *,NSUInteger){++changes;};[model refresh];NSUInteger revision=model.revision;
    [model refresh];check(model.revision==revision && changes==1,"Unchanged refresh does not publish or increment revision");
    __block BOOL rejected=NO;[model openItem:@"missing:identity" completion:^(NSError *error){rejected=error!=nil;}];
    check(rejected,"Stale/unknown activation targets fail without opening an app");
    [model start];[model start];model.fixture=stopped;
    for(int i=0;i<5;++i)[NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidTerminateApplicationNotification object:nil];
    pump();check(model.revision==revision+1 && changes==2,"Workspace event bursts publish one updated snapshot");
    model.fixture=items;
    [NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidLaunchApplicationNotification object:nil];
    [model stop];[model stop];pump();
    check(model.revision==revision+1 && changes==2,"Queued notifications cannot publish after stop");
    [model start];check(model.revision==revision+2 && changes==3,"Restart reads the current state once");[model stop];
    puts(failures?"Panel items: FAILED":"Panel items: passed");return failures?1:0;
}}
