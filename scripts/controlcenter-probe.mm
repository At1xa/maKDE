// Selected Control Center status-item interaction and window geometry only.
// No app content, network settings, Swift offsets or private callable prototypes.
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include <string>
#include <cstring>
#include <vector>
#include "../src/menubar/status-activation.h"
static NSRunningApplication *previousApp;
static NSDictionary *viewTree(NSView *view){
    NSMutableArray *children=[NSMutableArray new];
    for(NSView *child in view.subviews)[children addObject:viewTree(child)];
    return @{@"class":NSStringFromClass(object_getClass(view)),@"frame":NSStringFromRect(view.frame),
        @"alpha":@(view.alphaValue),@"layer":view.layer?NSStringFromClass(view.layer.class):@"",
        @"layerOpacity":@(view.layer?view.layer.opacity:1),
        @"children":children};
}
static id statusItem(NSWindow *window){
    SEL selector=sel_registerName("statusItem");
    Method method=class_getInstanceMethod(object_getClass(window),selector);
    if(!method || strcmp(method_getTypeEncoding(method),"@16@0:8"))return nil;
    id item=((id(*)(id,SEL))objc_msgSend)(window,selector);
    return [item isKindOfClass:NSStatusItem.class]?item:nil;
}
static NSDictionary *inventory(){
    static struct mak4_status_activation activation = {};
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
                @"hostFrame":NSStringFromRect(view.window.frame),@"tree":viewTree(view.window.contentView),
                @"nativeActionReady":@(mak4_status_activation_ready(&activation, item)),@"actionImageAdmitted":@(activation.base!=0)}];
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
        if(!strcmp(command,"click") || !strcmp(command,"native-press")){
            NSStatusItem *found=nil;
            for(NSWindow *window in NSApp.windows){
                NSStatusItem *item=statusItem(window);
                if([item.autosaveName isEqualToString:[NSString stringWithUTF8String:argument]]){found=item;break;}
            }
            if(!found){reply="ERROR: selected status module not found.\n";return reply.c_str();}
            if(!strcmp(command,"native-press")){
                struct mak4_status_activation bridge = {};
                if(!mak4_status_activation_ready(&bridge, found)){reply="ERROR: native action bridge not admitted.\n";return reply.c_str();}
                if(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier!=getpid())previousApp=NSWorkspace.sharedWorkspace.frontmostApplication;
                [NSApp activateIgnoringOtherApps:YES];
                NSView *source=[found view];
                NSPoint point=[source convertPoint:NSMakePoint(NSMidX(source.bounds),NSMidY(source.bounds)) toView:nil];
                NSEvent *previous=NSApp.currentEvent;
                NSEvent *press=[NSEvent mouseEventWithType:NSEventTypeLeftMouseDown location:point modifierFlags:0
                    timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:source.window.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1];
                SEL setter=sel_registerName("_setCurrentEvent:");Method method=class_getInstanceMethod(NSApplication.class,setter);
                if(!method || strcmp(method_getTypeEncoding(method),"v24@0:8@16")){reply="ERROR: currentEvent setter not admitted.\n";return reply.c_str();}
                ((void(*)(id,SEL,id))objc_msgSend)(NSApp,setter,press);
                mak4_status_activation_admit(&bridge);
                void *module=nullptr,*coordinator=nullptr;uintptr_t before=0,after=0;
                memcpy(&module,(const char *)(__bridge const void *)found+bridge.module_offset,sizeof module);
                memcpy(&coordinator,(void *)(bridge.base+0x6dcae8),sizeof coordinator);
                if(coordinator)memcpy(&before,(char *)coordinator+0x30,sizeof before);
                bool activated=mak4_status_activation_press(&bridge, found);
                NSEvent *release=[NSEvent mouseEventWithType:NSEventTypeLeftMouseUp location:point modifierFlags:0
                    timestamp:press.timestamp+.03 windowNumber:source.window.windowNumber context:nil eventNumber:1 clickCount:1 pressure:0];
                ((void(*)(id,SEL,id))objc_msgSend)(NSApp,setter,release);
                activated=mak4_status_activation_press(&bridge, found) && activated;
                using Refresh=void __attribute__((swiftcall))(void *__attribute__((swift_context)));
                const uint32_t refreshSignature[]={0xd503237f,0xa9bb67fa,0xa9015ff8,0xa90257f6};
                if(!memcmp((void *)(bridge.base+0x34f220),refreshSignature,sizeof refreshSignature)){
                    auto refresh=(Refresh *)ptrauth_sign_unauthenticated((void *)(bridge.base+0x34f220),ptrauth_key_function_pointer,0);
                    refresh((__bridge void *)found);
                }
                if(coordinator)memcpy(&after,(char *)coordinator+0x30,sizeof after);
                void *popover=nullptr;Ivar popoverIvar=class_getInstanceVariable(object_getClass(found),"popover");
                if(popoverIvar)memcpy(&popover,(const char *)(__bridge const void *)found+ivar_getOffset(popoverIvar),sizeof popover);
                ((void(*)(id,SEL,id))objc_msgSend)(NSApp,setter,previous);
                if(!activated){reply="ERROR: native action bridge not admitted.\n";return reply.c_str();}
                NSMutableDictionary *result=[inventory() mutableCopy];
                result[@"action"]=@{@"moduleClass":@(object_getClassName((__bridge id)module)),
                    @"coordinatorClass":@(object_getClassName((__bridge id)coordinator)),@"presenterBefore":@(before),@"presenterAfter":@(after),@"eventType":@(press.type),
                    @"popoverClass":popover?@(object_getClassName((__bridge id)popover)):@"none"};
                NSData *json=[NSJSONSerialization dataWithJSONObject:result options:NSJSONWritingSortedKeys error:nil];
                reply.assign((const char *)json.bytes,json.length);reply+='\n';return reply.c_str();
            }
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
        }else if(!strcmp(command,"theme")){
            // Four seconds from now, the solid fills and chameleon layer directly above each
            // window's outermost material backdrop take the panel's 70% background; reports
            // the layers changed, then again what they hold one second later.
            NSString *path=[NSTemporaryDirectory() stringByAppendingPathComponent:@"mak4-theme.txt"];
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW,4*NSEC_PER_SEC),dispatch_get_main_queue(),^{
                NSMutableArray<CALayer *> *changed=[NSMutableArray new];
                CGColorRef fill=CGColorCreateSRGB(0.16,0.18,0.20,1);
                for(NSWindow *window in NSApp.windows){
                    if(!window.visible||!window.contentView.layer)continue;
                    NSMutableArray<CALayer *> *queue=[NSMutableArray arrayWithObject:window.contentView.layer];
                    while(queue.count){
                        CALayer *layer=queue.firstObject;[queue removeObjectAtIndex:0];
                        NSArray<CALayer *> *children=layer.sublayers;
                        // A material: exactly a backdrop, one solid fill, and the chameleon layer.
                        bool material=children.count==3&&[children[0] isKindOfClass:NSClassFromString(@"CABackdropLayer")]&&
                            children[1].backgroundColor&&!children[1].sublayers.count&&[children[2] isKindOfClass:NSClassFromString(@"CAChameleonLayer")];
                        if(material){
                            children[1].backgroundColor=fill;children[1].opacity=0.7;children[2].opacity=0;
                            [changed addObjectsFromArray:@[children[1],children[2]]];
                            break;
                        }
                        [queue addObjectsFromArray:children?:@[]];
                    }
                }
                CGColorRelease(fill);
                NSMutableString *out=[NSMutableString new];
                for(CALayer *c in changed)[out appendFormat:@"set %@ opacity %.2f fill %@\n",NSStringFromClass(c.class),c.opacity,c.backgroundColor?[NSColor colorWithCGColor:c.backgroundColor]:@"none"];
                dispatch_after(dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC),dispatch_get_main_queue(),^{
                    for(CALayer *c in changed)[out appendFormat:@"later %@ opacity %.2f fill %@\n",NSStringFromClass(c.class),c.opacity,c.backgroundColor?[NSColor colorWithCGColor:c.backgroundColor]:@"none"];
                    [out writeToFile:path atomically:YES encoding:NSUTF8StringEncoding error:nil];
                });
            });
            reply=path.UTF8String;reply+='\n';return reply.c_str();
        }else if(!strcmp(command,"layers")){
            // Each visible window's layer tree two seconds from now, written to this process's
            // temporary directory: class, frame, opacity, fill, compositing filter, and a
            // backdrop's group, scale and filters with their inputs.
            NSString *path=[NSTemporaryDirectory() stringByAppendingPathComponent:@"mak4-layers.txt"];
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW,2*NSEC_PER_SEC),dispatch_get_main_queue(),^{
                NSMutableString *out=[NSMutableString new];
                __block __weak void (^weakWalk)(CALayer *,int);
                void (^walk)(CALayer *,int)=^(CALayer *layer,int depth){
                    [out appendFormat:@"%*s%@ %@ opacity %.2f",depth*2,"",NSStringFromClass(layer.class),NSStringFromRect(layer.frame),layer.opacity];
                    if(layer.hidden)[out appendString:@" hidden"];
                    if(layer.backgroundColor)[out appendFormat:@" fill %@",[NSColor colorWithCGColor:layer.backgroundColor]];
                    if(layer.compositingFilter)[out appendFormat:@" compositing %@",[layer.compositingFilter description]];
                    if([layer isKindOfClass:NSClassFromString(@"CABackdropLayer")])
                        [out appendFormat:@" group %@ scale %@",[layer valueForKey:@"groupName"],[layer valueForKey:@"scale"]];
                    for(id f in layer.filters){
                        [out appendFormat:@"\n%*s  filter %@",depth*2,"",[f valueForKey:@"type"]];
                        for(NSString *key in @[@"inputRadius",@"inputAmount",@"inputColorMatrix",@"inputNormalizeEdges",@"inputHardEdges"]){
                            id v=nil;@try{v=[f valueForKey:key];}@catch(id){}
                            if(v)[out appendFormat:@" %@=%@",key,v];
                        }
                    }
                    [out appendString:@"\n"];
                    for(CALayer *child in layer.sublayers)weakWalk(child,depth+1);
                };
                weakWalk=walk;
                for(NSWindow *window in NSApp.windows){
                    if(!window.visible||!window.contentView.layer)continue;
                    [out appendFormat:@"window %@ %@ level %ld\n",NSStringFromClass(window.class),NSStringFromRect(window.frame),(long)window.level];
                    CALayer *root=window.contentView.layer;
                    while(root.superlayer)root=root.superlayer;
                    walk(root,1);
                }
                [out writeToFile:path atomically:YES encoding:NSUTF8StringEncoding error:nil];
            });
            reply=path.UTF8String;reply+='\n';return reply.c_str();
        }else if(strcmp(command,"inspect")) {reply="ERROR: unknown probe command.\n";return reply.c_str();}
        NSData *json=[NSJSONSerialization dataWithJSONObject:inventory() options:NSJSONWritingSortedKeys error:nil];
        reply.assign((const char *)json.bytes,json.length);reply+='\n';
    }
    return reply.c_str();
}
#include "../src/menubar/menu-control.h"
__attribute__((constructor)) static void listen_control(void){
    CFMessagePortRef port=mak4_menu_control_listen((const void *)&listen_control,mak4_controlcenter_probe_call);
    if(port)CFRelease(port);
}
