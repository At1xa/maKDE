#import "dock-items.h"
#import <CoreFoundation/CoreFoundation.h>
#import <ApplicationServices/ApplicationServices.h>
#include "../dock/app-menu.h"
#import "dock-options.h"
#include "app-activate.h"
#include "launch-environment.h"
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

static NSString *string(id value){return [value isKindOfClass:NSString.class]?[value copy]:nil;}
static NSArray *array(id value){return [value isKindOfClass:NSArray.class]?value:@[];}
static NSDictionary *dictionary(id value){return [value isKindOfClass:NSDictionary.class]?value:@{};}
static NSString *normalizedURL(id value){
    NSString *text=string(value);if(!text.length)return nil;
    NSURL *url=[NSURL URLWithString:text];if(!url.scheme.length)return nil;
    if(url.isFileURL)return [NSURL fileURLWithPath:url.URLByStandardizingPath.path isDirectory:NO].absoluteString;
    return url.absoluteString;
}
static NSString *bookmarkTarget(id bookmark){
    if(![bookmark isKindOfClass:NSData.class])return nil;
    NSURL *resolved=[NSURL URLByResolvingBookmarkData:bookmark options:NSURLBookmarkResolutionWithoutUI|NSURLBookmarkResolutionWithoutMounting relativeToURL:nil bookmarkDataIsStale:nil error:nil];
    return normalizedURL(resolved.absoluteString);
}
static NSString *target(NSDictionary *data){
    // Bookmarks follow moved targets even when the serialized file URL is stale.
    NSString *url=bookmarkTarget(data[@"book"]);
    if(!url)url=normalizedURL(dictionary(data[@"file-data"])[@"_CFURLString"]);
    if(!url)url=normalizedURL(dictionary(data[@"url"])[@"_CFURLString"]);
    return url;
}
static NSDictionary *preparedPreferences(NSDictionary *preferences,NSMutableDictionary *bookmarks){
    NSMutableDictionary *prepared=[preferences mutableCopy];[bookmarks removeAllObjects];
    for(NSString *region in @[@"persistent-apps",@"recent-apps",@"persistent-others"]){
        NSMutableArray *rows=[NSMutableArray new];
        for(id raw in array(preferences[region])){
            NSDictionary *row=dictionary(raw),*data=dictionary(row[@"tile-data"]);
            if(![data[@"book"] isKindOfClass:NSData.class]){[rows addObject:row];continue;}
            NSString *url=target(data);
            if(url)bookmarks[url]=data[@"book"];
            NSMutableDictionary *resolved=[data mutableCopy];[resolved removeObjectForKey:@"book"];
            if(url)resolved[@"file-data"]=@{@"_CFURLString":url};
            NSMutableDictionary *copy=[row mutableCopy];copy[@"tile-data"]=resolved;[rows addObject:copy];
        }
        prepared[region]=rows;
    }
    return prepared;
}
NSArray<NSDictionary *> *mak4_dock_merge(NSDictionary *preferences,NSArray<NSDictionary *> *applications){
    NSMutableArray<NSMutableDictionary *> *items=[NSMutableArray new];
    NSMutableDictionary<NSString *,NSMutableDictionary *> *byURL=[NSMutableDictionary new];
    NSMutableDictionary *(^insert)(NSString *,NSString *,NSString *,NSString *,BOOL,BOOL,NSString *)=^(NSString *url,NSString *role,NSString *label,NSString *bundle,BOOL persistent,BOOL recent,NSString *fallback){
        NSMutableDictionary *item=url?byURL[url]:nil;
        if(!item){
            item=[@{@"id":url ?: fallback,@"role":role,@"label":label ?: @"",@"pids":@[],@"running":@NO,@"active":@NO,@"hidden":@NO,@"persistent":@NO,@"recent":@NO} mutableCopy];
            if(url){item[@"url"]=url;byURL[url]=item;}
            if(bundle.length)item[@"bundleIdentifier"]=bundle;
            [items addObject:item];
        }
        if(persistent)item[@"persistent"]=@YES;
        if(recent)item[@"recent"]=@YES;
        return item;
    };
    insert(normalizedURL(@"file:///System/Library/CoreServices/Finder.app/"),@"application",@"Finder",@"com.apple.finder",true,false,@"finder");
    // Retain native ordering: application region, transient apps, other region.
    for(NSString *region in @[@"persistent-apps",@"recent-apps"]){
        if([region isEqual:@"recent-apps"] && [preferences[@"show-recents"] isKindOfClass:NSNumber.class] && ![preferences[@"show-recents"] boolValue])continue;
        NSUInteger index=0;
        for(id raw in array(preferences[region])){
            NSDictionary *row=dictionary(raw),*data=dictionary(row[@"tile-data"]);
            NSString *type=string(row[@"tile-type"]);if([type isEqual:@"trash-tile"]){++index;continue;}
            NSString *url=target(data),*bundle=string(data[@"bundle-identifier"]);
            if([type isEqual:@"spacer-tile"] || [type isEqual:@"small-spacer-tile"])
                insert(nil,@"spacer",@"",nil,[region isEqual:@"persistent-apps"],false,[NSString stringWithFormat:@"%@:spacer:%@",region,row[@"GUID"] ?: @(index)]);
            else if(url || bundle.length)
                insert(url,@"application",string(data[@"file-label"]),bundle,[region isEqual:@"persistent-apps"],[region isEqual:@"recent-apps"],[@"bundle:" stringByAppendingString:bundle ?: @""]);
            ++index;
        }
    }
    for(id raw in applications){
        NSDictionary *app=dictionary(raw);NSString *url=normalizedURL(app[@"url"]),*bundle=string(app[@"bundleIdentifier"]);
        NSNumber *pid=app[@"pid"];if(![pid isKindOfClass:NSNumber.class] || pid.intValue<=0 || (!url && !bundle.length))continue;
        NSMutableDictionary *item=url?byURL[url]:nil;
        // Bundle IDs alone must not merge two installed copies of an app.
        if(!url)for(NSMutableDictionary *candidate in items)
            if([candidate[@"bundleIdentifier"] isEqual:bundle]){if(item){item=nil;break;}item=candidate;}
        if(!item)item=insert(url,@"application",string(app[@"label"]),bundle,false,false,[@"bundle:" stringByAppendingString:bundle ?: @""]);
        NSMutableArray *pids=[item[@"pids"] mutableCopy];if(![pids containsObject:pid])[pids addObject:pid];item[@"pids"]=pids;
        bool wasRunning=[item[@"running"] boolValue];
        item[@"running"]=@YES;item[@"active"]=@([item[@"active"] boolValue] || [app[@"active"] boolValue]);
        item[@"hidden"]=@((!wasRunning || [item[@"hidden"] boolValue]) && [app[@"hidden"] boolValue]);
        // Application badge (Dock label) of the first badged process of this item.
        NSString *badge=string(app[@"badge"]);if(badge.length && !item[@"badge"])item[@"badge"]=badge;
    }
    NSUInteger index=0;
    for(id raw in array(preferences[@"persistent-others"])){
        NSDictionary *row=dictionary(raw),*data=dictionary(row[@"tile-data"]);
        NSString *type=string(row[@"tile-type"]),*url=target(data);
        if([type isEqual:@"trash-tile"]){++index;continue;}
        NSString *role=[type isEqual:@"directory-tile"]?@"directory":([type isEqual:@"url-tile"]?@"url":@"file");
        if([type isEqual:@"spacer-tile"] || [type isEqual:@"small-spacer-tile"])
            insert(nil,@"spacer",@"",nil,true,false,[NSString stringWithFormat:@"other:spacer:%@",row[@"GUID"] ?: @(index)]);
        else if(url){
            NSMutableDictionary *item=insert(url,role,string(data[@"file-label"]) ?: string(data[@"label"]),nil,true,false,@"");
            // Preserve stack preferences for the native-compatible folder applet.
            for(NSString *key in @[@"arrangement",@"displayas",@"showas",@"preferreditemsize"])if([data[key] isKindOfClass:NSNumber.class])item[key]=data[key];
        }
        ++index;
    }
    NSMutableArray *snapshot=[NSMutableArray new];
    for(NSMutableDictionary *item in items){item[@"pids"]=[item[@"pids"] copy];[snapshot addObject:[item copy]];}
    return [snapshot copy];
}
NSDictionary *mak4_dock_preferences(void){
    // This process never sets values in the Dock domain. Synchronization refreshes
    // cfprefsd's externally changed values before taking the immutable snapshot.
    CFPreferencesSynchronize(CFSTR("com.apple.dock"),kCFPreferencesCurrentUser,kCFPreferencesAnyHost);
    NSArray *keys=@[@"persistent-apps",@"persistent-others",@"recent-apps",@"show-recents"];
    return CFBridgingRelease(CFPreferencesCopyMultiple((__bridge CFArrayRef)keys,CFSTR("com.apple.dock"),kCFPreferencesCurrentUser,kCFPreferencesAnyHost)) ?: @{};
}
NSArray<NSDictionary *> *mak4_dock_applications(void){
    NSMutableArray *apps=[NSMutableArray new];NSWorkspace *workspace=NSWorkspace.sharedWorkspace;
    pid_t active=workspace.frontmostApplication.processIdentifier;
    for(NSRunningApplication *app in workspace.runningApplications){
        if(app.activationPolicy!=NSApplicationActivationPolicyRegular || app.terminated)continue;
        NSMutableDictionary *record=[@{@"pid":@(app.processIdentifier),@"label":app.localizedName ?: @"",@"active":@(app.processIdentifier==active),@"hidden":@(app.hidden)} mutableCopy];
        if(app.bundleURL)record[@"url"]=app.bundleURL.absoluteString;
        if(app.bundleIdentifier)record[@"bundleIdentifier"]=app.bundleIdentifier;
        [apps addObject:record];
    }
    // Workspace enumeration order can change without model changes.
    [apps sortUsingComparator:^NSComparisonResult(NSDictionary *a,NSDictionary *b){return [a[@"pid"] compare:b[@"pid"]];}];
    return apps;
}

@implementation MAK4DockItems {
    NSArray<NSDictionary *> *_items;
    NSMutableArray *_workspaceObservers;
    id _preferencesObserver;
    dispatch_source_t _preferencesDirectory;
    struct stat _preferencesStat;
    NSString *_preferencesPath;
    BOOL _started,_pending,_preferencesDirty,_bookmarksDirty,_manualStart;
    NSMutableDictionary *_subscribers;
    NSDictionary *_cachedPreferences,*_resolvedPreferences;
    NSMutableDictionary *_bookmarks;
    NSUInteger _revision,_generation;
    NSDictionary<NSNumber *,NSString *> *_badges;
    struct mak4_task_model_state _modelState;
}
- (instancetype)init {if((self=[super init])){_items=@[];_subscribers=[NSMutableDictionary new];}return self;}
- (NSArray<NSDictionary *> *)items{return _items;}
- (NSUInteger)revision{return _revision;}
- (NSDictionary *)readPreferences {return mak4_dock_preferences();}
- (NSArray *)runningApplications {return mak4_dock_applications();}
- (NSRunningApplication *)activeApplication{return NSWorkspace.sharedWorkspace.frontmostApplication;}
- (NSArray *)snapshot {
    if(_preferencesDirty || !_cachedPreferences){_cachedPreferences=[self readPreferences];_preferencesDirty=NO;_bookmarksDirty=YES;}
    if(_bookmarksDirty || !_resolvedPreferences){
        if(!_bookmarks)_bookmarks=[NSMutableDictionary new];
        _resolvedPreferences=preparedPreferences(_cachedPreferences,_bookmarks);_bookmarksDirty=NO;
    }
    NSArray *applications=[self runningApplications];
    if(_badges.count){
        NSMutableArray *badged=[NSMutableArray arrayWithCapacity:applications.count];
        for(NSDictionary *app in applications){
            NSString *badge=_badges[app[@"pid"]];
            if(!badge){[badged addObject:app];continue;}
            NSMutableDictionary *copy=[app mutableCopy];copy[@"badge"]=badge;[badged addObject:copy];
        }
        applications=badged;
    }
    return mak4_dock_merge(_resolvedPreferences,applications);
}
- (NSDictionary<NSNumber *,NSString *> *)badges{return _badges ?: @{};}
- (void)setBadges:(NSDictionary<NSNumber *,NSString *> *)badges {
    NSAssert(NSThread.isMainThread,@"Panel model runs on the main thread");
    if([badges isEqual:_badges])return;_badges=[badges copy];mak4_task_model_changed(&_modelState);[self schedule];
}
- (void)refresh {_preferencesDirty=YES;mak4_task_model_changed(&_modelState);[self publish];}
- (void)publish {
    NSAssert(NSThread.isMainThread,@"Panel model runs on the main thread");
    NSArray *next=nil;
    if(!mak4_task_model_prepare(&_modelState,self,&next))return;
    _items=next;++_revision;if(self.changed)self.changed(_items,_revision);
    for(id token in [_subscribers.allKeys copy]){
        void (^callback)(NSArray *,NSUInteger)=_subscribers[token];if(callback)callback(_items,_revision);
    }
}
- (void)schedule {
    if(!_started || _pending)return;
    _pending=YES;NSUInteger generation=_generation;__weak MAK4DockItems *weak=self;
    dispatch_async(dispatch_get_main_queue(),^{
        MAK4DockItems *owner=weak;if(!owner || owner->_generation!=generation)return;
        owner->_pending=NO;if(owner->_started)[owner publish];
    });
}
- (void)preferencesChanged {_preferencesDirty=YES;mak4_task_model_changed(&_modelState);[self schedule];}
- (BOOL)preferencesFileChanged {
    struct stat current={};stat(_preferencesPath.fileSystemRepresentation,&current);
    BOOL changed=current.st_ino!=_preferencesStat.st_ino || current.st_size!=_preferencesStat.st_size ||
        current.st_mtimespec.tv_sec!=_preferencesStat.st_mtimespec.tv_sec || current.st_mtimespec.tv_nsec!=_preferencesStat.st_mtimespec.tv_nsec ||
        current.st_ctimespec.tv_sec!=_preferencesStat.st_ctimespec.tv_sec || current.st_ctimespec.tv_nsec!=_preferencesStat.st_ctimespec.tv_nsec;
    _preferencesStat=current;return changed;
}
- (id)subscribe:(void (^)(NSArray<NSDictionary *> *,NSUInteger))callback {
    NSAssert(NSThread.isMainThread,@"Panel model runs on the main thread");
    [self beginObserving];
    NSString *token=NSUUID.UUID.UUIDString;_subscribers[token]=[callback copy];callback(_items,_revision);return token;
}
- (void)unsubscribe:(id)token {
    NSAssert(NSThread.isMainThread,@"Panel model runs on the main thread");
    if(token)[_subscribers removeObjectForKey:token];
    if(!_manualStart && !_subscribers.count)[self endObserving];
}
- (void)start {_manualStart=YES;[self beginObserving];}
- (void)beginObserving {
    NSAssert(NSThread.isMainThread,@"Panel model runs on the main thread");
    if(_started)return;_started=YES;++_generation;
    _workspaceObservers=[NSMutableArray new];__weak MAK4DockItems *weak=self;
    NSNotificationCenter *center=NSWorkspace.sharedWorkspace.notificationCenter;
    for(NSString *name in @[NSWorkspaceDidLaunchApplicationNotification,NSWorkspaceDidTerminateApplicationNotification,NSWorkspaceDidActivateApplicationNotification,NSWorkspaceDidDeactivateApplicationNotification,NSWorkspaceDidHideApplicationNotification,NSWorkspaceDidUnhideApplicationNotification])
        [_workspaceObservers addObject:[center addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){(void)note;
            MAK4DockItems *owner=weak;if(!owner)return;
            if([name isEqual:NSWorkspaceDidLaunchApplicationNotification] || [name isEqual:NSWorkspaceDidTerminateApplicationNotification])owner->_bookmarksDirty=YES;
            mak4_task_model_notice(&owner->_modelState,name);
            [owner schedule];}]];
    _preferencesObserver=[NSDistributedNotificationCenter.defaultCenter addObserverForName:@"com.apple.dock.prefchanged" object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){(void)note;[weak preferencesChanged];}];
    // Watch the parent directory: cfprefsd replaces the plist atomically. Compare
    // only Dock keys before publishing; unrelated preference writes are no-ops.
    NSString *directory=[NSHomeDirectory() stringByAppendingPathComponent:@"Library/Preferences"];
    _preferencesPath=[directory stringByAppendingPathComponent:@"com.apple.dock.plist"];
    [self preferencesFileChanged];
    int fd=open(directory.fileSystemRepresentation,O_EVTONLY|O_CLOEXEC);
    if(fd>=0){
        _preferencesDirectory=dispatch_source_create(DISPATCH_SOURCE_TYPE_VNODE,fd,DISPATCH_VNODE_WRITE,dispatch_get_main_queue());
        dispatch_source_set_event_handler(_preferencesDirectory,^{MAK4DockItems *owner=weak;if(owner && [owner preferencesFileChanged])[owner preferencesChanged];});
        dispatch_source_set_cancel_handler(_preferencesDirectory,^{close(fd);});
        dispatch_resume(_preferencesDirectory);
    }
    [self refresh];
}
- (void)stop {_manualStart=NO;if(!_subscribers.count)[self endObserving];}
- (void)endObserving {
    NSAssert(NSThread.isMainThread,@"Panel model runs on the main thread");
    _started=NO;_pending=NO;++_generation;_cachedPreferences=nil;_resolvedPreferences=nil;_bookmarks=nil;
    for(id token in _workspaceObservers)[NSWorkspace.sharedWorkspace.notificationCenter removeObserver:token];_workspaceObservers=nil;
    if(_preferencesObserver)[NSDistributedNotificationCenter.defaultCenter removeObserver:_preferencesObserver];_preferencesObserver=nil;
    if(_preferencesDirectory){dispatch_source_cancel(_preferencesDirectory);_preferencesDirectory=nil;}
}
- (void)openItem:(NSString *)identity completion:(void (^)(NSError *))completion {
    [self performAction:MAK4DockActionOpen item:identity completion:completion];
}
- (NSMenu *)contextMenuForItem:(NSString *)identity {
    NSDictionary *item=nil;for(NSDictionary *candidate in _items)if([candidate[@"id"] isEqual:identity]){item=candidate;break;}
    if(!item || [item[@"role"] isEqual:@"spacer"])return nil;
    NSMenu *menu=[[NSMenu alloc] initWithTitle:item[@"label"] ?: @""];menu.autoenablesItems=NO;
    NSURL *app=[NSURL URLWithString:item[@"url"] ?: @""];if(!app.isFileURL)app=nil;
    NSString *bundle=item[@"bundleIdentifier"];BOOL running=[item[@"running"] boolValue];
    NSMenuItem *(^add)(NSMenu *,NSString *,NSString *,BOOL,NSURL *)=^(NSMenu *into,NSString *title,NSString *action,BOOL on,NSURL *document){
        NSMenuItem *entry=[[NSMenuItem alloc] initWithTitle:title action:@selector(contextAction:) keyEquivalent:@""];
        entry.target=self;entry.state=on?NSControlStateValueOn:NSControlStateValueOff;
        entry.representedObject=document?@{@"id":identity,@"action":action,@"document":document}:@{@"id":identity,@"action":action};
        [into addItem:entry];return entry;
    };
    void (^separate)(NSMenu *)=^(NSMenu *into){if(into.numberOfItems && !into.itemArray.lastObject.isSeparatorItem)[into addItem:NSMenuItem.separatorItem];};
    // The app's own Dock menu (its windows and custom items), asked on its Dock client port.
    for(NSNumber *pid in item[@"pids"]){
        mach_port_t port=mak4_app_menu_port_for_pid(pid.intValue);
        NSArray *own=port?CFBridgingRelease(mak4_app_menu_copy(port,300)):nil;
        if(own)[self addAppItems:own to:menu pid:pid];
    }
    if(!running)for(NSMenuItem *entry in mak4_dock_plugin_items(app))[menu addItem:entry];
    NSArray<NSURL *> *recents=mak4_dock_recent_documents(bundle,10);
    if(recents.count)separate(menu);
    for(NSURL *document in recents){
        NSMenuItem *entry=add(menu,[NSFileManager.defaultManager displayNameAtPath:document.path],@"recent",NO,document);
        NSImage *icon=[[NSWorkspace.sharedWorkspace iconForFile:document.path] copy];icon.size=NSMakeSize(16,16);entry.image=icon;
    }
    // Options, as the Dock offers them; kept apps are the panel's own tasks.
    NSMenu *options=[[NSMenu alloc] initWithTitle:@"Options"];options.autoenablesItems=NO;
    if(app){
        add(options,@"Keep in Panel",@"keep",[item[@"persistent"] boolValue],nil);
        add(options,@"Open at Login",@"login",mak4_dock_opens_at_login(app),nil);
        add(options,@"Show in Finder",@"reveal",NO,nil);
    }
    if(bundle.length){
        separate(options);
        [options addItemWithTitle:@"Assign To" action:nil keyEquivalent:@""].enabled=NO;
        NSString *bound=mak4_dock_space_binding(bundle),*here=mak4_dock_current_space();
        add(options,@"All Desktops",@"all",[bound isEqual:@"AllSpaces"],nil).indentationLevel=1;
        add(options,@"This Desktop",@"this",bound && [bound isEqual:here],nil).indentationLevel=1;
        add(options,@"None",@"none",!bound,nil).indentationLevel=1;
    }
    if(options.numberOfItems){separate(menu);[menu addItemWithTitle:@"Options" action:nil keyEquivalent:@""].submenu=options;}
    separate(menu);
    if(running){
        add(menu,@"Show All Windows",@"windows",NO,nil);
        add(menu,[item[@"hidden"] boolValue]?@"Show":@"Hide",[item[@"hidden"] boolValue]?@"show":@"hide",NO,nil);
        if(![bundle isEqual:@"com.apple.finder"])add(menu,@"Quit",@"quit",NO,nil);
    }else add(menu,@"Open",@"open",NO,nil);
    return menu;
}
// CopyAppMenu items: name, command (1 a window, 2 an app item) and tag to send back; mark 2 a
// check, 3 a diamond; system-icon an IconServices type; enabled 0 when disabled; separator 1;
// sub for a submenu.
- (void)addAppItems:(NSArray *)items to:(NSMenu *)menu pid:(NSNumber *)pid {
    for(NSDictionary *item in items){
        if(![item isKindOfClass:NSDictionary.class])continue;
        if([item[@"separator"] boolValue]){[menu addItem:NSMenuItem.separatorItem];continue;}
        NSString *name=[item[@"name"] isKindOfClass:NSString.class]?item[@"name"]:@"";
        NSMenuItem *entry=[[NSMenuItem alloc] initWithTitle:name action:nil keyEquivalent:@""];
        if([item[@"sub"] isKindOfClass:NSArray.class]){
            NSMenu *submenu=[[NSMenu alloc] initWithTitle:name];submenu.autoenablesItems=NO;
            [self addAppItems:item[@"sub"] to:submenu pid:pid];entry.submenu=submenu;
        }else if([item[@"command"] isKindOfClass:NSNumber.class]){
            entry.target=self;entry.action=@selector(appMenuAction:);
            entry.representedObject=@{@"pid":pid,@"command":item[@"command"],@"tag":[item[@"tag"] isKindOfClass:NSNumber.class]?item[@"tag"]:@0};
        }
        entry.enabled=!item[@"enabled"] || [item[@"enabled"] boolValue];
        int mark=[item[@"mark"] intValue];
        if(mark==2)entry.state=NSControlStateValueOn;
        else if(mark==3){entry.state=NSControlStateValueMixed;entry.mixedStateImage=[NSImage imageWithSystemSymbolName:@"diamond.fill" accessibilityDescription:nil];}
        if([item[@"system-icon"] isKindOfClass:NSNumber.class]){
            NSImage *icon=[[NSWorkspace.sharedWorkspace iconForFileType:NSFileTypeForHFSTypeCode([item[@"system-icon"] unsignedIntValue])] copy];
            icon.size=NSMakeSize(16,16);entry.image=icon;
        }
        [menu addItem:entry];
    }
}
- (void)appMenuAction:(NSMenuItem *)sender {
    NSDictionary *payload=sender.representedObject;
    mak4_app_menu_perform(mak4_app_menu_port_for_pid([payload[@"pid"] intValue]),[payload[@"command"] unsignedIntValue],[payload[@"tag"] unsignedLongLongValue]);
}
- (void)contextAction:(NSMenuItem *)sender {
    NSDictionary *payload=sender.representedObject,*item=nil;
    for(NSDictionary *candidate in _items)if([candidate[@"id"] isEqual:payload[@"id"]]){item=candidate;break;}
    if(!item)return;
    NSString *action=payload[@"action"];
    NSURL *app=[NSURL URLWithString:item[@"url"] ?: @""];if(!app.isFileURL)app=nil;
    NSString *bundle=item[@"bundleIdentifier"];
    if([action isEqual:@"recent"] && app){
        [NSWorkspace.sharedWorkspace openURLs:@[payload[@"document"]] withApplicationAtURL:app configuration:NSWorkspaceOpenConfiguration.configuration completionHandler:nil];return;
    }
    if([action isEqual:@"keep"]){mak4_dock_set_kept(app,bundle,item[@"label"],sender.state!=NSControlStateValueOn);return;}
    if([action isEqual:@"login"]){mak4_dock_set_opens_at_login(app,sender.state!=NSControlStateValueOn);return;}
    if([action isEqual:@"all"]){mak4_dock_set_space_binding(bundle,@"AllSpaces");return;}
    if([action isEqual:@"this"]){NSString *here=mak4_dock_current_space();if(here)mak4_dock_set_space_binding(bundle,here);return;}
    if([action isEqual:@"none"]){mak4_dock_set_space_binding(bundle,nil);return;}
    if([action isEqual:@"open"] || [action isEqual:@"reveal"]){
        [self performAction:[action isEqual:@"reveal"]?MAK4DockActionReveal:MAK4DockActionOpen item:item[@"id"] completion:^(NSError *error){if(error)fprintf(stderr,"Panel action: %s\n",error.localizedDescription.UTF8String);}];return;
    }
    for(NSNumber *pid in item[@"pids"]){
        NSRunningApplication *app=[NSRunningApplication runningApplicationWithProcessIdentifier:pid.intValue];
        if(!app || app.terminated)continue;
        if(item[@"url"] && ![normalizedURL(app.bundleURL.absoluteString) isEqual:normalizedURL(item[@"url"])])continue;
        if([action isEqual:@"windows"]){mak4_dock_show_all_windows(app);return;}
        if([action isEqual:@"hide"])[app hide];
        else if([action isEqual:@"show"]){[app unhide];[app activateWithOptions:NSApplicationActivateIgnoringOtherApps];}
        else if([action isEqual:@"quit"] && ![app.bundleIdentifier isEqual:@"com.apple.finder"])[app terminate];
    }
}
- (void)performAction:(MAK4DockAction)action item:(NSString *)identity completion:(void (^)(NSError *))completion {
    NSAssert(NSThread.isMainThread,@"Panel actions run on the main thread");
    if(action!=MAK4DockActionOpen && action!=MAK4DockActionReveal){completion([NSError errorWithDomain:@"mak4.panel" code:3 userInfo:@{NSLocalizedDescriptionKey:@"Unsupported panel action"}]);return;}
    NSDictionary *item=nil;for(NSDictionary *candidate in _items)if([candidate[@"id"] isEqual:identity]){item=candidate;break;}
    if(!item || [item[@"role"] isEqual:@"spacer"]){completion([NSError errorWithDomain:@"mak4.panel" code:1 userInfo:@{NSLocalizedDescriptionKey:@"Panel target is unavailable"}]);return;}
    // Resolve again only for an explicit action, so a moved file is opened or
    // revealed correctly without bookmark I/O on focus/hide/unhide events.
    NSString *resolved=bookmarkTarget(_bookmarks[identity]);
    NSURL *url=[NSURL URLWithString:resolved ?: item[@"url"] ?: @""];
    if(!url){completion([NSError errorWithDomain:@"mak4.panel" code:2 userInfo:@{NSLocalizedDescriptionKey:@"Panel target has no resolved URL"}]);return;}
    if(action==MAK4DockActionReveal){
        if(!url.isFileURL){completion([NSError errorWithDomain:@"mak4.panel" code:4 userInfo:@{NSLocalizedDescriptionKey:@"Only file targets can be revealed in Finder"}]);return;}
        [self revealURL:url];completion(nil);return;
    }
    NSWorkspaceOpenConfiguration *configuration=NSWorkspaceOpenConfiguration.configuration;
    configuration.environment=CFBridgingRelease(mak4_launch_environment((__bridge CFDictionaryRef)NSProcessInfo.processInfo.environment));
    configuration.createsNewApplicationInstance=NO;
    // Different installed versions remain distinct targets. LaunchServices owns
    // activation and application open/reopen delivery, including windowless apps.
    if([item[@"role"] isEqual:@"application"]){
        configuration.allowsRunningApplicationSubstitution=NO;
        pid_t fallbackPid=0;
        if([item[@"running"] boolValue] && ![item[@"hidden"] boolValue]){
            int dockRunning=[self nativeDockRunning];
            BOOL hasOnscreen=NO;
            for(NSNumber *entry in array(item[@"pids"])){
                pid_t pid=[entry intValue];
                if(pid<=0)continue;
                enum mak4_app_window_state state=[self windowStateForPID:pid];
                if(state==MAK4_APP_WINDOWS_ONSCREEN){hasOnscreen=YES;fallbackPid=0;break;}
                if(!fallbackPid && mak4_app_needs_window_fallback(dockRunning,state))fallbackPid=pid;
            }
            if(hasOnscreen)fallbackPid=0;
        }
        __weak MAK4DockItems *weak=self;
        void (^appFinished)(NSRunningApplication *,NSError *)=^(NSRunningApplication *app,NSError *error){
            pid_t targetPid=app.processIdentifier ?: fallbackPid;
            if(!error && fallbackPid>0 && targetPid>0){
                dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
                    [weak presentWindowForPID:targetPid];
                });
            }
            dispatch_async(dispatch_get_main_queue(),^{completion(error);});
        };
        [self openApplication:url configuration:configuration completion:appFinished];
    }else{
        void (^finished)(NSRunningApplication *,NSError *)=^(NSRunningApplication *app,NSError *error){(void)app;dispatch_async(dispatch_get_main_queue(),^{completion(error);});};
        [self openURL:url configuration:configuration completion:finished];
    }
}
- (int)nativeDockRunning {
    return [NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.dock"].count>0;
}
- (enum mak4_app_window_state)windowStateForPID:(pid_t)pid {
    return mak4_app_window_state(pid);
}
- (void)presentWindowForPID:(pid_t)pid {
    mak4_app_present_window(pid);
}
- (void)revealURL:(NSURL *)url {
    [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[url]];
}
- (void)openApplication:(NSURL *)url configuration:(NSWorkspaceOpenConfiguration *)configuration completion:(void (^)(NSRunningApplication *,NSError *))completion {
    [NSWorkspace.sharedWorkspace openApplicationAtURL:url configuration:configuration completionHandler:completion];
}
- (void)openURL:(NSURL *)url configuration:(NSWorkspaceOpenConfiguration *)configuration completion:(void (^)(NSRunningApplication *,NSError *))completion {
    [NSWorkspace.sharedWorkspace openURL:url configuration:configuration completionHandler:completion];
}
- (void)dealloc {
    for(id token in _workspaceObservers)[NSWorkspace.sharedWorkspace.notificationCenter removeObserver:token];
    if(_preferencesObserver)[NSDistributedNotificationCenter.defaultCenter removeObserver:_preferencesObserver];
    if(_preferencesDirectory)dispatch_source_cancel(_preferencesDirectory);
}
@end
