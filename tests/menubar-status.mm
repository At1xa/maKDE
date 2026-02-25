// Disposable status-surface test: only this process's own status items are rehosted.
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <unistd.h>
#include <chrono>
#include <cstring>
#include <stdexcept>
#include <string>
using Call=const char *(*)(const char *,const char *);
static unsigned actions;
static void (^onOpen)(NSMenu *);
static void require(bool condition,const char *message){if(!condition)throw std::runtime_error(message);}
@interface StatusAction : NSObject<NSMenuDelegate>{
    NSTimer *watchdog; // belongs to the open tracking session only
}
- (void)invoke:(id)sender;
@end
@implementation StatusAction
- (void)invoke:(id)sender{(void)sender;++actions;}
- (void)menuWillOpen:(NSMenu *)menu{
    // Fail-safe so a broken cancel path cannot hang the test.
    __weak NSMenu *weak=menu;
    [watchdog invalidate];
    watchdog=[NSTimer timerWithTimeInterval:3 repeats:NO block:^(NSTimer *ignored){(void)ignored;printf("  watchdog %s mode=%s\n",weak.title.UTF8String,NSRunLoop.currentRunLoop.currentMode.UTF8String);[weak cancelTracking];}];
    [NSRunLoop.mainRunLoop addTimer:watchdog forMode:NSRunLoopCommonModes];
    if(onOpen)onOpen(menu);
}
- (void)menuDidClose:(NSMenu *)menu{(void)menu;[watchdog invalidate];watchdog=nil;}
@end
@interface StatusObserver : NSObject
@end
@implementation StatusObserver
- (void)observeValueForKeyPath:(NSString *)path ofObject:(id)object change:(NSDictionary *)change context:(void *)context{(void)path;(void)object;(void)change;(void)context;}
@end
static void after(unsigned ms,dispatch_block_t block){
    NSTimer *timer=[NSTimer timerWithTimeInterval:ms/1000.0 repeats:NO block:^(NSTimer *ignored){(void)ignored;block();}];
    [NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
}
static void pumpUntil(bool (^done)(void)){
    auto start=std::chrono::steady_clock::now();
    // Dequeues events too, so posted mouse events reach their windows.
    while(!done() && std::chrono::steady_clock::now()-start<std::chrono::seconds(5))
        if(NSEvent *event=[NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate dateWithTimeIntervalSinceNow:0.02] inMode:NSDefaultRunLoopMode dequeue:YES])[NSApp sendEvent:event];
    require(done(),"timed out waiting for run loop work");
}
static void settle(){auto start=std::chrono::steady_clock::now();pumpUntil(^{return std::chrono::steady_clock::now()-start>std::chrono::milliseconds(250);});}
static double since(std::chrono::steady_clock::time_point start){return std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();}
static unsigned long counter(Call call,const char *name){
    std::string reply=call("verify","");auto offset=reply.find(std::string(name)+"=");
    require(offset!=std::string::npos,"missing counters");return std::stoul(reply.substr(offset+strlen(name)+1));
}
static NSUInteger hostCount(){NSUInteger count=0;for(NSWindow *window in NSApp.windows)if([window.identifier isEqual:@"mak4.status-preview"] && window.visible)++count;return count;}
// Our pid's on-screen popup menu window, in Cocoa screen coordinates.
static NSRect popupFrame(){
    NSRect result=NSZeroRect;double primary=NSScreen.screens.firstObject.frame.size.height;
    CFArrayRef list=CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly,kCGNullWindowID);
    for(NSDictionary *info in (__bridge NSArray *)list){
        if([info[(id)kCGWindowOwnerPID] intValue]!=getpid() || [info[(id)kCGWindowLayer] intValue]!=kCGPopUpMenuWindowLevel)continue;
        CGRect bounds;if(!CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)info[(id)kCGWindowBounds],&bounds))continue;
        result=NSMakeRect(bounds.origin.x,primary-bounds.origin.y-bounds.size.height,bounds.size.width,bounds.size.height);
    }
    if(list)CFRelease(list);
    return result;
}
// A window's on-screen WindowServer frame in Cocoa coordinates, empty when it is not on screen.
static NSRect windowBounds(NSWindow *window){
    NSRect result=NSZeroRect;CGWindowID number=(CGWindowID)window.windowNumber;
    CFArrayRef ids=CFArrayCreate(nullptr,(const void **)&number,1,nullptr);
    CFArrayRef list=CGWindowListCreateDescriptionFromArray(ids);CFRelease(ids);
    NSDictionary *info=[(__bridge NSArray *)list firstObject];CGRect bounds;
    if([info[(id)kCGWindowIsOnscreen] boolValue] && CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)info[(id)kCGWindowBounds],&bounds))
        result=NSMakeRect(bounds.origin.x,NSScreen.screens.firstObject.frame.size.height-bounds.origin.y-bounds.size.height,bounds.size.width,bounds.size.height);
    if(list)CFRelease(list);
    return result;
}
static void writeConfig(NSString *directory,NSDictionary *config){
    NSData *data=[NSJSONSerialization dataWithJSONObject:config options:0 error:nil];
    require([data writeToFile:[directory stringByAppendingPathComponent:@"bar.json"] atomically:YES],"config write failed");
}
struct Native {
    __strong NSStatusItem *item;
    __strong NSWindow *window;
    __strong NSView *root;
    Class buttonClass;
    NSRect rootFrame,buttonFrame;
    BOOL posts;
};
static Native capture(NSStatusItem *item){
    Native native{item,item.button.window,item.button.window.contentView,object_getClass(item.button),NSZeroRect,item.button.frame,NO};
    native.rootFrame=native.root.frame;native.posts=native.root.postsFrameChangedNotifications;return native;
}
static void requireNative(const Native &native){
    require(native.window.contentView==native.root,"root not restored to native window");
    require(native.item.button.window==native.window,"button not back in native window");
    require(object_getClass(native.item.button)==native.buttonClass,"button class not restored");
    require(NSEqualRects(native.root.frame,native.rootFrame),"root frame not restored");
    require(NSEqualRects(native.item.button.frame,native.buttonFrame),"button frame changed");
    require(native.root.postsFrameChangedNotifications==native.posts,"frame notifications not restored");
}
// Posts a press and release to the button's window so they go through its normal dispatch.
static void post(NSButton *button,NSEventType down,NSEventType up,NSEventModifierFlags flags){
    NSWindow *window=button.window;NSPoint point=[button convertPoint:NSMakePoint(NSMidX(button.bounds),NSMidY(button.bounds)) toView:nil];
    for(NSEventType type:{down,up})
        [NSApp postEvent:[NSEvent mouseEventWithType:type location:point modifierFlags:flags timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:window.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1] atStart:NO];
}
static void click(NSButton *button,NSEventModifierFlags flags){post(button,NSEventTypeLeftMouseDown,NSEventTypeLeftMouseUp,flags);settle();}
int main(int argc,char **argv){@autoreleasepool{
    setvbuf(stdout,nullptr,_IONBF,0);
    if(argc<3){fputs("usage: menubar-status-test STATUS.dylib SECOND-BUILD.dylib\n",stderr);return 2;}
    [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];[NSApp finishLaunching];
    void *library=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);
    if(!library){fprintf(stderr,"FAIL: %s\n",dlerror());return 1;}
    Call call=(Call)dlsym(library,"mak4_menubar_status_call");
    NSString *directory=[NSTemporaryDirectory() stringByAppendingPathComponent:[NSString stringWithFormat:@"mak4-status-%d",getpid()]];
    [NSFileManager.defaultManager createDirectoryAtPath:directory withIntermediateDirectories:YES attributes:nil error:nil];
    StatusAction *target=[StatusAction new];
    NSStatusItem *menuItem=[NSStatusBar.systemStatusBar statusItemWithLength:48],*actionItem=[NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
    NSStatusItem *customItem=[NSStatusBar.systemStatusBar statusItemWithLength:30];
    menuItem.button.title=@"MAK4";
    NSMenu *menu=[[NSMenu alloc] initWithTitle:@"Status"];[menu addItemWithTitle:@"Rehosted" action:nil keyEquivalent:@""];menu.delegate=target;menuItem.menu=menu;
    actionItem.button.title=@"Act";actionItem.button.target=target;actionItem.button.action=@selector(invoke:);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    customItem.view=[[NSView alloc] initWithFrame:NSMakeRect(0,0,30,22)];
    settle();
    NSView *customView=customItem.view;NSWindow *customWindow=customView.window;
#pragma clang diagnostic pop
    Native menuNative=capture(menuItem),actionNative=capture(actionItem);
    int failures=0;
    auto check=[&](const char *name,auto body){
        try{
            @try{body();printf("PASS: %s\n",name);}
            @catch(NSException *error){printf("FAIL: %s: %s\n",name,error.reason.UTF8String);++failures;}
        }catch(const std::exception &error){printf("FAIL: %s: %s\n",name,error.what());++failures;}
    };
    check("inspection reports native layouts without moving views",[&]{
        std::string reply=call("inspect","");
        require(reply.rfind("PASS:",0)==0 && reply.size()<4096,"inventory exceeds native reply capacity");
        auto start=reply.find('\n');
        NSData *data=[NSData dataWithBytes:reply.data()+start+1 length:reply.size()-start-1];
        NSDictionary *report=[NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
        require([report isKindOfClass:NSDictionary.class] && [report[@"windows"] count]>=3,"invalid inventory JSON");
        requireNative(menuNative);requireNative(actionNative);
        require(hostCount()==0 && customView.window==customWindow,"inspection moved views");
    });
    check("invalid config is rejected without hosting",[&]{
        writeConfig(directory,@{@"edge":@"left"});
        require(!strncmp(call("set",directory.UTF8String),"ERROR",5),"bad edge accepted");
        require(hostCount()==0 && menuItem.button.window==menuNative.window,"rejected config changed views");
    });
    check("concurrent callers keep independent response pointers",[&]{
        dispatch_group_t workers=dispatch_group_create();
        dispatch_semaphore_t ready=dispatch_semaphore_create(0),release=dispatch_semaphore_create(0);
        __block bool stable=false;
        dispatch_group_async(workers,dispatch_get_global_queue(QOS_CLASS_DEFAULT,0),^{@autoreleasepool{
            const char *reply=call("verify","");std::string expected(reply);
            dispatch_semaphore_signal(ready);dispatch_semaphore_wait(release,DISPATCH_TIME_FOREVER);
            stable=std::string(reply)==expected;
        }});
        dispatch_group_async(workers,dispatch_get_global_queue(QOS_CLASS_DEFAULT,0),^{@autoreleasepool{
            dispatch_semaphore_wait(ready,DISPATCH_TIME_FOREVER);
            call("inspect","");dispatch_semaphore_signal(release);
        }});
        pumpUntil(^{return dispatch_group_wait(workers,DISPATCH_TIME_NOW)==0;});
        require(stable,"another caller invalidated the response pointer");
    });
    check("set hosts menu and action items, leaves custom view",[&]{
        writeConfig(directory,@{@"edge":@"bottom",@"height":@40,@"background":@[@0.16,@0.18,@0.2]});
        auto start=std::chrono::steady_clock::now();
        std::string reply=call("set",directory.UTF8String);
        printf("  set: %.2f ms; %s",since(start)*1000,reply.c_str());
        require(reply.find("hosted=2")!=std::string::npos && reply.find("skipped=1")!=std::string::npos,"unexpected host counts");
        require(customView.window==customWindow && customWindow.contentView!=nil,"custom view moved");
        NSWindow *host=menuItem.button.window;NSScreen *screen=host.screen ?: NSScreen.mainScreen;
        require([host.identifier isEqual:@"mak4.status-preview"] && host.visible,"menu button not in visible host");
        require(host.frame.size.height==40 && NSMinY(host.frame)==NSMinY(screen.frame),"host not at bottom edge with 40 pt");
        require(menuNative.root.frame.size.height==24 && menuNative.root.frame.origin.y==8,"native content not centred at 24 pt");
        require(menuNative.window.contentView!=menuNative.root && menuNative.item.button.frame.size.height==menuNative.buttonFrame.size.height,"rehost incomplete");
        require(class_getSuperclass(object_getClass(menuItem.button))==menuNative.buttonClass && [menuItem.button class]==menuNative.buttonClass,"proxy class wrong");
        require(strstr(class_getName(object_getClass(menuItem.button)),"MAK4StatusTest")!=nullptr,"proxy name ignores MAK4_STATUS_CLASS");
        NSWindow *actionHost=actionItem.button.window;
        require(NSMaxX(actionHost.frame)<=NSMinX(host.frame)+0.5 || NSMaxX(host.frame)<=NSMinX(actionHost.frame)+0.5,"hosts overlap");
        // The pass that set ran moved the roots itself; that must not schedule another one.
        unsigned long passes=counter(call,"layouts");settle();
        require(counter(call,"layouts")==passes,"set's own frame changes scheduled another layout");
    });
    check("menu pops from the rehosted button in screen coordinates",[&]{
        __block NSRect popup=NSZeroRect;
        onOpen=^(NSMenu *opened){after(150,^{popup=popupFrame();[opened cancelTrackingWithoutAnimation];});};
        [menuItem.button performClick:nil];onOpen=nil;
        NSRect host=menuItem.button.window.frame;
        NSRect button=[menuItem.button.window convertRectToScreen:[menuItem.button convertRect:menuItem.button.bounds toView:nil]];
        printf("  popup %s, host %s\n",NSStringFromRect(popup).UTF8String,NSStringFromRect(host).UTF8String);
        require(!NSIsEmptyRect(popup),"no popup window");
        // AppKit may shift the popup left to keep it on screen, never off the button's left edge.
        bool clamped=NSMaxX(popup)<=NSMaxX(menuItem.button.window.screen.frame) && NSMinX(popup)<NSMinX(button);
        require(fabs(NSMinY(popup)-NSMaxY(host))<=1 && (fabs(NSMinX(popup)-NSMinX(button))<=1 || clamped),"popup not anchored at host");
        require(counter(call,"presents")==1,"present not counted");
        require(!menuItem.button.highlighted,"highlight left on");
    });
    check("right and left mouse events through the host open the same menu",[&]{
        __block unsigned opens=0;
        onOpen=^(NSMenu *opened){++opens;after(150,^{[opened cancelTrackingWithoutAnimation];});};
        unsigned long presented=counter(call,"presents");
        post(menuItem.button,NSEventTypeRightMouseDown,NSEventTypeRightMouseUp,0);pumpUntil(^{return opens==1;});
        post(menuItem.button,NSEventTypeLeftMouseDown,NSEventTypeLeftMouseUp,0);pumpUntil(^{return opens==2;});
        onOpen=nil;
        require(counter(call,"presents")==presented+2,"presents not counted");
    });
    check("menu-less button keeps its native action",[&]{
        unsigned before=actions;
        [actionItem.button performClick:nil];require(actions==before+1,"performClick action lost");
        click(actionItem.button,0);require(actions==before+2,"mouse-down action lost");
        require(actionItem.button.window!=actionNative.window,"action button left host");
    });
    check("cmd-drag is refused safely on rehosted buttons",[&]{
        unsigned before=actions;
        click(actionItem.button,NSEventModifierFlagCommand);
        [NSApp discardEventsMatchingMask:NSEventMaskAny beforeEvent:nil];
        require(actions==before && counter(call,"unsupported")==1,"cmd-drag not marked unsupported");
    });
    check("length change relayouts once through the frame event",[&]{
        unsigned long before=counter(call,"layouts");CGFloat width=menuNative.root.frame.size.width;
        menuItem.length=80;
        @try{pumpUntil(^{return menuNative.root.frame.size.width==width+32 && menuItem.button.window.frame.size.width==width+32;});}
        @finally{printf("  width %g root %s host %s\n",width,NSStringFromRect(menuNative.root.frame).UTF8String,NSStringFromRect(menuItem.button.window.frame).UTF8String);}
        unsigned long passes=counter(call,"layouts")-before;
        printf("  layout passes for one length change: %lu\n",passes);
        require(passes==1,"layout not coalesced");
        require(menuNative.root.frame.origin.y==8 && menuItem.button.window.frame.size.height==40,"geometry lost after length change");
        unsigned long idle=counter(call,"layouts");settle();
        require(counter(call,"layouts")==idle,"layouts while idle");
        menuItem.length=48;pumpUntil(^{return menuItem.button.window.frame.size.width==width;});
    });
    check("hiding and showing an item follows item.visible without refresh",[&]{
        NSWindow *host=menuItem.button.window,*actionHost=actionItem.button.window;
        unsigned long before=counter(call,"layouts");
        menuItem.visible=NO;pumpUntil(^{return !host.visible;});
        require(counter(call,"layouts")>before && menuItem.button.window==host && actionHost.visible,"hide not followed");
        menuItem.visible=YES;pumpUntil(^{return host.visible;});
        // AppKit may reinsert a shown item elsewhere and WindowServer reflows the others after it.
        settle();unsigned long passes=counter(call,"layouts")-before;
        NSRect menuBounds=windowBounds(menuNative.window),actionBounds=windowBounds(actionNative.window);
        printf("  hide/show: %lu passes; native %s %s, hosts %s %s\n",passes,NSStringFromRect(menuBounds).UTF8String,NSStringFromRect(actionBounds).UTF8String,NSStringFromRect(host.frame).UTF8String,NSStringFromRect(actionHost.frame).UTF8String);
        require(passes>=2 && passes<=6,"visibility changes not coalesced");
        require(NSMaxX(actionHost.frame)<=NSMinX(host.frame)+0.5 || NSMaxX(host.frame)<=NSMinX(actionHost.frame)+0.5,"hosts overlap after show");
        if(!NSIsEmptyRect(menuBounds) && !NSIsEmptyRect(actionBounds))
            require((NSMinX(menuBounds)<NSMinX(actionBounds))==(NSMinX(host.frame)<NSMinX(actionHost.frame)),"hosts not in native order after show");
        unsigned long idle=counter(call,"layouts");settle();
        require(counter(call,"layouts")==idle,"visibility change relayouted while idle");
    });
    check("restore during tracking cancels and closes later",[&]{
        __block NSWindow *host=menuItem.button.window;__block bool restored=false;
        onOpen=^(NSMenu *opened){(void)opened;after(80,^{call("restore","");restored=true;});};
        auto start=std::chrono::steady_clock::now();
        [menuItem.button performClick:nil];onOpen=nil;
        require(restored && since(start)<2,"tracking not cancelled by restore");
        pumpUntil(^{return !host.visible;});
        requireNative(menuNative);requireNative(actionNative);
        require(hostCount()==0 && counter(call,"observers")==0,"restore left hosts or observers");
    });
    check("set during tracking rehosts cleanly",[&]{
        call("set",directory.UTF8String);
        __block std::string reply;
        onOpen=^(NSMenu *opened){(void)opened;after(80,^{printf("  re-set fired\n");reply=call("set",directory.UTF8String);});};
        [menuItem.button performClick:nil];onOpen=nil;
        require(reply.find("hosted=2")!=std::string::npos,"re-set mid-tracking failed");
        pumpUntil(^{return hostCount()==2;});
        require([menuItem.button.window.identifier isEqual:@"mak4.status-preview"],"menu item not rehosted");
    });
    check("top and floating geometry follow bar.json",[&]{
        writeConfig(directory,@{@"edge":@"top",@"height":@32});call("set",directory.UTF8String);
        NSWindow *host=menuItem.button.window;NSScreen *screen=host.screen ?: NSScreen.mainScreen;
        require(NSMaxY(host.frame)==NSMaxY(screen.frame) && host.frame.size.height==32,"top geometry wrong");
        require(menuNative.root.frame.origin.y==4,"root not centred in 32 pt");
        writeConfig(directory,@{@"edge":@"floating",@"height":@40,@"x":@100,@"y":@200,@"width":@600});call("set",directory.UTF8String);
        host=menuItem.button.window;screen=host.screen ?: NSScreen.mainScreen;
        require(NSMinY(host.frame)==NSMinY(screen.frame)+200 && NSMaxX(host.frame)<=NSMinX(screen.frame)+700,"floating geometry wrong");
        __block NSRect popup=NSZeroRect;
        onOpen=^(NSMenu *opened){after(150,^{popup=popupFrame();[opened cancelTrackingWithoutAnimation];});};
        [menuItem.button performClick:nil];onOpen=nil;
        printf("  floating popup %s host %s\n",NSStringFromRect(popup).UTF8String,NSStringFromRect(host.frame).UTF8String);
        require(fabs(NSMinY(popup)-NSMaxY(host.frame))<=1,"floating popup not anchored");
    });
    check("queued work from an old installation does not relayout the new one",[&]{
        [NSNotificationCenter.defaultCenter postNotificationName:NSViewFrameDidChangeNotification object:menuNative.root];
        call("restore","");call("set",directory.UTF8String);
        unsigned long before=counter(call,"layouts");settle();
        require(counter(call,"layouts")-before<=1,"stale installation ran a layout pass");
    });
    check("a nested popup leaves the outer menu cancellable",[&]{
        StatusAction *innerTarget=[StatusAction new];
        NSStatusItem *inner=[NSStatusBar.systemStatusBar statusItemWithLength:36];inner.button.title=@"In";
        NSMenu *innerMenu=[[NSMenu alloc] initWithTitle:@"Inner"];[innerMenu addItemWithTitle:@"Nested" action:nil keyEquivalent:@""];
        innerMenu.delegate=innerTarget;inner.menu=innerMenu;settle();
        call("refresh","");require(counter(call,"hosted")==3,"inner item not hosted");
        // AppKit may refuse the inner popup and return at once; the outer one must still be the
        // tracked menu afterwards.
        __block bool innerOpened=false,restored=false;
        onOpen=^(NSMenu *opened){
            if(opened==innerMenu){innerOpened=true;after(80,^{[opened cancelTrackingWithoutAnimation];});return;}
            after(80,^{[inner.button performClick:nil];call("restore","");restored=true;});
        };
        unsigned long presented=counter(call,"presents");
        auto start=std::chrono::steady_clock::now();
        [menuItem.button performClick:nil];onOpen=nil;
        printf("  nested: %.2f s, inner opened=%d\n",since(start),innerOpened);
        require(restored && counter(call,"presents")==presented+2,"inner present did not run");
        require(since(start)<2,"outer popup not cancelled after the inner one returned");
        settle();
        requireNative(menuNative);requireNative(actionNative);
        require(hostCount()==0 && counter(call,"observers")==0,"nested restore left hosts or observers");
        [NSStatusBar.systemStatusBar removeStatusItem:inner];
        call("set",directory.UTF8String);
    });
    check("a button KVO subclassed while hosted is hosted again after KVO leaves",[&]{
        StatusObserver *observer=[StatusObserver new];
        unsigned long kept=counter(call,"keptClasses");
        [menuItem.button addObserver:observer forKeyPath:@"title" options:0 context:nullptr];
        call("restore","");
        require(counter(call,"keptClasses")==kept+1,"KVO class not kept");
        // KVO's own -class answers our proxy here (known limitation); the view tree is native.
        require(menuItem.button.window==menuNative.window && menuNative.window.contentView==menuNative.root,"KVO button not restored");
        require(class_getSuperclass(class_getSuperclass(object_getClass(menuItem.button)))==menuNative.buttonClass,"KVO class not on the proxy");
        [menuItem.button removeObserver:observer forKeyPath:@"title"];
        std::string reply=call("set",directory.UTF8String);
        require(reply.find("hosted=2")!=std::string::npos,"button left unhostable after KVO");
        call("restore","");
        requireNative(menuNative);
        call("set",directory.UTF8String);
    });
    check("releasing an item without removeStatusItem drops its host",[&]{
        __weak NSStatusItem *weakItem=nil;__weak NSWindow *weakHost=nil;
        unsigned long hosted=counter(call,"hosted");
        @autoreleasepool{
            NSStatusItem *temporary=[NSStatusBar.systemStatusBar statusItemWithLength:36];
            temporary.button.title=@"Tmp";temporary.visible=NO;weakItem=temporary;settle();
            call("refresh","");
            NSWindow *host=temporary.button.window;weakHost=host;
            require(counter(call,"hosted")==hosted+1 && [host.identifier isEqual:@"mak4.status-preview"] && !host.visible,"hidden item not hosted hidden");
            temporary.visible=YES;pumpUntil(^{return host.visible;});
        }
        pumpUntil(^{return weakItem==nil;});
        require(counter(call,"hosted")==hosted && !(weakHost && weakHost.visible),"released item still hosted");
        settle();require(weakHost==nil,"released item's host leaked");
    });
    NSStatusItem *later=nil;
    check("refresh adopts a new item and removal drops it",[&]{
        later=[NSStatusBar.systemStatusBar statusItemWithLength:40];later.button.title=@"New";settle();
        Native laterNative=capture(later);
        require(later.button.window==laterNative.window,"new item adopted without refresh");
        auto start=std::chrono::steady_clock::now();
        std::string reply=call("refresh","");
        printf("  refresh: %.2f ms; %s",since(start)*1000,reply.c_str());
        require(reply.find("hosted=3")!=std::string::npos && [later.button.window.identifier isEqual:@"mak4.status-preview"],"refresh did not host");
        NSWindow *host=later.button.window;
        [NSStatusBar.systemStatusBar removeStatusItem:later];
        require(counter(call,"hosted")==2 && !host.visible,"removed item not dropped");
        require(object_getClass(later.button)==laterNative.buttonClass,"removed button class not restored");
        later=nil;
    });
    check("a second build retires the first",[&]{
        void *second=dlopen(argv[2],RTLD_NOW|RTLD_LOCAL);require(second,"second build failed to load");
        Call next=(Call)dlsym(second,"mak4_menubar_status_call");
        std::string reply=next("set",directory.UTF8String);printf("  second: %s",reply.c_str());
        require(reply.find("hosted=2")!=std::string::npos,"second build did not host");
        require(!strncmp(call("verify",""),"ERROR",5),"first build still live");
        require(strstr(class_getName(object_getClass(menuItem.button)),"MAK4StatusSecond")!=nullptr,"second build proxy missing");
        next("restore","");
        requireNative(menuNative);requireNative(actionNative);
        call("set",directory.UTF8String);
    });
    check("final restore is exact",[&]{
        call("restore","");settle();
        requireNative(menuNative);requireNative(actionNative);
        require(customView.window==customWindow,"custom view moved");
        require(hostCount()==0 && counter(call,"observers")==0,"leftovers after restore");
        require(!strncmp(call("refresh",""),"ERROR",5),"refresh accepted while off");
    });
    [NSStatusBar.systemStatusBar removeStatusItem:menuItem];[NSStatusBar.systemStatusBar removeStatusItem:actionItem];[NSStatusBar.systemStatusBar removeStatusItem:customItem];
    [NSFileManager.defaultManager removeItemAtPath:directory error:nil];
    printf("%s: %d failure(s)\n",failures?"FAIL":"PASS",failures);
    return failures?1:0;
}}
