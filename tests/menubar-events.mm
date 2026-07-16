#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include "../src/menubar/native-events.hpp"
#include <stdexcept>
static unsigned mouseCount,keyCount;
static bool consume;
static bool mouseEvent(id,NSEvent *event){if(event.eventNumber==17317)++mouseCount;return consume;}
static bool keyEvent(id,NSEvent *event){if(event.keyCode==126)++keyCount;return consume;}
static void require(bool value,const char *message){if(!value)throw std::runtime_error(message);}
int main(){@autoreleasepool{try{
    [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    Class type=objc_getClass("NSMenuTrackingSession");
    Method keyMethod=class_getInstanceMethod(type,sel_registerName("_keyDownEventHandler:"));
    Method mouseMethod=class_getInstanceMethod(type,sel_registerName("_mouseMovedDraggedEventHandler:"));
    IMP keyOriginal=method_getImplementation(keyMethod),mouseOriginal=method_getImplementation(mouseMethod);
    for(unsigned round=0;round<2;++round){
        consume=round!=0;unsigned keys=keyCount,mice=mouseCount;
        NSMenu *menu=[NSMenu new];[menu addItemWithTitle:@"Tracking hook regression" action:nil keyEquivalent:@""];
        require(nativeMenuEvents::install(mouseEvent,keyEvent),"verified native event ABI unavailable");
        NSTimer *key=[NSTimer timerWithTimeInterval:0.03 repeats:NO block:^(NSTimer *){
            // Up stays in the current popup; Right may legitimately dismiss a
            // contextual root before the second event reaches the tracking loop.
            [NSApp postEvent:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:0 context:nil characters:@"\uf700" charactersIgnoringModifiers:@"\uf700" isARepeat:NO keyCode:126] atStart:NO];
        }];
        NSTimer *mouse=[NSTimer timerWithTimeInterval:0.06 repeats:NO block:^(NSTimer *){
            [NSApp postEvent:[NSEvent mouseEventWithType:NSEventTypeMouseMoved location:NSMakePoint(400,400) modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:0 context:nil eventNumber:17317 clickCount:0 pressure:0] atStart:NO];
        }];
        NSTimer *cancel=[NSTimer timerWithTimeInterval:0.12 repeats:NO block:^(NSTimer *){[menu cancelTrackingWithoutAnimation];}];
        for(NSTimer *timer in @[key,mouse,cancel])[NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
        @try{[menu popUpMenuPositioningItem:nil atLocation:NSMakePoint(300,300) inView:nil];}
        @finally{for(NSTimer *timer in @[key,mouse,cancel])[timer invalidate];nativeMenuEvents::remove();}
        if(keyCount!=keys+1 || mouseCount!=mice+1)
            fprintf(stderr,"round=%u consume=%d matched keys=%u mice=%u; total hook keys=%lu mice=%lu\n",round,consume,keyCount-keys,mouseCount-mice,nativeMenuEvents::keyEvents,nativeMenuEvents::mouseEvents);
        require(keyCount==keys+1 && mouseCount==mice+1,"native menu events did not reach scoped callbacks");
        require(method_getImplementation(keyMethod)==keyOriginal && method_getImplementation(mouseMethod)==mouseOriginal,"stock tracking methods not exactly restored");
    }
    puts("PASS: native menu mouse/key events, consume/pass-through callbacks, repeat install and exact restore; no polling or global event tap.");return 0;
}catch(const std::exception &error){nativeMenuEvents::remove();fprintf(stderr,"FAIL: %s\n",error.what());return 1;}}}
