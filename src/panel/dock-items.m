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

static NSString *strVal(id v){return [v isKindOfClass:NSString.class]?[v copy]:nil;}
static NSArray *arrVal(id v){return [v isKindOfClass:NSArray.class]?v:@[];}
static NSDictionary *dictVal(id v){return [v isKindOfClass:NSDictionary.class]?v:@{};}
static NSString *normalizedURL(id value){
    NSString *text=strVal(value);if(!text.length)return nil;
    NSURL *url=[NSURL URLWithString:text];if(!url.scheme.length)return nil;
    return url.isFileURL?[NSURL fileURLWithPath:url.URLByStandardizingPath.path isDirectory:NO].absoluteString:url.absoluteString;
}
static NSString *bookmarkTarget(id bookmark){
    if(![bookmark isKindOfClass:NSData.class])return nil;
    NSURL *resolved=[NSURL URLByResolvingBookmarkData:bookmark options:NSURLBookmarkResolutionWithoutUI|NSURLBookmarkResolutionWithoutMounting relativeToURL:nil bookmarkDataIsStale:nil error:nil];
    return normalizedURL(resolved.absoluteString);
}
static NSString *targetURL(NSDictionary *data){
    return bookmarkTarget(data[@"book"]) ?: normalizedURL(dictVal(data[@"file-data"])[@"_CFURLString"]) ?: normalizedURL(dictVal(data[@"url"])[@"_CFURLString"]);
}
static NSDictionary *preparedPreferences(NSDictionary *preferences,NSMutableDictionary *bookmarks){
    NSMutableDictionary *prepared=[preferences mutableCopy];[bookmarks removeAllObjects];
    for(NSString *region in @[@"persistent-apps",@"recent-apps",@"persistent-others"]){
        NSMutableArray *rows=[NSMutableArray new];
        for(id raw in arrVal(preferences[region])){
            NSDictionary *row=dictVal(raw),*data=dictVal(row[@"tile-data"]);
            if(![data[@"book"] isKindOfClass:NSData.class]){[rows addObject:row];continue;}
            NSString *url=targetURL(data);if(url)bookmarks[url]=data[@"book"];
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
    for(NSString *region in @[@"persistent-apps",@"recent-apps"]){
        if([region isEqual:@"recent-apps"] && [preferences[@"show-recents"] isKindOfClass:NSNumber.class] && ![preferences[@"show-recents"] boolValue])continue;
        NSUInteger index=0;
        for(id raw in arrVal(preferences[region])){
            NSDictionary *row=dictVal(raw),*data=dictVal(row[@"tile-data"]);NSString *type=strVal(row[@"tile-type"]);
            if(![type isEqual:@"trash-tile"]){
                NSString *url=targetURL(data),*bundle=strVal(data[@"bundle-identifier"]);
                if([type isEqual:@"spacer-tile"] || [type isEqual:@"small-spacer-tile"])
                    insert(nil,@"spacer",@"",nil,[region isEqual:@"persistent-apps"],false,[NSString stringWithFormat:@"%@:spacer:%@",region,row[@"GUID"] ?: @(index)]);
                else if(url || bundle.length)
                    insert(url,@"application",strVal(data[@"file-label"]),bundle,[region isEqual:@"persistent-apps"],[region isEqual:@"recent-apps"],[@"bundle:" stringByAppendingString:bundle ?: @""]);
            }
            ++index;
        }
    }
    for(id raw in applications){
        NSDictionary *app=dictVal(raw);NSString *url=normalizedURL(app[@"url"]),*bundle=strVal(app[@"bundleIdentifier"]);
        NSNumber *pid=app[@"pid"];if(![pid isKindOfClass:NSNumber.class] || pid.intValue<=0 || (!url && !bundle.length))continue;
        NSMutableDictionary *item=url?byURL[url]:nil;
        if(!url)for(NSMutableDictionary *cand in items)
            if([cand[@"bundleIdentifier"] isEqual:bundle]){if(item){item=nil;break;}item=cand;}
        if(!item)item=insert(url,@"application",strVal(app[@"label"]),bundle,false,false,[@"bundle:" stringByAppendingString:bundle ?: @""]);
        NSMutableArray *pids=[item[@"pids"] mutableCopy];if(![pids containsObject:pid])[pids addObject:pid];item[@"pids"]=pids;
        bool wasRunning=[item[@"running"] boolValue];
        item[@"running"]=@YES;item[@"active"]=@([item[@"active"] boolValue] || [app[@"active"] boolValue]);
        item[@"hidden"]=@((!wasRunning || [item[@"hidden"] boolValue]) && [app[@"hidden"] boolValue]);
        NSString *badge=strVal(app[@"badge"]);if(badge.length && !item[@"badge"])item[@"badge"]=badge;
    }
    NSUInteger index=0;
    for(id raw in arrVal(preferences[@"persistent-others"])){
        NSDictionary *row=dictVal(raw),*data=dictVal(row[@"tile-data"]);NSString *type=strVal(row[@"tile-type"]),*url=targetURL(data);
        if(![type isEqual:@"trash-tile"]){
            if([type isEqual:@"spacer-tile"] || [type isEqual:@"small-spacer-tile"])
                insert(nil,@"spacer",@"",nil,true,false,[NSString stringWithFormat:@"other:spacer:%@",row[@"GUID"] ?: @(index)]);
            else if(url){
                NSString *role=[type isEqual:@"directory-tile"]?@"directory":([type isEqual:@"url-tile"]?@"url":@"file");
                NSMutableDictionary *item=insert(url,role,strVal(data[@"file-label"]) ?: strVal(data[@"label"]),nil,true,false,@"");
                for(NSString *key in @[@"arrangement",@"displayas",@"showas",@"preferreditemsize"])if([data[key] isKindOfClass:NSNumber.class])item[key]=data[key];
            }
        }
        ++index;
    }
    NSMutableArray *snapshot=[NSMutableArray new];
    for(NSMutableDictionary *item in items){item[@"pids"]=[item[@"pids"] copy];[snapshot addObject:[item copy]];}
    return [snapshot copy];
}
NSDictionary *mak4_dock_preferences(void){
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
    NSMutableDictionary *_subscribers,*_bookmarks;
    NSDictionary *_cachedPreferences,*_resolvedPreferences;
    NSUInteger _revision,_generation;
    NSDictionary<NSNumber *,NSString *> *_badges;
    struct mak4_task_model_state _modelState;
}
- (instancetype)init{if((self=[super init])){_items=@[];_subscribers=[NSMutableDictionary new];}return self;}
- (NSArray<NSDictionary *> *)items{return _items;}
- (NSUInteger)revision{return _revision;}
- (NSDictionary *)readPreferences{return mak4_dock_preferences();}
- (NSArray *)runningApplications{return mak4_dock_applications();}
- (NSRunningApplication *)activeApplication{return NSWorkspace.sharedWorkspace.frontmostApplication;}
- (NSDictionary<NSNumber *,NSString *> *)badges{return _badges ?: @{};}
- (NSDictionary *)itemWithID:(NSString *)identity{for(NSDictionary *c in _items)if([c[@"id"] isEqual:identity])return c;return nil;}
- (NSArray *)snapshot {
    if(_preferencesDirty || !_cachedPreferences){_cachedPreferences=[self readPreferences];_preferencesDirty=NO;_bookmarksDirty=YES;}
    if(_bookmarksDirty || !_resolvedPreferences){if(!_bookmarks)_bookmarks=[NSMutableDictionary new];_resolvedPreferences=preparedPreferences(_cachedPreferences,_bookmarks);_bookmarksDirty=NO;}
    NSArray *applications=[self runningApplications];
    if(_badges.count){
        NSMutableArray *badged=[NSMutableArray arrayWithCapacity:applications.count];
        for(NSDictionary *app in applications){
            NSString *badge=_badges[app[@"pid"]];if(!badge){[badged addObject:app];continue;}
            NSMutableDictionary *copy=[app mutableCopy];copy[@"badge"]=badge;[badged addObject:copy];
        }
        applications=badged;
    }
    return mak4_dock_merge(_resolvedPreferences,applications);
}
- (void)setBadges:(NSDictionary<NSNumber *,NSString *> *)badges{
    NSAssert(NSThread.isMainThread,@"Panel model runs on the main thread");
    if([badges isEqual:_badges])return;_badges=[badges copy];mak4_task_model_changed(&_modelState);[self schedule];
}
- (void)refresh{_preferencesDirty=YES;mak4_task_model_changed(&_modelState);[self publish];}
- (void)publish{
    NSAssert(NSThread.isMainThread,@"Panel model runs on the main thread");
    NSArray *next=nil;if(!mak4_task_model_prepare(&_modelState,self,&next))return;
    _items=next;++_revision;if(self.changed)self.changed(_items,_revision);
    for(id token in [_subscribers.allKeys copy]){void (^cb)(NSArray *,NSUInteger)=_subscribers[token];if(cb)cb(_items,_revision);}
}
- (void)schedule{
    if(!_started || _pending)return;
    _pending=YES;NSUInteger generation=_generation;__weak MAK4DockItems *weak=self;
    dispatch_async(dispatch_get_main_queue(),^{
        MAK4DockItems *owner=weak;if(!owner || owner->_generation!=generation)return;
        owner->_pending=NO;if(owner->_started)[owner publish];
    });
}
- (void)preferencesChanged{_preferencesDirty=YES;mak4_task_model_changed(&_modelState);[self schedule];}
- (BOOL)preferencesFileChanged{
    struct stat current={};stat(_preferencesPath.fileSystemRepresentation,&current);
    BOOL changed=current.st_ino!=_preferencesStat.st_ino || current.st_size!=_preferencesStat.st_size ||
        current.st_mtimespec.tv_sec!=_preferencesStat.st_mtimespec.tv_sec || current.st_mtimespec.tv_nsec!=_preferencesStat.st_mtimespec.tv_nsec ||
        current.st_ctimespec.tv_sec!=_preferencesStat.st_ctimespec.tv_sec || current.st_ctimespec.tv_nsec!=_preferencesStat.st_ctimespec.tv_nsec;
    _preferencesStat=current;return changed;
}
- (id)subscribe:(void (^)(NSArray<NSDictionary *> *,NSUInteger))callback{
    NSAssert(NSThread.isMainThread,@"Panel model runs on the main thread");[self beginObserving];
    NSString *token=NSUUID.UUID.UUIDString;_subscribers[token]=[callback copy];callback(_items,_revision);return token;
}
- (void)unsubscribe:(id)token{
    NSAssert(NSThread.isMainThread,@"Panel model runs on the main thread");
    if(token)[_subscribers removeObjectForKey:token];
    if(!_manualStart && !_subscribers.count)[self endObserving];
}
- (void)start{_manualStart=YES;[self beginObserving];}
- (void)stop{_manualStart=NO;if(!_subscribers.count)[self endObserving];}
- (void)beginObserving{
    NSAssert(NSThread.isMainThread,@"Panel model runs on the main thread");
    if(_started)return;_started=YES;++_generation;
    _workspaceObservers=[NSMutableArray new];__weak MAK4DockItems *weak=self;
    NSNotificationCenter *center=NSWorkspace.sharedWorkspace.notificationCenter;
    for(NSString *name in @[NSWorkspaceDidLaunchApplicationNotification,NSWorkspaceDidTerminateApplicationNotification,NSWorkspaceDidActivateApplicationNotification,NSWorkspaceDidDeactivateApplicationNotification,NSWorkspaceDidHideApplicationNotification,NSWorkspaceDidUnhideApplicationNotification])
        [_workspaceObservers addObject:[center addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){(void)note;
            MAK4DockItems *owner=weak;if(!owner)return;
            if([name isEqual:NSWorkspaceDidLaunchApplicationNotification] || [name isEqual:NSWorkspaceDidTerminateApplicationNotification])owner->_bookmarksDirty=YES;
            mak4_task_model_notice(&owner->_modelState,name);[owner schedule];}]];
    _preferencesObserver=[NSDistributedNotificationCenter.defaultCenter addObserverForName:@"com.apple.dock.prefchanged" object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){(void)note;[weak preferencesChanged];}];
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
- (void)removeObservers{
    for(id token in _workspaceObservers)[NSWorkspace.sharedWorkspace.notificationCenter removeObserver:token];_workspaceObservers=nil;
    if(_preferencesObserver)[NSDistributedNotificationCenter.defaultCenter removeObserver:_preferencesObserver];_preferencesObserver=nil;
    if(_preferencesDirectory){dispatch_source_cancel(_preferencesDirectory);_preferencesDirectory=nil;}
}
- (void)endObserving{
    NSAssert(NSThread.isMainThread,@"Panel model runs on the main thread");
    _started=_pending=NO;++_generation;_cachedPreferences=_resolvedPreferences=nil;_bookmarks=nil;[self removeObservers];
}
- (void)dealloc{[self removeObservers];}
- (void)openItem:(NSString *)identity completion:(void (^)(NSError *))completion{[self performAction:MAK4DockActionOpen item:identity completion:completion];}
- (NSMenu *)contextMenuForItem:(NSString *)identity{
    NSDictionary *item=[self itemWithID:identity];if(!item || [item[@"role"] isEqual:@"spacer"])return nil;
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
    for(NSNumber *pid in item[@"pids"]){
        mach_port_t port=mak4_app_menu_port_for_pid(pid.intValue);
        NSArray *own=port?CFBridgingRelease(mak4_app_menu_copy(port,300)):nil;if(own)[self addAppItems:own to:menu pid:pid];
    }
    if(!running)for(NSMenuItem *entry in mak4_dock_plugin_items(app))[menu addItem:entry];
    NSArray<NSURL *> *recents=mak4_dock_recent_documents(bundle,10);if(recents.count)separate(menu);
    for(NSURL *doc in recents){
        NSMenuItem *entry=add(menu,[NSFileManager.defaultManager displayNameAtPath:doc.path],@"recent",NO,doc);
        NSImage *icon=[[NSWorkspace.sharedWorkspace iconForFile:doc.path] copy];icon.size=NSMakeSize(16,16);entry.image=icon;
    }
    NSMenu *options=[[NSMenu alloc] initWithTitle:@"Options"];options.autoenablesItems=NO;
    if(app){
        add(options,@"Keep in Panel",@"keep",[item[@"persistent"] boolValue],nil);
        add(options,@"Open at Login",@"login",mak4_dock_opens_at_login(app),nil);
        add(options,@"Show in Finder",@"reveal",NO,nil);
    }
    if(bundle.length){
        separate(options);[options addItemWithTitle:@"Assign To" action:nil keyEquivalent:@""].enabled=NO;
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
- (void)addAppItems:(NSArray *)items to:(NSMenu *)menu pid:(NSNumber *)pid{
    for(NSDictionary *item in items){
        if(![item isKindOfClass:NSDictionary.class])continue;
        if([item[@"separator"] boolValue]){[menu addItem:NSMenuItem.separatorItem];continue;}
        NSString *name=strVal(item[@"name"]) ?: @"";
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
- (void)appMenuAction:(NSMenuItem *)sender{
    NSDictionary *payload=sender.representedObject;
    mak4_app_menu_perform(mak4_app_menu_port_for_pid([payload[@"pid"] intValue]),[payload[@"command"] unsignedIntValue],[payload[@"tag"] unsignedLongLongValue]);
}
- (void)contextAction:(NSMenuItem *)sender{
    NSDictionary *payload=sender.representedObject,*item=[self itemWithID:payload[@"id"]];if(!item)return;
    NSString *action=payload[@"action"],*bundle=item[@"bundleIdentifier"];
    NSURL *app=[NSURL URLWithString:item[@"url"] ?: @""];if(!app.isFileURL)app=nil;
    if([action isEqual:@"recent"] && app){[NSWorkspace.sharedWorkspace openURLs:@[payload[@"document"]] withApplicationAtURL:app configuration:NSWorkspaceOpenConfiguration.configuration completionHandler:nil];return;}
    if([action isEqual:@"keep"]){mak4_dock_set_kept(app,bundle,item[@"label"],sender.state!=NSControlStateValueOn);return;}
    if([action isEqual:@"login"]){mak4_dock_set_opens_at_login(app,sender.state!=NSControlStateValueOn);return;}
    if([action isEqual:@"all"]){mak4_dock_set_space_binding(bundle,@"AllSpaces");return;}
    if([action isEqual:@"this"]){NSString *here=mak4_dock_current_space();if(here)mak4_dock_set_space_binding(bundle,here);return;}
    if([action isEqual:@"none"]){mak4_dock_set_space_binding(bundle,nil);return;}
    if([action isEqual:@"open"] || [action isEqual:@"reveal"]){
        [self performAction:[action isEqual:@"reveal"]?MAK4DockActionReveal:MAK4DockActionOpen item:item[@"id"] completion:^(NSError *error){if(error)fprintf(stderr,"Panel action: %s\n",error.localizedDescription.UTF8String);}];return;
    }
    for(NSNumber *pid in item[@"pids"]){
        NSRunningApplication *proc=[NSRunningApplication runningApplicationWithProcessIdentifier:pid.intValue];
        if(!proc || proc.terminated)continue;
        if(item[@"url"] && ![normalizedURL(proc.bundleURL.absoluteString) isEqual:normalizedURL(item[@"url"])])continue;
        if([action isEqual:@"windows"]){mak4_dock_show_all_windows(proc);return;}
        if([action isEqual:@"hide"])[proc hide];
        else if([action isEqual:@"show"]){[proc unhide];[proc activateWithOptions:NSApplicationActivateIgnoringOtherApps];}
        else if([action isEqual:@"quit"] && ![proc.bundleIdentifier isEqual:@"com.apple.finder"])[proc terminate];
    }
}
- (void)performAction:(MAK4DockAction)action item:(NSString *)identity completion:(void (^)(NSError *))completion{
    NSError *(^err)(NSInteger,NSString *)=^(NSInteger code,NSString *msg){return [NSError errorWithDomain:@"mak4.panel" code:code userInfo:@{NSLocalizedDescriptionKey:msg}];};
    NSAssert(NSThread.isMainThread,@"Panel actions run on the main thread");
    if(action!=MAK4DockActionOpen && action!=MAK4DockActionReveal){completion(err(3,@"Unsupported panel action"));return;}
    NSDictionary *item=[self itemWithID:identity];
    if(!item || [item[@"role"] isEqual:@"spacer"]){completion(err(1,@"Panel target is unavailable"));return;}
    NSURL *url=[NSURL URLWithString:bookmarkTarget(_bookmarks[identity]) ?: item[@"url"] ?: @""];
    if(!url){completion(err(2,@"Panel target has no resolved URL"));return;}
    if(action==MAK4DockActionReveal){if(!url.isFileURL){completion(err(4,@"Only file targets can be revealed in Finder"));return;}[self revealURL:url];completion(nil);return;}
    NSWorkspaceOpenConfiguration *configuration=NSWorkspaceOpenConfiguration.configuration;
    configuration.environment=CFBridgingRelease(mak4_launch_environment((__bridge CFDictionaryRef)NSProcessInfo.processInfo.environment));
    configuration.createsNewApplicationInstance=NO;
    if([item[@"role"] isEqual:@"application"]){
        configuration.allowsRunningApplicationSubstitution=NO;
        pid_t fallbackPid=0;
        if([item[@"running"] boolValue] && ![item[@"hidden"] boolValue]){
            int dockRunning=[self nativeDockRunning];
            for(NSNumber *entry in arrVal(item[@"pids"])){
                pid_t pid=[entry intValue];if(pid<=0)continue;
                enum mak4_app_window_state state=[self windowStateForPID:pid];
                if(state==MAK4_APP_WINDOWS_ONSCREEN){fallbackPid=0;break;}
                if(!fallbackPid && mak4_app_needs_window_fallback(dockRunning,state))fallbackPid=pid;
            }
        }
        __weak MAK4DockItems *weak=self;
        [self openApplication:url configuration:configuration completion:^(NSRunningApplication *app,NSError *error){
            pid_t targetPid=app.processIdentifier ?: fallbackPid;
            if(!error && fallbackPid>0 && targetPid>0)dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{[weak presentWindowForPID:targetPid];});
            dispatch_async(dispatch_get_main_queue(),^{completion(error);});
        }];
    }else{
        [self openURL:url configuration:configuration completion:^(NSRunningApplication *app,NSError *error){(void)app;dispatch_async(dispatch_get_main_queue(),^{completion(error);});}];
    }
}
- (int)nativeDockRunning{return [NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.dock"].count>0;}
- (enum mak4_app_window_state)windowStateForPID:(pid_t)pid{return mak4_app_window_state(pid);}
- (void)presentWindowForPID:(pid_t)pid{mak4_app_present_window(pid);}
- (void)revealURL:(NSURL *)url{[NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[url]];}
- (void)openApplication:(NSURL *)url configuration:(NSWorkspaceOpenConfiguration *)cfg completion:(void (^)(NSRunningApplication *,NSError *))completion{[NSWorkspace.sharedWorkspace openApplicationAtURL:url configuration:cfg completionHandler:completion];}
- (void)openURL:(NSURL *)url configuration:(NSWorkspaceOpenConfiguration *)cfg completion:(void (^)(NSRunningApplication *,NSError *))completion{[NSWorkspace.sharedWorkspace openURL:url configuration:cfg completionHandler:completion];}
@end
