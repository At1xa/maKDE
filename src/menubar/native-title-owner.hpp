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
void restore(){
    if(!active)return;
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
