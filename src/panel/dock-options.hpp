#pragma once
// The Dock's per-app options, kept in the same places the Dock keeps them, so the panel's
// task menu and the Dock agree: recent documents (each app's shared file list), login items,
// Space bindings (com.apple.spaces app-bindings) and kept apps (com.apple.dock persistent-apps).
#import <AppKit/AppKit.h>
#import <CoreServices/CoreServices.h>
#include <dlfcn.h>

namespace { namespace dockOptions {
// Each app's recent documents, newest first: the shared file list archive of bookmarks.
inline NSArray<NSURL *> *recentDocuments(NSString *bundle,NSUInteger limit){
    if(!bundle.length)return @[];
    NSString *path=[NSString stringWithFormat:@"%@/Library/Application Support/com.apple.sharedfilelist/com.apple.LSSharedFileList.ApplicationRecentDocuments/%@.sfl3",
        NSHomeDirectory(),bundle.lowercaseString];
    NSData *data=[NSData dataWithContentsOfFile:path];if(!data)return @[];
    NSSet *classes=[NSSet setWithObjects:NSDictionary.class,NSArray.class,NSString.class,NSData.class,NSNumber.class,NSUUID.class,nil];
    NSDictionary *root=[NSKeyedUnarchiver unarchivedObjectOfClasses:classes fromData:data error:nil];
    NSArray *items=[root isKindOfClass:NSDictionary.class] && [root[@"items"] isKindOfClass:NSArray.class]?root[@"items"]:@[];
    NSMutableArray<NSURL *> *urls=[NSMutableArray new];
    for(NSDictionary *item in items){
        if(urls.count>=limit)break;
        if(![item isKindOfClass:NSDictionary.class] || ![item[@"Bookmark"] isKindOfClass:NSData.class] || [item[@"visibility"] intValue])continue;
        NSURL *url=[NSURL URLByResolvingBookmarkData:item[@"Bookmark"] options:NSURLBookmarkResolutionWithoutUI|NSURLBookmarkResolutionWithoutMounting relativeToURL:nil bookmarkDataIsStale:nil error:nil];
        if(url.isFileURL && [NSFileManager.defaultManager fileExistsAtPath:url.path])[urls addObject:url];
    }
    return urls;
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
// The session login items the Dock's Open at Login uses (kLSSharedFileListSessionLoginItems).
inline LSSharedFileListItemRef loginItem(LSSharedFileListRef list,NSURL *app,NSArray **keep){
    UInt32 seed=0;NSArray *items=CFBridgingRelease(LSSharedFileListCopySnapshot(list,&seed));*keep=items;
    for(id item in items){
        CFURLRef url=LSSharedFileListItemCopyResolvedURL((__bridge LSSharedFileListItemRef)item,kLSSharedFileListNoUserInteraction|kLSSharedFileListDoNotMountVolumes,nullptr);
        bool same=url && [[(__bridge NSURL *)url URLByStandardizingPath] isEqual:[app URLByStandardizingPath]];
        if(url)CFRelease(url);
        if(same)return (__bridge LSSharedFileListItemRef)item;
    }
    return nullptr;
}
inline bool opensAtLogin(NSURL *app){
    LSSharedFileListRef list=LSSharedFileListCreate(nullptr,kLSSharedFileListSessionLoginItems,nullptr);if(!list)return false;
    NSArray *keep=nil;bool found=app && loginItem(list,app,&keep);CFRelease(list);return found;
}
inline void setOpensAtLogin(NSURL *app,bool on){
    LSSharedFileListRef list=app?LSSharedFileListCreate(nullptr,kLSSharedFileListSessionLoginItems,nullptr):nullptr;if(!list)return;
    NSArray *keep=nil;LSSharedFileListItemRef existing=loginItem(list,app,&keep);
    if(on && !existing){
        LSSharedFileListItemRef added=LSSharedFileListInsertItemURL(list,kLSSharedFileListItemLast,nullptr,nullptr,(__bridge CFURLRef)app,nullptr,nullptr);
        if(added)CFRelease(added);
    }else if(!on && existing)LSSharedFileListItemRemove(list,existing);
    CFRelease(list);
}
#pragma clang diagnostic pop

// Assign To: app-bindings maps the lowercased bundle identifier to AllSpaces or a Space UUID.
inline NSString *currentSpace(){
    using Connection=int (*)();using Copy=CFArrayRef (*)(int);
    static auto connection=(Connection)dlsym(RTLD_DEFAULT,"SLSMainConnectionID");
    static auto copy=(Copy)dlsym(RTLD_DEFAULT,"SLSCopyManagedDisplaySpaces");
    if(!connection || !copy)return nil;
    NSArray *displays=CFBridgingRelease(copy(connection()));
    NSScreen *main=NSScreen.mainScreen;NSString *wanted=nil;
    if(main){CFUUIDRef uuid=CGDisplayCreateUUIDFromDisplayID([main.deviceDescription[@"NSScreenNumber"] unsignedIntValue]);
        if(uuid){wanted=CFBridgingRelease(CFUUIDCreateString(nullptr,uuid));CFRelease(uuid);}}
    for(NSDictionary *display in displays){
        if(![display isKindOfClass:NSDictionary.class])continue;
        if(wanted && displays.count>1 && ![display[@"Display Identifier"] isEqual:wanted] && ![display[@"Display Identifier"] isEqual:@"Main"])continue;
        id uuid=[display[@"Current Space"] isKindOfClass:NSDictionary.class]?display[@"Current Space"][@"uuid"]:nil;
        if([uuid isKindOfClass:NSString.class])return uuid;
    }
    return nil;
}
inline NSString *binding(NSString *bundle){
    if(!bundle.length)return nil;
    NSDictionary *bindings=CFBridgingRelease(CFPreferencesCopyAppValue(CFSTR("app-bindings"),CFSTR("com.apple.spaces")));
    id value=[bindings isKindOfClass:NSDictionary.class]?bindings[bundle.lowercaseString]:nil;
    return [value isKindOfClass:NSString.class]?value:nil;
}
// value: AllSpaces, a Space UUID, or nil for None.
inline void setBinding(NSString *bundle,NSString *value){
    if(!bundle.length)return;
    NSDictionary *old=CFBridgingRelease(CFPreferencesCopyAppValue(CFSTR("app-bindings"),CFSTR("com.apple.spaces")));
    NSMutableDictionary *bindings=[old isKindOfClass:NSDictionary.class]?[old mutableCopy]:[NSMutableDictionary new];
    if(value)bindings[bundle.lowercaseString]=value;else [bindings removeObjectForKey:bundle.lowercaseString];
    CFPreferencesSetAppValue(CFSTR("app-bindings"),(__bridge CFDictionaryRef)bindings,CFSTR("com.apple.spaces"));
    CFPreferencesAppSynchronize(CFSTR("com.apple.spaces"));
}

// Keep in Panel: a file tile in com.apple.dock persistent-apps, as the Dock writes it.
inline bool sameTile(NSDictionary *row,NSURL *app,NSString *bundle){
    NSDictionary *data=[row isKindOfClass:NSDictionary.class] && [row[@"tile-data"] isKindOfClass:NSDictionary.class]?row[@"tile-data"]:nil;
    if(bundle.length && [data[@"bundle-identifier"] isEqual:bundle])return true;
    id file=[data[@"file-data"] isKindOfClass:NSDictionary.class]?data[@"file-data"][@"_CFURLString"]:nil;
    NSURL *url=[file isKindOfClass:NSString.class]?[NSURL URLWithString:file]:nil;
    return url.isFileURL && app && [url.URLByStandardizingPath.path isEqual:app.URLByStandardizingPath.path];
}
inline void setKept(NSURL *app,NSString *bundle,NSString *label,bool keep){
    if(!app)return;
    CFPreferencesAppSynchronize(CFSTR("com.apple.dock"));
    NSArray *old=CFBridgingRelease(CFPreferencesCopyAppValue(CFSTR("persistent-apps"),CFSTR("com.apple.dock")));
    NSMutableArray *rows=[old isKindOfClass:NSArray.class]?[old mutableCopy]:[NSMutableArray new];
    NSUInteger found=[rows indexOfObjectPassingTest:^BOOL(id row,NSUInteger,BOOL *){return sameTile(row,app,bundle);}];
    if(keep && found==NSNotFound){
        NSMutableDictionary *data=[@{@"file-data":@{@"_CFURLString":app.absoluteString,@"_CFURLStringType":@15},@"file-label":label ?: app.URLByDeletingPathExtension.lastPathComponent,@"file-type":@41} mutableCopy];
        if(bundle.length)data[@"bundle-identifier"]=bundle;
        if(NSData *book=[app bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:nil])data[@"book"]=book;
        [rows addObject:@{@"GUID":@(arc4random()),@"tile-data":data,@"tile-type":@"file-tile"}];
    }else if(!keep && found!=NSNotFound)[rows removeObjectAtIndex:found];
    else return;
    CFPreferencesSetAppValue(CFSTR("persistent-apps"),(__bridge CFArrayRef)rows,CFSTR("com.apple.dock"));
    CFPreferencesAppSynchronize(CFSTR("com.apple.dock"));
    [NSDistributedNotificationCenter.defaultCenter postNotificationName:@"com.apple.dock.prefchanged" object:nil userInfo:nil deliverImmediately:YES];
}

// A closed app's menu comes from its dock tile plug-in (the app's NSDockTilePlugIn bundle), as
// the Dock's dock-extra service loads it. A plug-in reads its menu once it has a dock tile.
inline NSArray<NSMenuItem *> *pluginItems(NSURL *app){
    static NSMutableDictionary<NSString *,id<NSDockTilePlugIn>> *plugins;
    NSBundle *bundle=app?[NSBundle bundleWithURL:app]:nil;
    NSString *name=[bundle.infoDictionary[@"NSDockTilePlugIn"] isKindOfClass:NSString.class]?bundle.infoDictionary[@"NSDockTilePlugIn"]:nil;
    if(!name.length)return @[];
    if(!plugins)plugins=[NSMutableDictionary new];
    id<NSDockTilePlugIn> plugin=plugins[app.path];
    if(!plugin){
        NSBundle *code=[NSBundle bundleWithURL:[bundle.builtInPlugInsURL URLByAppendingPathComponent:name]];
        Class type=[code load]?code.principalClass:Nil;
        if(![type conformsToProtocol:@protocol(NSDockTilePlugIn)])return @[];
        plugin=[type new];[plugin setDockTile:NSApp.dockTile];plugins[app.path]=plugin;
    }
    NSMenu *menu=[plugin respondsToSelector:@selector(dockMenu)]?[plugin dockMenu]:nil;
    NSMutableArray<NSMenuItem *> *items=[NSMutableArray new];
    for(NSMenuItem *item in menu.itemArray)[items addObject:[item copy]];
    return items;
}
// Show All Windows: the app's windows in Mission Control, which the Dock starts for the front app.
inline void showAllWindows(NSRunningApplication *app){
    using Send=void (*)(CFStringRef,int);
    static auto send=(Send)dlsym(RTLD_DEFAULT,"CoreDockSendNotification");
    if(!send || !app)return;
    [app activateWithOptions:NSApplicationActivateIgnoringOtherApps];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)(.15*NSEC_PER_SEC)),dispatch_get_main_queue(),^{send(CFSTR("com.apple.expose.front.awake"),0);});
}
}}
