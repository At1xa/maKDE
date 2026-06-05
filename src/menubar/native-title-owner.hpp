#pragma once
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <cstring>
#include <initializer_list>

namespace { namespace nativeTitles {
// AppKit 14.5: DisplayWindow owns four title replicants. _removeAllReplicants
// releases them and unregisters their representation; _ensureReplicantWindows
// is the lazy producer (including the replicantWindows getter). Leave menu
// models, tracking, presentation bounds and fullscreen reveal services intact.
bool active=false;
Method producer=nullptr;
IMP original=nullptr;
NSHashTable *hosts;
unsigned long blocked=0,retired=0;
bool matchingAppKit(IMP implementation){
    Dl_info info{};if(!implementation || !dladdr((void *)implementation,&info))return false;
    auto header=static_cast<const mach_header_64 *>(info.dli_fbase);
    if(!header || header->magic!=MH_MAGIC_64)return false;
    const uint8_t expected[]={0x61,0xf7,0x10,0xbe,0x91,0x32,0x3c,0xc2,0x88,0x3d,0x06,0x63,0x65,0xfb,0xa1,0xad};
    const char *cursor=(const char *)(header+1),*end=cursor+header->sizeofcmds;
    for(uint32_t i=0;i<header->ncmds && cursor+sizeof(load_command)<=end;++i){
        auto command=reinterpret_cast<const load_command *>(cursor);
        if(command->cmdsize<sizeof(load_command) || command->cmdsize>size_t(end-cursor))return false;
        if(command->cmd==LC_UUID && command->cmdsize>=sizeof(uuid_command))
            return !memcmp(reinterpret_cast<const uuid_command *>(command)->uuid,expected,sizeof expected);
        cursor+=command->cmdsize;
    }
    return false;
}
Method method(Class type,const char *name,const char *encoding,bool meta=false){
    Method result=type?(meta?class_getClassMethod(type,sel_registerName(name)):class_getInstanceMethod(type,sel_registerName(name))):nullptr;
    return result && !strcmp(method_getTypeEncoding(result),encoding) && matchingAppKit(method_getImplementation(result))?result:nullptr;
}
id ivar(id owner,const char *name){
    Ivar field=owner?class_getInstanceVariable(object_getClass(owner),name):nullptr;
    return field && ivar_getTypeEncoding(field)[0]=='@'?object_getIvar(owner,field):nil;
}
void perform(id owner,const char *name){((void(*)(id,SEL))objc_msgSend)(owner,sel_registerName(name));}
NSMutableSet *allHosts(){
    NSMutableSet *result=[NSMutableSet setWithArray:hosts.allObjects ?: @[]];
    Class manager=objc_getClass("NSMenuBarWindowManager");
    if(!method(manager,"shared","@16@0:8",true))return result;
    id owner=((id(*)(id,SEL))objc_msgSend)(manager,sel_registerName("shared"));
    id byDisplay=ivar(owner,"_windowsByDisplay");
    if([byDisplay isKindOfClass:NSDictionary.class])[result addObjectsFromArray:[byDisplay allValues]];
    if(id main=ivar(owner,"_mainWindow"))[result addObject:main];
    return result;
}
void ensure(id host,SEL selector){
    if(active){[hosts addObject:host];++blocked;return;}
    ((void(*)(id,SEL))original)(host,selector);
}
void retire(id host){
    [hosts addObject:host];
    id windows=ivar(host,"_replicantWindows");
    if([windows isKindOfClass:NSArray.class])retired+=[windows count];
    perform(host,"_removeAllReplicants");
}
// Preflight may encounter a previous mak4 generation's producer hook.
bool admitted(bool producerMayBeHooked=false){
    if(active)return true;
    Class type=objc_getClass("NSMenuBarDisplayWindow");
    Method entry=producerMayBeHooked?class_getInstanceMethod(type,sel_registerName("_ensureReplicantWindows")):method(type,"_ensureReplicantWindows","v16@0:8");
    if(!entry || strcmp(method_getTypeEncoding(entry),"v16@0:8") || !method(type,"_removeAllReplicants","v16@0:8") ||
       !method(type,"_reconfigDisplay","v16@0:8") || !method(type,"_applyFrameToReplicants","v16@0:8") ||
       !method(type,"replicantWindows","@16@0:8") ||
       !method(objc_getClass("NSMenuBarImpl"),"layoutAllMenuBarsImmediately:","v20@0:8B16") ||
       !method(objc_getClass("NSMenuBarPresentationInstance"),"menuBarImpl","@16@0:8",true) ||
       !method(objc_getClass("NSMenuBarWindowManager"),"shared","@16@0:8",true))return false;
    return true;
}
bool start(){
    if(active)return true;
    if(!admitted())return false;
    Method entry=method(objc_getClass("NSMenuBarDisplayWindow"),"_ensureReplicantWindows","v16@0:8");
    hosts=[NSHashTable weakObjectsHashTable];
    producer=entry;original=method_getImplementation(entry);active=true;
    method_setImplementation(entry,(IMP)ensure);
    for(id host in allHosts())retire(host);
    return true;
}
NSUInteger windowCount(){
    NSUInteger count=0;
    for(id host in allHosts()){
        id windows=ivar(host,"_replicantWindows");
        if([windows isKindOfClass:NSArray.class])count+=[windows count];
    }
    return count;
}
void refreshHeights(){
    Class presentation=objc_getClass("NSMenuBarPresentationInstance");
    Class configuration=objc_getClass("NSCGSDisplayConfiguration");
    Class screens=objc_getClass("_NSScreenConfiguration");
    Method lookup=method(presentation,"_activeInstanceOnDisplay:space:ignoringFullScreenSpaces:","@32@0:8I16Q20B28",true);
    Method update=method(configuration,"updateAndNotifyIfNeeded","v16@0:8",true);
    Method invalidate=method(screens,"invalidateConfigurationForReason:","v24@0:8Q16",true);
    Method calculate=method(presentation,"_calcBounds","v16@0:8");
    Method layout=method(presentation,"_setBoundsAndUpdateResolution","v16@0:8");
    Ivar activeHeight=class_getInstanceVariable(presentation,"_activeMenuBarHeight");
    Ivar cachedHeight=class_getInstanceVariable(presentation,"_cachedActiveMenuBarHeight");
    auto height=(int(*)(uint32_t,int32_t *))dlsym(RTLD_DEFAULT,"SLSGetDisplayMenubarHeight");
    if(!lookup || !update || !invalidate || !calculate || !layout || !height || !activeHeight || !cachedHeight ||
       strcmp(ivar_getTypeEncoding(activeHeight),"d") || strcmp(ivar_getTypeEncoding(cachedHeight),"d"))return;
    perform(configuration,"updateAndNotifyIfNeeded");
    NSMutableSet *refreshed=[NSMutableSet new];
    for(NSScreen *screen in NSScreen.screens){
        uint32_t display=[screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];int32_t current=0;
        if(height(display,&current) || current<=0)continue;
        for(BOOL fullscreen:{NO,YES}){
            id instance=((id(*)(id,SEL,uint32_t,uint64_t,BOOL))objc_msgSend)(presentation,method_getName(lookup),display,0,fullscreen);
            if(!instance || [refreshed containsObject:instance])continue;
            [refreshed addObject:instance];
            // AppKit retains the last shown height across display changes (0x184a80a64).
            for(Ivar field:{activeHeight,cachedHeight}){
                auto value=(double *)((char *)(__bridge void *)instance+ivar_getOffset(field));
                if(*value>0)*value=current;
            }
        }
    }
    ((void(*)(id,SEL,NSUInteger))objc_msgSend)(screens,method_getName(invalidate),1);
    for(id instance in refreshed){
        perform(instance,"_calcBounds");
        perform(instance,"_setBoundsAndUpdateResolution");
    }
}
void restore(){
    if(!active)return;
    refreshHeights();
    active=false;
    if(producer && method_getImplementation(producer)==(IMP)ensure)
        method_setImplementation(producer,original);
    // Rebuild from the current menu and current displays, never a stale view tree.
    for(id host in allHosts()){
        perform(host,"_reconfigDisplay");
        perform(host,"_ensureReplicantWindows");
        perform(host,"_applyFrameToReplicants");
    }
    Class presentation=objc_getClass("NSMenuBarPresentationInstance");
    id impl=((id(*)(id,SEL))objc_msgSend)(presentation,sel_registerName("menuBarImpl"));
    // Native layout republishes the new window IDs through _setServerBounds.
    ((void(*)(id,SEL,BOOL))objc_msgSend)(impl,sel_registerName("layoutAllMenuBarsImmediately:"),YES);
    hosts=nil;
}
} }
