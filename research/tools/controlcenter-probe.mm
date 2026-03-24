// Selected Control Center status-item interaction and window geometry only.
// No app content, network settings, Swift offsets or private callable prototypes.
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include <string>
#include <cstring>
#include <vector>
static NSRunningApplication *previousApp;
static id statusItem(NSWindow *window){
    SEL selector=sel_registerName("statusItem");
    Method method=class_getInstanceMethod(object_getClass(window),selector);
    if(!method || strcmp(method_getTypeEncoding(method),"@16@0:8"))return nil;
    id item=((id(*)(id,SEL))objc_msgSend)(window,selector);
    return [item isKindOfClass:NSStatusItem.class]?item:nil;
}
static NSDictionary *inventory(){
    NSMutableArray *items=[NSMutableArray new],*windows=[NSMutableArray new];
    // AppKit can retain stale/offscreen frames for native status windows. Record
    // WindowServer's actual visibility and bounds alongside those local frames.
    std::vector<const void *> numbers;
    for(NSWindow *window in NSApp.windows)if(window.windowNumber>0)
        numbers.push_back((const void *)(uintptr_t)window.windowNumber);
    NSMutableDictionary *server=[NSMutableDictionary new];
    if(!numbers.empty()){
        CFArrayRef ids=CFArrayCreate(nullptr,numbers.data(),numbers.size(),nullptr);
        NSArray *list=CFBridgingRelease(CGWindowListCreateDescriptionFromArray(ids));CFRelease(ids);
        double primary=NSMaxY(NSScreen.screens.firstObject.frame);
        for(NSDictionary *info in list){
            CGRect bounds{};
            if(!CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)info[(id)kCGWindowBounds],&bounds))continue;
            NSRect frame=NSMakeRect(bounds.origin.x,primary-bounds.origin.y-bounds.size.height,bounds.size.width,bounds.size.height);
            NSString *number=[info[(id)kCGWindowNumber] stringValue];
            server[number]=@{@"frame":NSStringFromRect(frame),@"onScreen":@([info[(id)kCGWindowIsOnscreen] boolValue])};
        }
    }
    for(NSWindow *window in NSApp.windows){
        if(id item=statusItem(window)){
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            NSView *view=[item view] ?: [item button];
#pragma clang diagnostic pop
            [items addObject:@{@"module":[item autosaveName] ?: @"",@"nativeID":@(window.windowNumber),
                @"hostID":@(view.window.windowNumber),@"nativeFrame":NSStringFromRect(window.frame),
                @"sourceFrame":NSStringFromRect([view.window convertRectToScreen:[view convertRect:view.bounds toView:nil]]),
                @"hostFrame":NSStringFromRect(view.window.frame)}];
        }
        if(window.visible)[windows addObject:@{@"id":@(window.windowNumber),@"class":NSStringFromClass(object_getClass(window)),
            @"frame":NSStringFromRect(window.frame),@"level":@(window.level),@"key":@(window.keyWindow),
            @"identifier":window.identifier ?: @""}];
    }
    NSMutableArray *screens=[NSMutableArray new];
    for(NSScreen *screen in NSScreen.screens)[screens addObject:NSStringFromRect(screen.frame)];
    return @{@"items":items,@"windows":windows,@"screens":screens,@"windowServer":server};
}
extern "C" const char *mak4_controlcenter_probe_call(const char *command,const char *argument){
    static std::string reply;
    @autoreleasepool {
        if(!strcmp(command,"click")){
            NSStatusItem *found=nil;
            for(NSWindow *window in NSApp.windows){
                NSStatusItem *item=statusItem(window);
                if([item.autosaveName isEqualToString:[NSString stringWithUTF8String:argument]]){found=item;break;}
            }
            if(!found){reply="ERROR: selected status module not found.\n";return reply.c_str();}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            NSView *view=found.view ?: found.button;
#pragma clang diagnostic pop
            NSPoint point=[view convertPoint:NSMakePoint(NSMidX(view.bounds),NSMidY(view.bounds)) toView:nil];
            if(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier!=getpid())
                previousApp=NSWorkspace.sharedWorkspace.frontmostApplication;
            [NSApp activateIgnoringOtherApps:YES];
            for(NSEventType type:{NSEventTypeLeftMouseDown,NSEventTypeLeftMouseUp})
                [NSApp postEvent:[NSEvent mouseEventWithType:type location:point modifierFlags:0
                    timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:view.window.windowNumber context:nil
                    eventNumber:0 clickCount:1 pressure:1] atStart:NO];
        }else if(!strcmp(command,"dismiss")){
            NSWindow *window=NSApp.keyWindow;
            for(NSEventType type:{NSEventTypeKeyDown,NSEventTypeKeyUp})
                [NSApp postEvent:[NSEvent keyEventWithType:type location:NSZeroPoint modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
                    windowNumber:window.windowNumber context:nil characters:@"\x1b" charactersIgnoringModifiers:@"\x1b" isARepeat:NO keyCode:53] atStart:NO];
            if(previousApp){[previousApp activateWithOptions:0];previousApp=nil;}
        }else if(strcmp(command,"inspect")) {reply="ERROR: unknown probe command.\n";return reply.c_str();}
        NSData *json=[NSJSONSerialization dataWithJSONObject:inventory() options:NSJSONWritingSortedKeys error:nil];
        reply.assign((const char *)json.bytes,json.length);reply+='\n';
    }
    return reply.c_str();
}
#define MAK4_MENU_CONTROL_CALL mak4_controlcenter_probe_call
#include "../../src/menubar/control-port.hpp"
