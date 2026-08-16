// Verify typed native menu-event hooks in a disposable process, without polling.
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <map>
#include <string>
struct Hook {Method method;IMP original;unsigned count=0;};
static std::map<SEL,Hook> hooks;
static BOOL eventHook(id owner,SEL selector,NSEvent *event){
    Hook &hook=hooks.at(selector);++hook.count;
    return ((BOOL(*)(id,SEL,NSEvent *))hook.original)(owner,selector,event);
}
static BOOL arrowHook(id owner,SEL selector){
    Hook &hook=hooks.at(selector);++hook.count;
    return ((BOOL(*)(id,SEL))hook.original)(owner,selector);
}
int main(int argc,char **argv){@autoreleasepool{
    if(argc!=2){fputs("usage: menu-event-probe OUTPUT.json\n",stderr);return 2;}
    [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    Class type=objc_getClass("NSMenuTrackingSession");if(!type){fputs("No native menu tracking class\n",stderr);return 1;}
    for(const char *name:{"_mouseMovedDraggedEventHandler:","_keyDownEventHandler:","_arrowLeftKeyEventHandler","_arrowRightKeyEventHandler"}){
        SEL selector=sel_registerName(name);Method method=class_getInstanceMethod(type,selector);
        if(!method){fprintf(stderr,"Missing %s\n",name);return 1;}
        const char *encoding=method_getTypeEncoding(method);
        if(encoding[0]!='B' || method_getNumberOfArguments(method)!=(strchr(name,':')?3u:2u)){fprintf(stderr,"Unexpected ABI %s %s\n",name,encoding);return 1;}
        hooks.emplace(selector,Hook{method,method_getImplementation(method),0});
        method_setImplementation(method,strchr(name,':')?(IMP)eventHook:(IMP)arrowHook);
    }
    NSMenu *menu=[NSMenu new];NSMenuItem *item=[menu addItemWithTitle:@"Event routing probe" action:nil keyEquivalent:@""];
    item.submenu=[NSMenu new];[item.submenu addItemWithTitle:@"Nested item" action:nil keyEquivalent:@""];
    NSMutableDictionary *report=[NSMutableDictionary new];
    @try{
        NSTimer *key=[NSTimer timerWithTimeInterval:0.05 repeats:NO block:^(NSTimer *ignored){
            (void)ignored;NSEvent *event=[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:0 context:nil characters:@"\uf703" charactersIgnoringModifiers:@"\uf703" isARepeat:NO keyCode:124];
            [NSApp postEvent:event atStart:NO];
        }];
        NSTimer *mouse=[NSTimer timerWithTimeInterval:0.10 repeats:NO block:^(NSTimer *ignored){
            (void)ignored;NSEvent *event=[NSEvent mouseEventWithType:NSEventTypeMouseMoved location:NSMakePoint(400,400) modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:0 context:nil eventNumber:1 clickCount:0 pressure:0];
            [NSApp postEvent:event atStart:NO];
        }];
        NSTimer *cancel=[NSTimer timerWithTimeInterval:0.20 repeats:NO block:^(NSTimer *ignored){(void)ignored;[menu cancelTrackingWithoutAnimation];}];
        for(NSTimer *timer in @[key,mouse,cancel])[NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
        [menu popUpMenuPositioningItem:nil atLocation:NSMakePoint(300,300) inView:nil];
        for(NSTimer *timer in @[key,mouse,cancel])[timer invalidate];
    }@catch(NSException *error){report[@"exception"]=error.reason ?: error.name;}
    @finally{
        for(auto &[selector,hook]:hooks){report[NSStringFromSelector(selector)]=@(hook.count);method_setImplementation(hook.method,hook.original);}
    }
    NSData *data=[NSJSONSerialization dataWithJSONObject:report options:NSJSONWritingPrettyPrinted|NSJSONWritingSortedKeys error:nil];
    if(![data writeToFile:[NSString stringWithUTF8String:argv[1]] atomically:YES])return 1;
    printf("Menu event probe: key=%u mouse=%u; original methods restored.\n",hooks.at(sel_registerName("_keyDownEventHandler:")).count,hooks.at(sel_registerName("_mouseMovedDraggedEventHandler:")).count);
    return report[@"exception"]?1:0;
}}
