// macOS 14.5 AppKit menu events, verified by runtime encodings and menu-event-probe.
// Install only while our popup tracks; no idle hook, timers or global event taps.
#pragma once
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <initializer_list>
#include <cstring>
namespace { namespace nativeMenuEvents {
using Callback=bool (*)(id,NSEvent *);
struct Saved {Method method=nullptr;IMP original=nullptr,replacement=nullptr;};
Saved mouseMethod,keyMethod,downMethod,beginMethod,cancelMethod,cancelPlainMethod;
Callback onMouse=nullptr,onKey=nullptr;
Callback onDown=nullptr;
void (*onBegin)(id)=nullptr;
bool (*onCancel)(id)=nullptr;
bool canceling=false;
bool active=false;
unsigned long mouseEvents=0,keyEvents=0;
void begin(id owner,SEL selector){
    IMP original=beginMethod.original;
    ((void(*)(id,SEL))original)(owner,selector);
    if(active && onBegin)onBegin(owner);
}
void cancel(id owner,SEL selector){
    IMP original=(selector==sel_registerName("cancelTracking")?cancelPlainMethod:cancelMethod).original;
    bool handled=false;
    if(active && onCancel && !canceling){
        canceling=true;@try{handled=onCancel(owner);}@finally{canceling=false;}
    }
    if(!handled)((void(*)(id,SEL))original)(owner,selector);
}
inline void cancelPresentation(NSMenu *menu){
    if(active && cancelMethod.original)((void(*)(id,SEL))cancelMethod.original)(menu,@selector(cancelTrackingWithoutAnimation));
    else [menu cancelTrackingWithoutAnimation];
}
BOOL mouse(id owner,SEL selector,NSEvent *event){
    // Preserve the original pointer before a callback can restore this hook.
    IMP original=mouseMethod.original;++mouseEvents;
    if(active && onMouse && onMouse(owner,event))return YES;
    return ((BOOL (*)(id,SEL,NSEvent *))original)(owner,selector,event);
}
BOOL key(id owner,SEL selector,NSEvent *event){
    IMP original=keyMethod.original;++keyEvents;
    if(active && onKey && onKey(owner,event))return YES;
    return ((BOOL (*)(id,SEL,NSEvent *))original)(owner,selector,event);
}
BOOL down(id owner,SEL selector,NSEvent *event){
    IMP original=downMethod.original;
    if(active && onDown && onDown(owner,event))return YES;
    return ((BOOL(*)(id,SEL,NSEvent *))original)(owner,selector,event);
}
bool valid(Method method){
    if(!method || method_getNumberOfArguments(method)!=3)return false;
    char result[16],argument[16];method_getReturnType(method,result,sizeof result);method_getArgumentType(method,2,argument,sizeof argument);
    return result[0]=='B' && argument[0]=='@';
}
void remove(){
    active=false;onMouse=nullptr;onKey=nullptr;onDown=nullptr;onBegin=nullptr;onCancel=nullptr;
    for(Saved *saved:{&mouseMethod,&keyMethod,&downMethod,&beginMethod,&cancelMethod,&cancelPlainMethod})
        if(saved->method && method_getImplementation(saved->method)==saved->replacement)
            method_setImplementation(saved->method,saved->original);
    // Keep originals valid for any already-running callback or retained hook chain.
}
bool install(Callback mouseCallback,Callback keyCallback,void (*beginCallback)(id)=nullptr,bool (*cancelCallback)(id)=nullptr,Callback downCallback=nullptr){
    Class type=objc_getClass("NSMenuTrackingSession");
    Method mouseEntry=class_getInstanceMethod(type,sel_registerName("_mouseMovedDraggedEventHandler:"));
    Method keyEntry=class_getInstanceMethod(type,sel_registerName("_keyDownEventHandler:"));
    Method beginEntry=class_getInstanceMethod(type,sel_registerName("beginTrackingSession"));
    Class contextType=objc_getClass("NSContextMenuTrackingSession");
    Method downEntry=class_getInstanceMethod(contextType ?: type,sel_registerName("_mouseDownEventHandler:"));
    if(!valid(mouseEntry) || !valid(keyEntry))return false;
    if(downCallback && !valid(downEntry))return false;
    if(beginCallback && (!beginEntry || strcmp(method_getTypeEncoding(beginEntry),"v16@0:8")))return false;
    Method cancelEntry=class_getInstanceMethod(NSMenu.class,sel_registerName("cancelTrackingWithoutAnimation"));
    Method plainEntry=class_getInstanceMethod(NSMenu.class,sel_registerName("cancelTracking"));
    if(cancelCallback && (!cancelEntry || !plainEntry || strcmp(method_getTypeEncoding(cancelEntry),"v16@0:8") || strcmp(method_getTypeEncoding(plainEntry),"v16@0:8")))return false;
    if(!active){
        mouseMethod={mouseEntry,method_getImplementation(mouseEntry),(IMP)mouse};
        keyMethod={keyEntry,method_getImplementation(keyEntry),(IMP)key};
        method_setImplementation(mouseEntry,(IMP)mouse);method_setImplementation(keyEntry,(IMP)key);
        if(downCallback){downMethod={downEntry,method_getImplementation(downEntry),(IMP)down};method_setImplementation(downEntry,(IMP)down);}
        if(beginCallback){beginMethod={beginEntry,method_getImplementation(beginEntry),(IMP)begin};method_setImplementation(beginEntry,(IMP)begin);}
        if(cancelCallback){
            cancelMethod={cancelEntry,method_getImplementation(cancelEntry),(IMP)cancel};
            cancelPlainMethod={plainEntry,method_getImplementation(plainEntry),(IMP)cancel};
            method_setImplementation(cancelEntry,(IMP)cancel);method_setImplementation(plainEntry,(IMP)cancel);
        }
    }
    onMouse=mouseCallback;onKey=keyCallback;onDown=downCallback;onBegin=beginCallback;onCancel=cancelCallback;active=true;return true;
}
} }
