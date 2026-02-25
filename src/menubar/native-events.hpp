// macOS 14.5 AppKit menu events, verified by runtime encodings and menu-event-probe.
// Install only while our popup tracks; no idle hook, timers or global event taps.
#pragma once
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <initializer_list>
namespace { namespace nativeMenuEvents {
using Callback=bool (*)(id,NSEvent *);
struct Saved {Method method=nullptr;IMP original=nullptr,replacement=nullptr;};
Saved mouseMethod,keyMethod;
Callback onMouse=nullptr,onKey=nullptr;
bool active=false;
unsigned long mouseEvents=0,keyEvents=0;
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
bool valid(Method method){
    if(!method || method_getNumberOfArguments(method)!=3)return false;
    char result[16],argument[16];method_getReturnType(method,result,sizeof result);method_getArgumentType(method,2,argument,sizeof argument);
    return result[0]=='B' && argument[0]=='@';
}
void remove(){
    active=false;onMouse=nullptr;onKey=nullptr;
    for(Saved *saved:{&mouseMethod,&keyMethod})
        if(saved->method && method_getImplementation(saved->method)==saved->replacement)
            method_setImplementation(saved->method,saved->original);
    // Keep originals valid for any already-running callback or retained hook chain.
}
bool install(Callback mouseCallback,Callback keyCallback){
    Class type=objc_getClass("NSMenuTrackingSession");
    Method mouseEntry=class_getInstanceMethod(type,sel_registerName("_mouseMovedDraggedEventHandler:"));
    Method keyEntry=class_getInstanceMethod(type,sel_registerName("_keyDownEventHandler:"));
    if(!valid(mouseEntry) || !valid(keyEntry))return false;
    if(!active){
        mouseMethod={mouseEntry,method_getImplementation(mouseEntry),(IMP)mouse};
        keyMethod={keyEntry,method_getImplementation(keyEntry),(IMP)key};
        method_setImplementation(mouseEntry,(IMP)mouse);method_setImplementation(keyEntry,(IMP)key);
    }
    onMouse=mouseCallback;onKey=keyCallback;active=true;return true;
}
} }
