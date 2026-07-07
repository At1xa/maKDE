#pragma once
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>
#include <dlfcn.h>
#include <unistd.h>

namespace remoteSurface {
inline bool suppress(NSWindow *window) {
    using Connection=int (*)();using Tags=int (*)(int,int,uint64_t *,int);
    static auto connection=(Connection)dlsym(RTLD_DEFAULT,"SLSMainConnectionID");
    static auto tags=(Tags)dlsym(RTLD_DEFAULT,"SLSSetWindowTags");
    if(!connection || !tags)return false;
    uint64_t bits[2]={1ull<<61,0};
    return !tags(connection(),(int)window.windowNumber,bits,64);
}
// The part of a source window that takes clicks, in window-local points; WindowServer
// passes clicks elsewhere in the window to the window below.
inline bool eventShape(NSWindow *window,NSRect local) {
    using Connection=int (*)();using Shape=int (*)(int,int,void *);
    using Region=int (*)(const CGRect *,void **);using Release=int (*)(void *);
    static auto connection=(Connection)dlsym(RTLD_DEFAULT,"SLSMainConnectionID");
    static auto shape=(Shape)dlsym(RTLD_DEFAULT,"SLSSetWindowEventShape");
    static auto region=(Region)dlsym(RTLD_DEFAULT,"CGSNewRegionWithRect");
    static auto release=(Release)dlsym(RTLD_DEFAULT,"CGSReleaseRegion");
    void *made=nullptr;
    if(!connection || !shape || !region || !release || region(&local,&made) || !made)return false;
    bool ok=!shape(connection(),(int)window.windowNumber,made);
    release(made);return ok;
}
inline NSString *encode(id value) {
    NSData *data=[NSJSONSerialization dataWithJSONObject:value options:0 error:nil];
    return data?[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding]:nil;
}
inline id decode(NSString *text) {
    if(![text isKindOfClass:NSString.class])return nil;
    return [NSJSONSerialization JSONObjectWithData:[text dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil];
}
inline NSRect placement(pid_t pid,NSInteger window) {
    CFMessagePortRef host=CFMessagePortCreateRemote(nullptr,CFSTR("org.mak4.panel.host"));
    if(!host)return NSZeroRect;
    NSData *data=[NSJSONSerialization dataWithJSONObject:@{@"pid":@(pid),@"window":@(window)} options:0 error:nil];
    CFDataRef reply=nullptr;
    SInt32 result=CFMessagePortSendRequest(host,5,(__bridge CFDataRef)data,.01,.02,kCFRunLoopDefaultMode,&reply);
    CFRelease(host);
    NSRect frame=NSZeroRect;
    if(result==kCFMessagePortSuccess && reply)
        frame=NSRectFromString([[NSString alloc] initWithData:(__bridge NSData *)reply encoding:NSUTF8StringEncoding]);
    if(reply)CFRelease(reply);
    return frame;
}
inline void publish(NSString *kind,NSString *message) {
    CFMessagePortRef host=CFMessagePortCreateRemote(nullptr,CFSTR("org.mak4.panel.host"));
    if(host){
        NSData *bytes=[encode(@{@"kind":kind,@"message":message}) dataUsingEncoding:NSUTF8StringEncoding];
        auto result=CFMessagePortSendRequest(host,4,(__bridge CFDataRef)bytes,.01,0,nullptr,nullptr);
        CFRelease(host);
        if(result==kCFMessagePortSuccess)return;
    }
    NSString *name=[kind isEqual:@"tray"]?@"org.mak4.panel.tray-surfaces":@"org.mak4.panel.menu-surfaces";
    [NSDistributedNotificationCenter.defaultCenter postNotificationName:name object:message userInfo:nil deliverImmediately:YES];
}
inline uint32_t context(NSWindow *window) {
    window.contentView.wantsLayer=YES;
    if(!window.visible)[window orderFrontRegardless];
    SEL visible=sel_registerName("_setOcclusionStateIsVisible:");
    if(![window respondsToSelector:visible])return 0;
    ((void(*)(id,SEL,BOOL))objc_msgSend)(window,visible,YES);
    [window.contentView displayIfNeeded];[CATransaction flush];
    id context=[window.contentView.layer valueForKey:@"context"];
    return [[context valueForKey:@"contextId"] unsignedIntValue];
}
// The control port of the image this is compiled into (menuControl::name). Runtimes
// load from content-hashed copies, so only the runtime itself knows the name.
static inline NSString *ownPort() {
    Dl_info image{};
    if(!dladdr((void *)&ownPort,&image) || !image.dli_fname)return @"";
    NSString *stem=@(image.dli_fname).lastPathComponent;
    if([stem hasSuffix:@".dylib"])stem=[stem substringToIndex:stem.length-6];
    return [NSString stringWithFormat:@"org.mak4.menu.%@.%d",stem,getpid()];
}
// No reply: a mouse-down may enter the owner's tracking loop until mouse-up.
inline bool send(NSString *name,NSDictionary *event) {
    if(!name.length)return false;
    CFMessagePortRef port=CFMessagePortCreateRemote(nullptr,(__bridge CFStringRef)name);
    if(!port)return false;
    NSData *argument=[NSJSONSerialization dataWithJSONObject:event options:0 error:nil];
    NSMutableData *bytes=[NSMutableData dataWithBytes:"remote-event\0" length:13];
    [bytes appendData:argument];[bytes appendBytes:"\0" length:1];
    auto result=CFMessagePortSendRequest(port,0,(__bridge CFDataRef)bytes,0.01,0,nullptr,nullptr);
    CFRelease(port);return result==kCFMessagePortSuccess;
}
inline bool layout(NSString *name,NSArray *frames) {
    if(!name.length)return false;
    CFMessagePortRef port=CFMessagePortCreateRemote(nullptr,(__bridge CFStringRef)name);
    if(!port)return false;
    NSData *argument=[encode(frames) dataUsingEncoding:NSUTF8StringEncoding];
    NSMutableData *bytes=[NSMutableData dataWithBytes:"remote-layout\0" length:14];
    [bytes appendData:argument];[bytes appendBytes:"\0" length:1];
    auto result=CFMessagePortSendRequest(port,0,(__bridge CFDataRef)bytes,0,0,nullptr,nullptr);
    CFRelease(port);return result==kCFMessagePortSuccess;
}
inline bool press(NSDictionary *data) {
    NSEventType type=(NSEventType)[data[@"type"] unsignedIntegerValue];
    return type==NSEventTypeLeftMouseDown || type==NSEventTypeRightMouseDown;
}
// A press outside an open menu reaches both the tracking owner, which dismisses
// the menu, and the panel host, which forwards it. Posted into that loop, the
// forwarded press would only dismiss it again, so presses wait until the loop
// unwinds. Releases and drags still go in: custom controls track gestures there.
inline bool tracking() {
    CFStringRef mode=CFRunLoopCopyCurrentMode(CFRunLoopGetMain());
    bool result=mode && CFEqual(mode,(__bridge CFStringRef)NSEventTrackingRunLoopMode);
    if(mode)CFRelease(mode);
    return result;
}
inline void afterTracking(dispatch_block_t block) {
    CFRunLoopPerformBlock(CFRunLoopGetMain(),kCFRunLoopDefaultMode,block);
    CFRunLoopWakeUp(CFRunLoopGetMain());
}
inline void postEvent(NSWindow *window,NSDictionary *data) {
    NSEventType type=(NSEventType)[data[@"type"] unsignedIntegerValue];
    if(type!=NSEventTypeLeftMouseDown && type!=NSEventTypeLeftMouseUp && type!=NSEventTypeLeftMouseDragged &&
       type!=NSEventTypeRightMouseDown && type!=NSEventTypeRightMouseUp && type!=NSEventTypeRightMouseDragged && type!=NSEventTypeMouseMoved)return;
    NSEvent *event=[NSEvent mouseEventWithType:type location:NSMakePoint([data[@"x"] doubleValue],[data[@"y"] doubleValue])
        modifierFlags:[data[@"flags"] unsignedIntegerValue] timestamp:[data[@"time"] doubleValue]
        windowNumber:window.windowNumber context:nil eventNumber:[data[@"number"] integerValue]
        clickCount:[data[@"clicks"] integerValue] pressure:[data[@"pressure"] doubleValue]];
    [NSApp postEvent:event atStart:NO];
}
}
