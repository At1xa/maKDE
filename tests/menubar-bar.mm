#import <AppKit/AppKit.h>
#import <CoreText/CoreText.h>
#import <objc/message.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
using Call=const char *(*)(const char *,const char *);
static unsigned actions,willSend,didSend;
static __weak id actionSender;
static NSMutableArray<NSString *> *opened;
static NSMutableArray<NSString *> *closed;
static void (^onOpen)(NSMenu *);
static void require(bool condition,const char *message){if(!condition)throw std::runtime_error(message);}
static void unsupportedRetirement(id,SEL){throw std::runtime_error("unadmitted retirement method was invoked");}
struct CursorRestore {
    CGPoint saved;
    CursorRestore(){CGEventRef event=CGEventCreate(nullptr);saved=CGEventGetLocation(event);CFRelease(event);CGWarpMouseCursorPosition(CGPointMake(700,450));}
    ~CursorRestore(){CGWarpMouseCursorPosition(saved);}
};
@interface BarAction : NSObject<NSMenuDelegate>
@property NSMapTable<NSMenu *,NSTimer *> *watchdogs;
- (void)invoke:(id)sender;
@end
static __weak BarAction *watchdogOwner;
@implementation BarAction
- (void)invoke:(id)sender{actionSender=sender;++actions;}
- (void)menuWillOpen:(NSMenu *)menu{
    printf("  open %s mode=%s\n",menu.title.UTF8String,NSRunLoop.currentRunLoop.currentMode.UTF8String);
    [opened addObject:menu.title];
    // Fail-safe so a broken cancel path cannot hang the test.
    __weak NSMenu *weak=menu;
    if(!self.watchdogs)self.watchdogs=[NSMapTable weakToStrongObjectsMapTable];
    [[self.watchdogs objectForKey:menu] invalidate];
    NSTimer *timer=[NSTimer timerWithTimeInterval:3 repeats:NO block:^(NSTimer *ignored){(void)ignored;printf("  watchdog %s\n",weak.title.UTF8String);[weak cancelTracking];}];
    [self.watchdogs setObject:timer forKey:menu];[NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
    if(onOpen)onOpen(menu);
}
- (void)menuDidClose:(NSMenu *)menu{[closed addObject:menu.title];printf("  close %s\n",menu.title.UTF8String);[[self.watchdogs objectForKey:menu] invalidate];[self.watchdogs removeObjectForKey:menu];}
@end
@interface LazyBarAction : BarAction
@property NSMenu *expectedMenu;
@property BOOL originalIdentities;
@end
@implementation LazyBarAction
- (NSInteger)numberOfItemsInMenu:(NSMenu *)menu{self.originalIdentities=self.originalIdentities && menu==self.expectedMenu;return 2;}
- (BOOL)menu:(NSMenu *)menu updateItem:(NSMenuItem *)item atIndex:(NSInteger)index shouldCancel:(BOOL)cancel{
    (void)cancel;self.originalIdentities=self.originalIdentities && menu==self.expectedMenu && [menu itemAtIndex:index]==item;
    item.title=index?@"Second lazy action":@"First lazy action";item.target=self;item.action=@selector(invoke:);return YES;
}
@end
static void after(unsigned ms,dispatch_block_t block){
    NSTimer *timer=[NSTimer timerWithTimeInterval:ms/1000.0 repeats:NO block:^(NSTimer *ignored){(void)ignored;block();}];
    [NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
}
static void pump(){CFRunLoopRunInMode(kCFRunLoopDefaultMode,0,true);}
static void pumpUntil(bool (^done)(void)){
    auto start=std::chrono::steady_clock::now();
    while(!done() && std::chrono::steady_clock::now()-start<std::chrono::seconds(5))
        if(NSEvent *event=[NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate dateWithTimeIntervalSinceNow:.02] inMode:NSDefaultRunLoopMode dequeue:YES])[NSApp sendEvent:event];
    require(done(),"timed out waiting for run loop work");
}
static double since(std::chrono::steady_clock::time_point start){return std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();}
static NSPanel *panel(){
    for(NSWindow *window in NSApp.windows)if([window.identifier isEqual:@"mak4.menu-preview"])return (NSPanel *)window;
    return nil;
}
static NSUInteger panelCount(){NSUInteger count=0;for(NSWindow *window in NSApp.windows)if([window.identifier isEqual:@"mak4.menu-preview"])++count;return count;}
// Plasma's content inset: min(spacingAtMinSize, fixed margin + smallSpacing), fixed 0 without assets.
static CGFloat contentInset(int thickness,int fixedLeft=0){return (CGFloat)std::min(std::max(1,thickness-22)/2,fixedLeft+4);}
static void invoke(NSView *view,NSUInteger index){
    @try{((void(*)(id,SEL,NSUInteger))objc_msgSend)(view,sel_registerName("invoke:"),index);}
    @finally{
        // Native outside-click dismissal can finish tracking without sending
        // menuDidClose to the submenu delegate. Never let an old watchdog cancel
        // the next invocation of that same menu.
        for(NSTimer *timer in watchdogOwner.watchdogs.objectEnumerator)[timer invalidate];
        [watchdogOwner.watchdogs removeAllObjects];
    }
}
static NSData *pixels(NSView *view,double scale){
    size_t width=ceil(view.bounds.size.width*scale),height=ceil(view.bounds.size.height*scale);
    CGColorSpaceRef space=CGColorSpaceCreateDeviceRGB();
    CGContextRef context=CGBitmapContextCreate(nullptr,width,height,8,width*4,space,kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(space);require(context,"bitmap failed");CGContextScaleCTM(context,scale,scale);
    NSGraphicsContext *old=NSGraphicsContext.currentContext;
    NSGraphicsContext.currentContext=[NSGraphicsContext graphicsContextWithCGContext:context flipped:NO];
    [view drawRect:view.bounds];
    NSGraphicsContext.currentContext=old;
    NSData *data=[NSData dataWithBytes:CGBitmapContextGetData(context) length:width*height*4];CGContextRelease(context);return data;
}
// True when any pixel in bitmap columns [from,to) was drawn (alpha non-zero).
static bool inkInColumns(NSData *data,size_t width,size_t height,size_t from,size_t to){
    const unsigned char *bytes=(const unsigned char *)data.bytes;
    for(size_t y=0;y<height;y++)for(size_t x=from;x<to && x<width;x++)if(bytes[(y*width+x)*4+3])return true;
    return false;
}
static unsigned long counter(Call call,const char *name){
    std::string reply=call("verify","");auto offset=reply.find(std::string(name)+"=");
    require(offset!=std::string::npos,"missing counters");return std::stoul(reply.substr(offset+strlen(name)+1));
}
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
// Opens entry index, measures the popup while it tracks and returns its frame.
static NSRect measure(NSView *view,NSUInteger index){
    __block NSRect frame=NSZeroRect;
    onOpen=^(NSMenu *menu){after(250,^{frame=popupFrame();[menu cancelTracking];});};
    // AppKit finishes a cancelled popup's teardown on the next run-loop pass; reopening the same
    // NSMenu before that leaves a session that ignores cancelTracking. Real opens arrive via events.
    pump();invoke(view,index);onOpen=nil;
    require(!NSIsEmptyRect(frame),"popup window not found on screen");
    return frame;
}
// A copy of the dylib whose generated class names differ, standing in for a later build.
static std::string variant(const char *path,const char *tag){
    std::ifstream in(path,std::ios::binary);std::string bytes((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
    const std::string prefix="MAK4BarView_";unsigned patched=0;
    for(size_t at=bytes.find(prefix);at!=std::string::npos;at=bytes.find(prefix,at+1))
        if(at+prefix.size()+16<=bytes.size() && isxdigit((unsigned char)bytes[at+prefix.size()])){bytes.replace(at+prefix.size(),2,tag);++patched;}
    require(patched>0,"dylib class names not found");
    std::string out=std::string(NSTemporaryDirectory().UTF8String)+"mak4-bar-"+tag+"-"+std::to_string(getpid())+".dylib";
    std::ofstream(out,std::ios::binary).write(bytes.data(),(std::streamsize)bytes.size());
    require(system(("codesign --force --sign - '"+out+"' >/dev/null 2>&1").c_str())==0,"variant codesign failed");
    return out;
}
static Call load(const std::string &path){
    void *image=dlopen(path.c_str(),RTLD_NOW|RTLD_GLOBAL);require(image,dlerror());
    Call call=(Call)dlsym(image,"mak4_menubar_bar_call");require(call,"entry missing");return call;
}
int main(int argc,char **argv){@autoreleasepool{try{
    setvbuf(stdout,nullptr,_IONBF,0);
    require(argc==2,"usage: menubar-bar-test DYLIB");[NSApplication sharedApplication];
    CursorRestore cursor;
    [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    opened=[NSMutableArray new];
    closed=[NSMutableArray new];
    [NSNotificationCenter.defaultCenter addObserverForName:NSMenuWillSendActionNotification object:nil queue:nil usingBlock:^(NSNotification *){++willSend;}];
    [NSNotificationCenter.defaultCenter addObserverForName:NSMenuDidSendActionNotification object:nil queue:nil usingBlock:^(NSNotification *){++didSend;}];
    NSMenu *main=[NSMenu new];main.autoenablesItems=NO;BarAction *target=[BarAction new];
    watchdogOwner=target;
    NSMenuItem *app=[main addItemWithTitle:@"Application" action:nil keyEquivalent:@""];
    app.submenu=[[NSMenu alloc] initWithTitle:@"Application"];app.submenu.delegate=target;
    for(NSString *title in @[@"About",@"Settings…",@"Quit"])[app.submenu addItemWithTitle:title action:nil keyEquivalent:@""];
    NSMenuItem *item=[main addItemWithTitle:@"File" action:@selector(invoke:) keyEquivalent:@"f"];item.target=target;
    NSMenuItem *edit=[main addItemWithTitle:@"Edit" action:nil keyEquivalent:@""];
    edit.submenu=[[NSMenu alloc] initWithTitle:@"Edit"];edit.submenu.delegate=target;
    for(NSString *title in @[@"Undo",@"Redo",@"Cut",@"Copy",@"Paste"])[edit.submenu addItemWithTitle:title action:nil keyEquivalent:@""];
    NSApp.mainMenu=main;
    void *image=dlopen(argv[1],RTLD_NOW|RTLD_GLOBAL);require(image,dlerror());
    Call call=(Call)dlsym(image,"mak4_menubar_bar_call");require(call,"entry missing");
    // One worker keeps its response while another command is delivered on the main queue.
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
        call("unknown","");dispatch_semaphore_signal(release);
    }});
    pumpUntil(^{return dispatch_group_wait(workers,DISPATCH_TIME_NOW)==0;});
    require(stable,"another caller invalidated the response pointer");
    NSString *directory=[NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
    [NSFileManager.defaultManager createDirectoryAtPath:directory withIntermediateDirectories:YES attributes:nil error:nil];
    auto setWith=[&](Call entry,NSDictionary *configuration){
        NSData *data=[NSJSONSerialization dataWithJSONObject:configuration options:0 error:nil];
        [data writeToFile:[directory stringByAppendingPathComponent:@"bar.json"] atomically:YES];
        require(!strncmp(entry("set",directory.UTF8String),"PASS:",5),"set failed");
    };
    auto set=[&](NSDictionary *configuration){setWith(call,configuration);};
    auto post=[](NSString *name){[NSNotificationCenter.defaultCenter postNotificationName:name object:NSApp];};
    const unsigned long screens=NSScreen.screens.count;

    // Geometry and cached drawing.
    set(@{@"location":@"top",@"thickness":@10});
    require(panel().frame.size.height==20,"thickness below 20 not clamped to 20");
    set(@{@"location":@"top",@"thickness":@40,@"fontSize":@16});
    NSPanel *top=panel();require(top,"no panel");
    require(top.frame.size.height==40 && fabs(NSMaxY(top.frame)-NSMaxY(top.screen.frame))<0.01,"top geometry wrong");
    require(NSApp.mainMenu==main,"native menu model replaced");
    require(counter(call,"observers")==10+screens,"unexpected observer count after set");
    NSView *view=top.contentView;unsigned long builds=counter(call,"rebuilds");
    require(view.trackingAreas.count==3,"expected one tracking area per entry");
    require(fabs(NSMinX([view.accessibilityChildren[0] accessibilityFrame])-NSMinX(top.frame)-contentInset(40))<0.01,"first menu entry not at content inset");
    NSData *before=pixels(view,1);for(unsigned i=0;i<100;i++)pixels(view,i%2+1);
    require(counter(call,"rebuilds")==builds,"warm draws rebuild title cache");
    require([before isEqual:pixels(view,1)],"warm rendering changed");

    // Visibility follows the activation notifications, not NSApp.active.
    post(NSApplicationDidBecomeActiveNotification);require(top.visible,"panel hidden after DidBecomeActive");
    post(NSApplicationDidResignActiveNotification);require(!top.visible,"panel visible after DidResignActive");
    post(NSApplicationDidBecomeActiveNotification);require(top.visible,"panel hidden after reactivation");

    // Actions go through NSMenu so its action notifications fire.
    invoke(view,1);
    require(actions==1,"menu action did not reach original target");
    require(willSend==1 && didSend==1,"NSMenu action notifications not posted");
    item.enabled=NO;invoke(view,1);
    require(actions==1 && didSend==1,"disabled menu action invoked");item.enabled=YES;

    if(getenv("MAK4_MENU_TRACKING_ONLY")){
        // Native event-loop regressions independent of foreground pixel capture.
        NSArray *elements=view.accessibilityChildren;
        for(unsigned round=0;round<4;++round){
            [opened removeAllObjects];[closed removeAllObjects];
            onOpen=^(NSMenu *opening){after(80,^{[opening cancelTrackingWithoutAnimation];});};
            auto start=std::chrono::steady_clock::now();invoke(view,2);
            require(opened.count==1 && closed.count==1 && since(start)<2,"repeated native menu cancellation did not finish");
        }
        [opened removeAllObjects];[closed removeAllObjects];__block bool stayed=false;
        onOpen=^(NSMenu *opening){
            after(80,^{
                NSPoint p=[top convertPointFromScreen:NSMakePoint(700,450)];
                [NSApp postEvent:[NSEvent mouseEventWithType:NSEventTypeMouseMoved location:p modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
                    windowNumber:top.windowNumber context:nil eventNumber:1 clickCount:0 pressure:0] atStart:NO];
            });
            after(1200,^{stayed=closed.count==0;[opening cancelTrackingWithoutAnimation];});
        };
        invoke(view,2);require(stayed && closed.count==1,"pointer leave dismissed a root menu without a click");
        [opened removeAllObjects];[closed removeAllObjects];
        unsigned long pointerEvents=counter(call,"mouseEvents");
        __block BOOL hoverChanged=NO;
        onOpen=^(NSMenu *opening){
            NSData *beforeHover=pixels(view,1);
            after(80,^{
                NSRect title=[elements[0] accessibilityFrame];
                NSPoint local=[top convertPointFromScreen:NSMakePoint(NSMidX(title),NSMidY(title))];
                [NSApp postEvent:[NSEvent mouseEventWithType:NSEventTypeMouseMoved location:local modifierFlags:0
                    timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:top.windowNumber context:nil eventNumber:1 clickCount:0 pressure:0] atStart:NO];
            });
            after(140,^{hoverChanged=[[view valueForKey:@"hovered"] integerValue]==0 && ![beforeHover isEqual:pixels(view,1)];});
            after(200,^{[opening cancelTrackingWithoutAnimation];});
        };
        invoke(view,2);
        require(counter(call,"mouseEvents")>pointerEvents && [opened isEqual:@[@"Edit"]],"hover replaced the open popup");
        require(hoverChanged,"hover did not highlight the adjacent global-menu title while keeping its popup closed");
        [opened removeAllObjects];[closed removeAllObjects];
        onOpen=^(NSMenu *opening){
            if([opening.title isEqual:@"Edit"])after(80,^{[elements[0] accessibilityPerformPress];});
            else after(80,^{[opening cancelTrackingWithoutAnimation];});
        };
        invoke(view,2);pumpUntil(^bool{return opened.count==2 && closed.count==2;});
        require([opened isEqual:@[@"Edit",@"Application"]],"root menu switching changed the order");
        [opened removeAllObjects];[closed removeAllObjects];
        unsigned long keys=counter(call,"keyEvents");
        onOpen=^(NSMenu *opening){
            if([opening.title isEqual:@"Edit"])after(80,^{
                [NSApp postEvent:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
                    windowNumber:0 context:nil characters:@"\uf703" charactersIgnoringModifiers:@"\uf703" isARepeat:NO keyCode:124] atStart:NO];
            });
            else after(80,^{[opening cancelTrackingWithoutAnimation];});
        };
        invoke(view,2);pumpUntil(^bool{return opened.count==2 && closed.count==2;});
        require(counter(call,"keyEvents")>keys && [opened isEqual:@[@"Edit",@"Application"]],"native keyboard root switch failed");
        [opened removeAllObjects];[closed removeAllObjects];
        onOpen=^(NSMenu *){after(80,^{
            [NSApp postEvent:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
                windowNumber:0 context:nil characters:@"\033" charactersIgnoringModifiers:@"\033" isARepeat:NO keyCode:53] atStart:NO];
        });};
        auto escapeStart=std::chrono::steady_clock::now();invoke(view,2);
        require(closed.count==1 && since(escapeStart)<2,"Escape did not promptly dismiss the native popup");
        NSPanel *outside=[[NSPanel alloc] initWithContentRect:NSMakeRect(600,350,200,200) styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
        outside.releasedWhenClosed=NO;outside.collectionBehavior=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorFullScreenAuxiliary;
        [outside orderFrontRegardless];
        for(bool repeatedTitle:{false,true}){
            printf("  click case: %s\n",repeatedTitle?"open title":"outside window");
            [opened removeAllObjects];[closed removeAllObjects];
            onOpen=^(NSMenu *opening){
                if(opened.count>1){after(80,^{[opening cancelTrackingWithoutAnimation];});return;}
                after(80,^{
                    printf("  posting click %s\n",repeatedTitle?"title":"outside");
                    NSRect title=[elements[2] accessibilityFrame];
                    NSPoint point=repeatedTitle?NSMakePoint(NSMidX(title),NSMidY(title)):NSMakePoint(700,450);
                    CGWarpMouseCursorPosition(CGPointMake(point.x,NSMaxY(NSScreen.screens.firstObject.frame)-point.y));
                    NSPoint local=[top convertPointFromScreen:point];
                    for(NSEventType type:{NSEventTypeLeftMouseDown,NSEventTypeLeftMouseUp})
                        [NSApp postEvent:[NSEvent mouseEventWithType:type location:repeatedTitle?local:[outside convertPointFromScreen:point] modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
                            windowNumber:repeatedTitle?top.windowNumber:outside.windowNumber context:nil eventNumber:812 clickCount:1 pressure:1] atStart:NO];
                });
            };
            auto clickStart=std::chrono::steady_clock::now();invoke(view,2);
            printf("  after click: closed=%lu selected=%d popup=%s\n",(unsigned long)closed.count,[elements[2] isAccessibilitySelected],NSStringFromRect(popupFrame()).UTF8String);
            pumpUntil(^bool{return closed.count>=1 && NSIsEmptyRect(popupFrame()) && ![elements[2] isAccessibilitySelected];});
            while(NSEvent *event=[NSApp nextEventMatchingMask:NSEventMaskAny untilDate:nil inMode:NSDefaultRunLoopMode dequeue:YES])[NSApp sendEvent:event];
            require(opened.count==1 && NSIsEmptyRect(popupFrame()) && ![elements[2] isAccessibilitySelected] && since(clickStart)<2,repeatedTitle?"clicking the open title reopened or retained its popup":"outside click did not dismiss its popup");
        }
        [outside close];
        NSMenuItem *originalAction=[edit.submenu itemAtIndex:0];originalAction.target=target;originalAction.action=@selector(invoke:);
        unsigned beforeActions=actions,beforeWill=willSend,beforeDid=didSend;
        onOpen=^(NSMenu *opening){
            require(opening==edit.submenu,"delegate received a copied menu instead of the original");
            after(80,^{[NSApp postEvent:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:0 context:nil characters:@"\uf701" charactersIgnoringModifiers:@"\uf701" isARepeat:NO keyCode:125] atStart:NO];});
            after(160,^{[NSApp postEvent:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:0 context:nil characters:@"\r" charactersIgnoringModifiers:@"\r" isARepeat:NO keyCode:36] atStart:NO];});
        };
        invoke(view,2);
        printf("  popup action: actions=%u notifications=%u/%u originalSender=%d\n",actions-beforeActions,willSend-beforeWill,didSend-beforeDid,actionSender==originalAction);
        require(actions==beforeActions+1 && actionSender==originalAction,"popup action lost the original menu item identity");
        require(willSend==beforeWill+1 && didSend==beforeDid+1,"popup action duplicated native action notifications");
        LazyBarAction *lazy=[LazyBarAction new];lazy.expectedMenu=edit.submenu;lazy.originalIdentities=YES;
        [edit.submenu removeAllItems];edit.submenu.delegate=lazy;edit.submenu.autoenablesItems=NO;watchdogOwner=lazy;
        beforeActions=actions;beforeWill=willSend;beforeDid=didSend;
        invoke(view,2);
        require(lazy.originalIdentities && edit.submenu.numberOfItems==2,"lazy delegate lost original menu/item identity");
        require(actions==beforeActions+1 && actionSender==[edit.submenu itemAtIndex:0],"lazy popup action did not reach its original item");
        require(willSend==beforeWill+1 && didSend==beforeDid+1,"lazy popup duplicated action notifications");
        edit.submenu.delegate=target;watchdogOwner=target;
        onOpen=nil;call("restore","");
        [NSFileManager.defaultManager removeItemAtPath:directory error:nil];
        puts("PASS: native repeat cancellation, pointer-leave persistence, AX/keyboard switching and Escape; pixel validation excluded");return 0;
    }
    // Popup anchoring: top bar drops the menu below it, bottom bar lifts it above.
    NSRect menu=measure(view,0);
    printf("top: bar minY=%.1f menu maxY=%.1f x=%.1f/%.1f\n",NSMinY(top.frame),NSMaxY(menu),NSMinX(menu),NSMinX(top.frame)+contentInset(40));
    require(NSMaxY(menu)<=NSMinY(top.frame)+1 && NSMaxY(menu)>NSMinY(top.frame)-12,"top popup not anchored under bar");
    require([opened.lastObject isEqual:@"Application"],"wrong menu opened");

    // Accessibility: stable elements, live frames, nonblocking press, standard cancel.
    NSArray *elements=view.accessibilityChildren;
    require(elements.count==3,"accessibility items missing");
    // KDE's Global Menu item padding is the menubaritem frame's hint margins: 6 px each side
    // (breeze/widgets/menubaritem.svg; MenuDelegate.qml:57-60), with columnSpacing 0.
    {
        NSFont *barFont=[NSFont menuBarFontOfSize:16];
        NSString *firstTitle=NSRunningApplication.currentApplication.localizedName ?: @"Application";
        NSAttributedString *firstText=[[NSAttributedString alloc] initWithString:firstTitle attributes:@{NSFontAttributeName:barFont}];
        CTLineRef firstLine=CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)firstText);
        double firstWidth=CTLineGetTypographicBounds(firstLine,nullptr,nullptr,nullptr);CFRelease(firstLine);
        require(fabs(NSWidth([elements[0] accessibilityFrame])-ceil(firstWidth)-12)<0.01,"app menu item does not use KDE's 6 px padding");
    }
    require([view.accessibilityChildren[2] isEqual:elements[2]] && view.accessibilityChildren[2]==elements[2],"accessibility elements not stable");
    require([[elements[0] accessibilityRole] isEqual:NSAccessibilityMenuBarItemRole],"wrong accessibility role");
    require([[elements[2] accessibilityLabel] isEqual:@"Edit"],"accessibility label differs from drawn title");
    require([elements[2] accessibilityParent]==view,"accessibility parent wrong");
    require([view accessibilityHitTest:NSMakePoint(NSMidX([elements[2] accessibilityFrame]),NSMidY([elements[2] accessibilityFrame]))]==elements[2],"accessibility hit test wrong");
    NSRect frame=[elements[2] accessibilityFrame];NSPoint origin=top.frame.origin;
    [top setFrameOrigin:NSMakePoint(origin.x+30,origin.y-20)];
    NSRect moved=[elements[2] accessibilityFrame];
    require(fabs(NSMinX(moved)-NSMinX(frame)-30)<0.01 && fabs(NSMinY(moved)-NSMinY(frame)+20)<0.01,"accessibility frame did not follow panel");
    [top setFrameOrigin:origin];
    NSUInteger count=opened.count;__block bool selected=false,cancelled=false;
    onOpen=^(NSMenu *opening){(void)opening;after(150,^{selected=[elements[2] isAccessibilitySelected];cancelled=[elements[2] accessibilityPerformCancel];});};
    auto start=std::chrono::steady_clock::now();
    require([elements[2] accessibilityPerformPress],"AXPress refused");
    double pressed=since(start);
    require(pressed<0.05,"AXPress blocked");require(opened.count==count,"AXPress opened synchronously");
    pumpUntil(^bool{return cancelled;});pump();onOpen=nil;
    printf("AXPress returned in %.3f ms\n",pressed*1000);
    require([opened.lastObject isEqual:@"Edit"] && selected,"AXPress did not open and select the menu");
    require(![elements[2] isAccessibilitySelected],"item still selected after AXCancel");
    require(![elements[2] accessibilityPerformCancel],"AXCancel succeeded with no open menu");
    __block bool settled=false;
    count=opened.count;
    require([elements[2] accessibilityPerformPress] && [elements[2] accessibilityPerformCancel],"AXCancel did not withdraw a queued press");
    after(100,^{settled=true;});pumpUntil(^bool{return settled;});
    require(opened.count==count,"withdrawn AXPress still opened a menu");
    onOpen=^(NSMenu *opening){after(100,^{[opening cancelTracking];});};
    [opened removeAllObjects];settled=false;
    require([elements[0] accessibilityPerformPress] && [elements[2] accessibilityPerformPress],"AXPress refused");
    after(100,^{settled=true;});pumpUntil(^bool{return settled && opened.count>0;});pump();onOpen=nil;
    require([opened isEqual:@[@"Edit"]],"superseded AXPress still opened");
    item.enabled=NO;require(![elements[1] accessibilityPerformPress],"AXPress accepted for a disabled item");item.enabled=YES;

    // Leaving an open popup without a press must not dismiss it.
    __block bool stayedOpen=false,observedLeave=false;
    CGEventRef cursorEvent=CGEventCreate(nullptr);CGPoint savedCursor=CGEventGetLocation(cursorEvent);CFRelease(cursorEvent);
    onOpen=^(NSMenu *opening){
        after(80,^{
            NSPoint point=NSMakePoint(500,100);
            CGWarpMouseCursorPosition(CGPointMake(point.x,NSMaxY(NSScreen.screens.firstObject.frame)-point.y));
            [NSApp postEvent:[NSEvent mouseEventWithType:NSEventTypeMouseMoved location:[top convertPointFromScreen:point] modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:top.windowNumber context:nil eventNumber:1 clickCount:0 pressure:0] atStart:NO];
        });
        after(350,^{stayedOpen=!NSIsEmptyRect(popupFrame());observedLeave=true;[opening cancelTracking];});
    };
    invoke(view,2);pumpUntil(^bool{return observedLeave;});onOpen=nil;
    CGWarpMouseCursorPosition(savedCursor);
    require(stayedOpen,"moving outside the popup dismissed it without a click");

    // A press on another item while a menu tracks switches menus in order.
    [opened removeAllObjects];
    onOpen=^(NSMenu *opening){
        if([opening.title isEqual:@"Edit"])after(150,^{printf("  request Application\n");[elements[0] accessibilityPerformPress];});
        else after(150,^{[opening cancelTracking];});
    };
    start=std::chrono::steady_clock::now();invoke(view,2);pumpUntil(^bool{return opened.count>=2;});onOpen=nil;
    require([opened isEqual:@[@"Edit",@"Application"]],"menu switch order wrong");
    printf("menu switch: %.3f s, actions=%u\n",since(start),actions);
    require(since(start)<2 && actions==1,"menu switch hung or fired an action");

    // Actual keyboard events travel through the native tracker, not a direct test selector.
    [opened removeAllObjects];unsigned long nativeKeys=counter(call,"keyEvents");
    onOpen=^(NSMenu *opening){
        if([opening.title isEqual:@"Edit"])after(80,^{
            [NSApp postEvent:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:0 context:nil characters:@"\uf703" charactersIgnoringModifiers:@"\uf703" isARepeat:NO keyCode:124] atStart:NO];
        });
        else after(80,^{[opening cancelTrackingWithoutAnimation];});
    };
    invoke(view,2);pumpUntil(^bool{return opened.count>=2;});onOpen=nil;
    require(counter(call,"keyEvents")>nativeKeys,"native keyboard hook was not used");
    require([opened isEqual:@[@"Edit",@"Application"]],"native Right did not wrap to the next root menu");

    [opened removeAllObjects];unsigned long nativeMouse=counter(call,"mouseEvents");
    onOpen=^(NSMenu *opening){
        if([opening.title isEqual:@"Edit"])after(80,^{
            NSRect target=[elements[0] accessibilityFrame];
            NSPoint local=[top convertPointFromScreen:NSMakePoint(NSMidX(target),NSMidY(target))];
            [NSApp postEvent:[NSEvent mouseEventWithType:NSEventTypeMouseMoved location:local modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:top.windowNumber context:nil eventNumber:1 clickCount:0 pressure:0] atStart:NO];
        });
        after(200,^{[opening cancelTrackingWithoutAnimation];});
    };
    invoke(view,2);onOpen=nil;
    require(counter(call,"mouseEvents")>nativeMouse,"native mouse hook was not used");
    require([opened isEqual:@[@"Edit"]],"pointer movement replaced the open root popup");

    // Existing submenu tracking/cancel and model changes.
    NSMenu *submenu=[[NSMenu alloc] initWithTitle:@"File"];
    NSMenuItem *child=[submenu addItemWithTitle:@"Original submenu action" action:@selector(invoke:) keyEquivalent:@"x"];child.target=target;
    item.submenu=submenu;
    after(100,^{[submenu cancelTracking];});
    invoke(view,1);
    require(actions==1,"cancelled submenu performed action");
    item.title=@"Renamed";pump();
    require(![before isEqual:pixels(view,1)],"menu mutation did not redraw");
    require(view.accessibilityChildren[2]==elements[2],"accessibility identity lost across rebuild");
    require([[elements[1] accessibilityLabel] isEqual:@"Renamed"],"accessibility label not updated");
    NSMenuItem *inserted=[[NSMenuItem alloc] initWithTitle:@"Inserted" action:nil keyEquivalent:@""];
    [main insertItem:inserted atIndex:1];pump();
    require(view.accessibilityChildren[3]==elements[2] && view.accessibilityChildren[2]==elements[1],"AX identity shifted to a different menu after insertion");
    id removedElement=view.accessibilityChildren[1];[main removeItem:inserted];pump();
    require(view.accessibilityChildren[2]==elements[2] && ![removedElement isAccessibilityEnabled],"AX deletion/reorder identity or removed state incorrect");
    NSMenu *changed=[main copy];NSApp.mainMenu=changed;pump();
    app=[changed itemAtIndex:0];item=[changed itemAtIndex:1];edit=[changed itemAtIndex:2];
    for(NSMenuItem *root in changed.itemArray)root.submenu.delegate=target;
    require(counter(call,"rebuilds")>builds,"mainMenu replacement not observed");

    // Coalescing: many item notifications become one rebuild on the next run-loop turn.
    for(unsigned i=0;i<50;i++)[changed addItemWithTitle:[NSString stringWithFormat:@"Extra %u",i] action:nil keyEquivalent:@""];
    pump();unsigned long rebuilds=counter(call,"rebuilds"),lines=counter(call,"lines");
    for(unsigned i=0;i<50;i++)[changed removeItemAtIndex:changed.numberOfItems-1];
    for(unsigned i=0;i<50;i++)[changed addItemWithTitle:[NSString stringWithFormat:@"Again %u",i] action:nil keyEquivalent:@""];
    require(counter(call,"rebuilds")==rebuilds,"rebuild ran synchronously per notification");
    pump();
    require(counter(call,"rebuilds")==rebuilds+1,"rebuilds not coalesced into one");
    require(counter(call,"lines")==lines+53,"rebuild created unexpected lines");
    require(view.accessibilityChildren.count==53 && view.trackingAreas.count==53,"rebuild not applied to view");
    item.enabled=NO;pump();
    require(counter(call,"rebuilds")==rebuilds+1,"state-only change rebuilt lines");item.enabled=YES;
    for(unsigned i=0;i<50;i++)[changed removeItemAtIndex:changed.numberOfItems-1];
    pump();

    // Bottom bar: the menu opens above the bar without covering it.
    set(@{@"location":@"bottom",@"thickness":@24});
    require(fabs(NSMinY(panel().frame)-NSMinY(panel().screen.frame))<0.01,"bottom geometry wrong");
    post(NSApplicationDidBecomeActiveNotification);
    puts("measure floating popup");
    menu=measure(panel().contentView,0);
    printf("bottom: bar maxY=%.1f menu minY=%.1f\n",NSMaxY(panel().frame),NSMinY(menu));
    require(!NSIntersectsRect(NSInsetRect(menu,0,1),panel().frame),"bottom popup covers the bar");
    require(NSMinY(menu)>=NSMaxY(panel().frame)-1 && NSMinY(menu)<NSMaxY(panel().frame)+12,"bottom popup not anchored above bar");

    set(@{@"location":@"bottom",@"floating":@YES,@"lengthMode":@"custom",@"alignment":@"left",@"offset":@50,@"minLength":@800,@"maxLength":@800,@"thickness":@56});
    require(panel().frame.size.width==784 && panel().frame.size.height==56,"floating geometry wrong");
    require(fabs(NSMinX(panel().frame)-NSMinX(panel().screen.frame)-58)<0.01,"floating x wrong");
    require(fabs(NSMinY(panel().frame)-NSMinY(panel().screen.frame)-8)<0.01,"floating y wrong");
    post(NSApplicationDidBecomeActiveNotification);
    menu=measure(panel().contentView,0);
    require(NSMinY(menu)>=NSMaxY(panel().frame)-1,"low floating popup covers the bar");
    NSString *panelAssets=[NSFileManager.defaultManager.currentDirectoryPath stringByAppendingPathComponent:@"assets/oxygen-panel"];
    // The menu surface no longer draws a background: that is Plasma's single shared window.
    set(@{@"location":@"top",@"thickness":@24,@"clock":@NO});
    NSData *plain=pixels(panel().contentView,2);
    require(!panel().contentView.isOpaque,"menu view must be transparent");
    set(@{@"location":@"top",@"thickness":@24,@"panelAssets":panelAssets,@"clock":@NO});
    require([plain isEqual:pixels(panel().contentView,2)],"menu surface drew Oxygen artwork");
    NSData *good=pixels(panel().contentView,2);
    // Legacy bar.json keys are rejected and leave the live panel untouched.
    for(NSDictionary *legacy in @[@{@"panelStyle":@"separator"},@{@"edge":@"top"},@{@"height":@30},@{@"x":@10},@{@"y":@10},@{@"width":@100}]){
        NSData *data=[NSJSONSerialization dataWithJSONObject:legacy options:0 error:nil];
        [data writeToFile:[directory stringByAppendingPathComponent:@"bar.json"] atomically:YES];
        require(!strncmp(call("set",directory.UTF8String),"ERROR:",6),"legacy panel key accepted");
        require([good isEqual:pixels(panel().contentView,2)],"legacy panel key changed active bar");
    }
    set(@{@"location":@"top",@"thickness":@48,@"panelAssets":panelAssets});
    NSData *active=pixels(panel().contentView,2);
    Method retirement=class_getInstanceMethod(objc_getClass("NSMenuBarDisplayWindow"),sel_registerName("_removeAllReplicants"));
    require(retirement,"native retirement method missing");
    IMP retirementBefore=method_setImplementation(retirement,(IMP)unsupportedRetirement);
    NSPanel *beforeRejectedReplacement=panel();
    @try{
        NSData *data=[NSJSONSerialization dataWithJSONObject:@{@"integrated":@YES,@"thickness":@48} options:0 error:nil];
        [data writeToFile:[directory stringByAppendingPathComponent:@"bar.json"] atomically:YES];
        std::string rejected=call("set",directory.UTF8String);
        require(rejected.find("ERROR: native title producer retirement unavailable")==0,"unsupported integrated replacement was not rejected");
        require(panel()==beforeRejectedReplacement && [active isEqual:pixels(panel().contentView,2)],"failed native admission changed the active replacement");
    }@finally{method_setImplementation(retirement,retirementBefore);}
    for(NSDictionary *invalid in @[@{@"location":@"top",@"panelAssets":@"/nonexistent/mak4-panel"},@{@"location":@"top",@"backgroundOwner":@""},@{@"location":@"sideways"}]){
        NSData *data=[NSJSONSerialization dataWithJSONObject:invalid options:0 error:nil];
        [data writeToFile:[directory stringByAppendingPathComponent:@"bar.json"] atomically:YES];
        require(!strncmp(call("set",directory.UTF8String),"ERROR:",6),"invalid panel configuration accepted");
        require([active isEqual:pixels(panel().contentView,2)],"invalid panel configuration changed active bar");
    }
    [@"{\"thickness\":\"bad\"}" writeToFile:[directory stringByAppendingPathComponent:@"bar.json"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
    require(!strncmp(call("set",directory.UTF8String),"ERROR:",6),"invalid config accepted");
    require([active isEqual:pixels(panel().contentView,2)],"invalid config changed active bar");
    set(@{@"location":@"top",@"thickness":@24});

    // KDE's Digital Clock applet: on by default, drawn at the right of the panel, switchable off.
    {
        NSView *clockView=panel().contentView;int clockWidth=(int)counter(call,"clockWidth");
        require(counter(call,"clock")==1,"clock not enabled by default");
        require(!NSApp.active && counter(call,"clockTimers")==0,"inactive menu owner kept a minute timer");
        post(NSSystemClockDidChangeNotification);post(NSSystemTimeZoneDidChangeNotification);post(NSCurrentLocaleDidChangeNotification);
        require(counter(call,"clockTimers")==0,"clock environment changes woke an inactive owner");
        require(clockWidth>0,"clock has no content");
        size_t bitmapWidth=(size_t)ceil(clockView.bounds.size.width),bitmapHeight=(size_t)ceil(clockView.bounds.size.height);
        size_t from=(size_t)std::max(0,(int)clockView.bounds.size.width-clockWidth-8);
        require(inkInColumns(pixels(clockView,1),bitmapWidth,bitmapHeight,from,bitmapWidth),"clock not drawn at the right of the panel");
        NSData *enabledClock=pixels(clockView,1);
        NSMenuItem *last=NSApp.mainMenu.itemArray.lastObject;BOOL enabled=last.enabled;
        last.enabled=NO;pump();
        NSData *disabledClock=pixels(clockView,1);
        for(size_t row=0;row<bitmapHeight;++row){
            size_t offset=(row*bitmapWidth+from)*4,length=(bitmapWidth-from)*4;
            require(!memcmp((const char *)enabledClock.bytes+offset,(const char *)disabledClock.bytes+offset,length),"disabled menu title changed the clock's pixels");
        }
        last.enabled=enabled;pump();
        set(@{@"location":@"top",@"thickness":@24,@"clock":@NO});
        require(counter(call,"clock")==0 && counter(call,"clockWidth")==0,"clock not switched off");
        require(counter(call,"observers")==6+screens && counter(call,"clockTimers")==0,"disabled clock retained observers or timer");
        clockView=panel().contentView;bitmapWidth=(size_t)ceil(clockView.bounds.size.width);bitmapHeight=(size_t)ceil(clockView.bounds.size.height);
        require(!inkInColumns(pixels(clockView,1),bitmapWidth,bitmapHeight,from,bitmapWidth),"clock drawn after being switched off");
        set(@{@"location":@"top",@"thickness":@24});
        require(counter(call,"clock")==1,"clock not restored");
        set(@{@"location":@"top",@"thickness":@24,@"lengthMode":@"custom",@"minLength":@200,@"maxLength":@200});
        NSData *narrowClock=pixels(panel().contentView,1);
        set(@{@"location":@"top",@"thickness":@24,@"lengthMode":@"custom",@"minLength":@200,@"maxLength":@200,@"clock":@NO});
        require([narrowClock isEqual:pixels(panel().contentView,1)],"clock painted over menus when the row overflowed");
        set(@{@"location":@"top",@"thickness":@24});
    }

    // Teardown while a popup tracks. The view is reached unretained so only the bar keeps it alive.
    auto during=[&](dispatch_block_t change){
        __weak NSWindow *window;__unsafe_unretained NSView *tracked;
        @autoreleasepool{NSPanel *current=panel();window=current;tracked=current.contentView;}
        onOpen=^(NSMenu *opening){(void)opening;after(150,change);};
        pump();auto begin=std::chrono::steady_clock::now();invoke(tracked,0);onOpen=nil;
        require(since(begin)<1.5,"popup not dismissed by teardown");
        require(!window.visible,"tracked panel still visible");
        @autoreleasepool{pump();}
        require(!window || panel()!=window,"tracked panel still registered");
    };
    during(^{post(NSApplicationDidChangeScreenParametersNotification);});
    require(panelCount()==screens && counter(call,"observers")==10+screens,"layout during tracking leaked panels or observers");
    NSPanel *old=panel();NSView *oldView=old.contentView;
    during(^{set(@{@"location":@"top",@"thickness":@30});});
    require(panelCount()==screens && panel().frame.size.height==30,"set during tracking did not install");
    require(counter(call,"observers")==10+screens,"set during tracking leaked observers");
    require(oldView.trackingAreas.count==0 && oldView.accessibilityChildren.count==0,"replaced view not detached");
    old=nil;oldView=nil;
    during(^{require(!strncmp(call("restore",""),"PASS:",5),"restore failed");});
    require(!panel(),"preview windows remain after restore");require(NSApp.mainMenu==changed,"restore changed original menu");
    require(counter(call,"observers")==0,"observers remain after restore");
    rebuilds=counter(call,"rebuilds");
    [changed addItemWithTitle:@"After" action:nil keyEquivalent:@""];NSApp.mainMenu=[changed copy];pump();
    require(counter(call,"rebuilds")==rebuilds,"detached bar still rebuilds");
    // A panel torn down mid-tracking is released. Every step runs in its own pool because main's
    // pool never drains and its autoreleased NSApp.windows arrays would keep any panel alive.
    auto released=[&](dispatch_block_t change){
        __weak NSWindow *window;
        @autoreleasepool{
            set(@{@"location":@"top"});window=panel();post(NSApplicationDidBecomeActiveNotification);
            onOpen=^(NSMenu *opening){(void)opening;after(150,change);};
            pump();invoke(panel().contentView,2);onOpen=nil;
        }
        @autoreleasepool{pump();require(!strncmp(call("restore",""),"PASS:",5),"restore failed");pump();}
        return !window;
    };
    require(released(^{call("restore","");}),"panel restored during tracking not released");
    require(released(^{set(@{@"location":@"bottom"});}),"panel replaced during tracking not released");
    require(!panel() && counter(call,"observers")==0,"release checks left the bar installed");

    // Three builds: each set retires whichever build is live, not the first loaded image.
    Call second=load(variant(argv[1],"vB")),third=load(variant(argv[1],"vC"));
    set(@{@"location":@"top"});
    setWith(second,@{@"location":@"top"});
    require(counter(call,"panels")==0 && counter(call,"observers")==0,"first build not retired by second");
    setWith(third,@{@"location":@"top"});
    require(counter(second,"panels")==0 && counter(second,"observers")==0,"second build not retired by third");
    require(counter(third,"panels")==screens && panelCount()==screens,"third build panels missing");
    require(strstr(class_getName([panel().contentView class]),"_vC")!=nullptr,"live panels are not the third build");
    require(!strncmp(third("restore",""),"PASS:",5) && !panel(),"third build restore failed");
    require(!objc_getAssociatedObject(NSApp,sel_registerName("mak4MenubarBarRetire")),"retire slot not cleared");
    [NSFileManager.defaultManager removeItemAtPath:directory error:nil];
    puts("PASS: independent menu geometry, popup anchoring, visibility, NSMenu actions, accessibility press/cancel/withdraw/identity/frames, menu switching, coalesced rebuilds, teardown during tracking, three-build retire, legacy key rejection, invalid configuration, exact removal.");
    return 0;
}catch(const std::exception &error){fprintf(stderr,"FAIL: %s\n",error.what());return 1;}}}
