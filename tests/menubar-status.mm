// Disposable status-surface test: only this process's own status items are rehosted.
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include <dlfcn.h>
#include <unistd.h>
#include <chrono>
#include <cstring>
#include <stdexcept>
#include <string>
#include "../src/menubar/remote-surface.hpp"
#include "../src/menubar/status-pixels.h"
#include "../src/menubar/status-view.h"
using Call=const char *(*)(const char *,const char *);
static unsigned actions;
static double menuClosed; // uptime of the last tracked status menu's close
static void (^onOpen)(NSMenu *);
static void require(bool condition,const char *message){if(!condition)throw std::runtime_error(message);}
// An app that opens its menu itself from the button action, as most status apps do.
@interface StatusPopup : NSObject
@property(weak) NSStatusItem *item;
@property NSMenu *menu;
@end
@implementation StatusPopup
- (void)open:(id)sender{(void)sender;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    [self.item popUpStatusItemMenu:self.menu];
#pragma clang diagnostic pop
}
@end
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
    watchdog=[NSTimer timerWithTimeInterval:3 repeats:NO block:^(NSTimer *ignored){(void)ignored;[weak cancelTracking];}];
    [NSRunLoop.mainRunLoop addTimer:watchdog forMode:NSRunLoopCommonModes];
    if(onOpen)onOpen(menu);
}
- (void)menuDidClose:(NSMenu *)menu{(void)menu;[watchdog invalidate];watchdog=nil;menuClosed=NSProcessInfo.processInfo.systemUptime;}
@end
@interface StatusObserver : NSObject
@end
@implementation StatusObserver
- (void)observeValueForKeyPath:(NSString *)path ofObject:(id)object change:(NSDictionary *)change context:(void *)context{(void)path;(void)object;(void)change;(void)context;}
@end
// A custom status view like Control Center's: it handles its own clicks and opens a popover.
// Observes nothing; observing a view gives it a runtime NSKVONotifying_ class, as apps do.
@interface KVOSink : NSObject
@end
@implementation KVOSink
- (void)observeValueForKeyPath:(NSString *)path ofObject:(id)object change:(NSDictionary *)change context:(void *)context{(void)path;(void)object;(void)change;(void)context;}
@end
@interface CustomStatusView : NSView
@property unsigned clicks;
@property NSPoint pressedAt;
@property NSPopover *popover;
// Non-zero: opens a module popup like Control Center's instead of the popover.
@property NSSize moduleSize;
@property NSWindow *module;
@property NSPoint proposed;
// Like Control Center when switching items: re-place this view's open module first.
@property(weak) CustomStatusView *previous;
@property BOOL trackRelease, releaseInside, currentEventMatches;
@property BOOL ownedTray;
@property BOOL windowlessTray,alternate,failUpdate,failDraw;
@end
@implementation CustomStatusView
- (BOOL)mak4OwnTrayView{return self.ownedTray;}
- (BOOL)mak4WindowlessTrayView{return self.windowlessTray;}
- (BOOL)wantsUpdateLayer{return self.windowlessTray;}
- (void)updateLayer{if(self.failUpdate)[NSException raise:@"FixtureRenderFailure" format:@"updateLayer"];if(self.windowlessTray)self.layer.backgroundColor=(self.alternate?NSColor.blueColor:NSColor.redColor).CGColor;}
- (void)drawRect:(NSRect)dirty{(void)dirty;if(!self.windowlessTray && self.ownedTray==NO && self.alternate){[NSColor.blueColor setFill];NSRectFill(self.bounds);}}
- (void)displayRectIgnoringOpacity:(NSRect)rect inContext:(NSGraphicsContext *)context{if(self.failDraw)[NSException raise:@"FixtureRenderFailure" format:@"displayRect"];[super displayRectIgnoringOpacity:rect inContext:context];}
- (BOOL)acceptsFirstMouse:(NSEvent *)event {(void)event;return YES;}
- (void)mouseDown:(NSEvent *)event{
    ++self.clicks;
    self.pressedAt=[self convertPoint:event.locationInWindow fromView:nil];
    if(self.trackRelease){
        self.currentEventMatches=NSEqualPoints(NSApp.currentEvent.locationInWindow,event.locationInWindow);
        NSEvent *up=[NSApp nextEventMatchingMask:NSEventMaskLeftMouseUp untilDate:[NSDate dateWithTimeIntervalSinceNow:1]
            inMode:NSEventTrackingRunLoopMode dequeue:YES];
        NSPoint point=[self convertPoint:up.locationInWindow fromView:nil];
        // Native retarget includes maxY and excludes minY (AppKit's top edge convention).
        self.releaseInside=up && point.x>=NSMinX(self.bounds) && point.x<NSMaxX(self.bounds) &&
            point.y>NSMinY(self.bounds) && point.y<=NSMaxY(self.bounds);
        return;
    }
    if(self.moduleSize.width)[self openModule];else [self show];
}
// Like the native coordinator: the popup's top 1 pt below the item and its right edge 10 pt past
// the screen (shadow overhang), set through the public setter on the module window class.
- (void)openModule{
    if(self.previous.module){
        [self.previous.module setFrameTopLeftPoint:self.previous.proposed];
        [self.previous.module orderOut:nil];
    }
    if(!self.module){
        self.module=[[objc_getClass("ControlCenterApp.ModuleWindow") alloc] initWithContentRect:NSZeroRect styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
        self.module.releasedWhenClosed=NO;
    }
    [self.module setFrame:NSMakeRect(0,0,self.moduleSize.width,self.moduleSize.height) display:NO];
    NSRect source=[self.window convertRectToScreen:[self convertRect:self.bounds toView:nil]];
    NSScreen *screen=self.window.screen ?: NSScreen.mainScreen;
    self.proposed=NSMakePoint(NSMaxX(screen.frame)-self.moduleSize.width+10,NSMinY(source)-1);
    [self.module setFrameTopLeftPoint:self.proposed];
    [self.module orderFrontRegardless];
}
- (void)show{
    if(!self.popover){
        NSViewController *controller=[NSViewController new];controller.view=[[NSView alloc] initWithFrame:NSMakeRect(0,0,160,60)];
        self.popover=[NSPopover new];self.popover.contentViewController=controller;self.popover.behavior=NSPopoverBehaviorApplicationDefined;self.popover.animates=NO;
    }
    [self.popover showRelativeToRect:self.bounds ofView:self preferredEdge:NSRectEdgeMinY];
}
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
    NSRect result=NSZeroRect;const void *number=(void *)(uintptr_t)window.windowNumber;
    CFArrayRef ids=CFArrayCreate(nullptr,&number,1,nullptr);
    CFArrayRef list=CGWindowListCreateDescriptionFromArray(ids);CFRelease(ids);
    NSDictionary *info=[(__bridge NSArray *)list firstObject];CGRect bounds;
    if([info[(id)kCGWindowIsOnscreen] boolValue] && CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)info[(id)kCGWindowBounds],&bounds))
        result=NSMakeRect(bounds.origin.x,NSScreen.screens.firstObject.frame.size.height-bounds.origin.y-bounds.size.height,bounds.size.width,bounds.size.height);
    if(list)CFRelease(list);
    return result;
}
// WindowServer uses the physical cursor during native status dragging. Keep it
// at the fixture's synthetic press and restore its original position afterward.
struct DragCursor {
    CGPoint saved;
    DragCursor(){CGEventRef event=CGEventCreate(nullptr);saved=CGEventGetLocation(event);CFRelease(event);}
    ~DragCursor(){CGWarpMouseCursorPosition(saved);}
    void move(NSView *view){
        NSPoint point=[view.window convertPointToScreen:[view convertPoint:NSMakePoint(NSMidX(view.bounds),NSMidY(view.bounds)) toView:nil]];
        CGWarpMouseCursorPosition(CGPointMake(point.x,NSMaxY(NSScreen.screens.firstObject.frame)-point.y));
    }
};
// Plasma's floating panel with a custom length at an offset from the left screen edge.
static NSDictionary *floatingPanel(NSString *location,double offset,double length,NSDictionary *extra=@{}){
    NSMutableDictionary *config=[@{@"location":location,@"floating":@YES,@"thickness":@40,@"lengthMode":@"custom",@"alignment":@"left",
        @"offset":@(offset),@"minLength":@(length),@"maxLength":@(length)} mutableCopy];
    [config addEntriesFromDictionary:extra];return config;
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
static void post(NSView *button,NSEventType down,NSEventType up,NSEventModifierFlags flags){
    NSWindow *window=button.window;NSPoint point=[button convertPoint:NSMakePoint(NSMidX(button.bounds),NSMidY(button.bounds)) toView:nil];
    for(NSEventType type:{down,up})
        [NSApp postEvent:[NSEvent mouseEventWithType:type location:point modifierFlags:flags timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:window.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1] atStart:NO];
}
static void click(NSView *button,NSEventModifierFlags flags){post(button,NSEventTypeLeftMouseDown,NSEventTypeLeftMouseUp,flags);settle();}
// Posts one event of a gesture, so a test can look at the state between its press and release.
static void postOne(NSView *view,NSEventType type,NSEventModifierFlags flags){
    NSPoint point=[view convertPoint:NSMakePoint(NSMidX(view.bounds),NSMidY(view.bounds)) toView:nil];
    [NSApp postEvent:[NSEvent mouseEventWithType:type location:point modifierFlags:flags timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:view.window.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1] atStart:NO];
}
// AppKit's own drag state of the item (B16@0:8 on macOS 14.5); the test fails if that ABI changed.
static bool nativeDragging(NSStatusItem *item){
    SEL selector=sel_registerName("_isDragging");Method method=class_getInstanceMethod(object_getClass(item),selector);
    require(method && !strcmp(method_getTypeEncoding(method),"B16@0:8"),"NSStatusItem _isDragging ABI changed");
    return ((BOOL(*)(id,SEL))objc_msgSend)(item,selector);
}
int main(int argc,char **argv){@autoreleasepool{
    setvbuf(stdout,nullptr,_IONBF,0);
    // Unique channel names keep a running panel host from adopting this process's items.
    setenv("MAK4_PANEL_CHANNEL",[NSString stringWithFormat:@"test-%d",getpid()].UTF8String,1);
    if(argc<3){fputs("usage: menubar-status-test STATUS.dylib SECOND-BUILD.dylib\n",stderr);return 2;}
    [NSApplication sharedApplication];
    if(argc==4 && !strcmp(argv[3],"--windowless-tray-only")){
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        mach_port_t receiver=MACH_PORT_NULL;
        require(mak4_status_pixels_listen(remoteSurface::channel(@"org.mak4.panel.status-pixels").UTF8String,&receiver)==KERN_SUCCESS,"fixture receiver registration failed");
        void *library=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);require(library,"status runtime load failed");
        Call call=(Call)dlsym(library,"mak4_menubar_status_call");
        NSString *directory=[NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
        [NSFileManager.defaultManager createDirectoryAtPath:directory withIntermediateDirectories:YES attributes:nil error:nil];
        NSStatusItem *item=[NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
        CustomStatusView *view=[[CustomStatusView alloc] initWithFrame:NSMakeRect(0,0,22,22)];view.ownedTray=YES;view.windowlessTray=YES;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        item.view=view;
#pragma clang diagnostic pop
        NSWindow *native=view.window;NSView *parent=view.superview;NSRect saved=view.frame;
        require(native && parent,"fixture native item missing");
        [native orderFrontRegardless];
        NSLayoutConstraint *fixed=[view.heightAnchor constraintEqualToConstant:22];fixed.active=YES;
        NSSet *before=[NSSet setWithArray:NSApp.windows];
        __block BOOL retryNeeded=NO;
        KVOSink *sink=nil;
        id retryObserver=[NSDistributedNotificationCenter.defaultCenter addObserverForName:remoteSurface::channel(@"org.mak4.panel.status-pixels-retry") object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){if([note.object intValue]==getpid())retryNeeded=YES;}];
        @try{
            writeConfig(directory,@{@"location":@"top",@"thickness":@48,@"integrated":@YES,@"customViews":@YES});
            require(strncmp(call("set",directory.UTF8String),"ERROR",5),"windowless status set failed");
            auto ownState=(NSDictionary *(*)(NSStatusItem *))dlsym(library,"mak4_status_lifecycle_state");
            uint64_t ownedIdentity=[ownState(item)[@"identity"] unsignedLongLongValue];
            require(ownedIdentity>UINT32_MAX,"owned identity depends on a native model window");
            NSString *layout=[NSString stringWithFormat:@"%d 1000 800 48 1",getpid()];
            call("remote-status-layout",layout.UTF8String);
            // A hidden panel acknowledges the item without a slot; it must still publish.
            NSString *hidden=remoteSurface::encode(@[@{@"window":@(ownedIdentity),@"frame":NSStringFromRect(NSZeroRect),@"visible":@NO,@"scale":@(native.backingScaleFactor)}]);
            call("remote-layout",hidden.UTF8String);
            __block IOSurfaceRef surface=nullptr;__block pid_t owner=0;__block uint64_t identity=0;
            try{pumpUntil(^{return surface || mak4_status_receive_pixels(receiver,0,&owner,&identity,&surface,nullptr)==KERN_SUCCESS;});}
            catch(const std::exception &){fprintf(stderr,"first frame: view=%s frame=%s window=%p\n%s",object_getClassName(view),NSStringFromRect(view.frame).UTF8String,view.window,call("verify",""));throw;}
            require(surface && owner==getpid() && identity==ownedIdentity,"owner surface missing or identity changed");
            require(view.window==nil && view.superview==nil,"converted view still has a window or parent");
            // The converted item leaves WindowServer's system status bar, also when shown again.
            auto registered=[&]{return [[object_getIvar(item,class_getInstanceVariable(NSStatusItem.class,"_cgsItem")) valueForKey:@"installed"] boolValue];};
            require(!registered() && !object_getIvar(item,class_getInstanceVariable(NSStatusItem.class,"_fWindow")),"converted item kept its native model window");
            item.visible=NO;settle();item.visible=YES;settle();
            require(!registered(),"showing a converted item registered it again");
            // Owners draw item backgrounds through lockFocus (Control Center on menu-bar visibility changes).
            @try{[view lockFocus];[view unlockFocus];}
            @catch(NSException *){require(false,"converted view lockFocus threw");}
            require(!fixed.active && view.translatesAutoresizingMaskIntoConstraints,"native constraints still control converted view");
            require(NSWidth(view.frame)==30 && NSHeight(view.frame)==48,"windowless KDE cell geometry differs");
            require(IOSurfaceGetWidth(surface)==(size_t)ceil(30*native.backingScaleFactor),"surface scale differs from owner");
            CFRelease(surface);surface=nullptr;
            NSString *slot=remoteSurface::encode(@[@{@"window":@(ownedIdentity),@"frame":NSStringFromRect(NSMakeRect(970,800,30,48)),@"visible":@YES,@"scale":@(native.backingScaleFactor)}]);
            call("remote-layout",slot.UTF8String);
            [view setNeedsDisplay:YES];settle();
            require(mak4_status_receive_pixels(receiver,0,&owner,&identity,&surface,nullptr)==MACH_RCV_TIMED_OUT,"unchanged pixels were republished");
            view.alternate=YES;[view setNeedsDisplay:YES];
            try{pumpUntil(^{return surface || mak4_status_receive_pixels(receiver,0,&owner,&identity,&surface,nullptr)==KERN_SUCCESS;});}
            catch(const std::exception &){fprintf(stderr,"changed frame: %s",call("verify",""));throw;}
            require(surface,"changed view did not publish");
            require(IOSurfaceLock(surface,kIOSurfaceLockReadOnly,nullptr)==kIOReturnSuccess,"changed surface lock failed");
            const unsigned char *bytes=(const unsigned char *)IOSurfaceGetBaseAddress(surface);
            require(bytes[0]==255 && bytes[2]==0 && bytes[3]==255,"changed surface does not contain blue pixels");
            IOSurfaceUnlock(surface,kIOSurfaceLockReadOnly,nullptr);CFRelease(surface);surface=nullptr;
            unsigned failed=counter(call,"pixelFailures");
            view.failUpdate=YES;view.alternate=NO;[view setNeedsDisplay:YES];settle();
            require(counter(call,"pixelFailures")>failed,"throwing updateLayer did not reach the failure path");
            view.failUpdate=NO;[view setNeedsDisplay:YES];
            pumpUntil(^{return surface || mak4_status_receive_pixels(receiver,0,&owner,&identity,&surface,nullptr)==KERN_SUCCESS;});
            require(surface,"content change after render failure did not recover");
            CFRelease(surface);surface=nullptr;
            view.alternate=YES;[view setNeedsDisplay:YES];
            pumpUntil(^{return surface || mak4_status_receive_pixels(receiver,0,&owner,&identity,&surface,nullptr)==KERN_SUCCESS;});
            CFRelease(surface);surface=nullptr;
            mach_port_limits_t limits={1};
            require(mach_port_set_attributes(mach_task_self(),receiver,MACH_PORT_LIMITS_INFO,(mach_port_info_t)&limits,MACH_PORT_LIMITS_INFO_COUNT)==KERN_SUCCESS,"cannot limit fixture queue");
            view.alternate=NO;[view setNeedsDisplay:YES];settle();
            view.alternate=YES;[view setNeedsDisplay:YES];
            pumpUntil(^{return retryNeeded;});
            require(mak4_status_receive_pixels(receiver,0,&owner,&identity,&surface,nullptr)==KERN_SUCCESS,"queued frame missing during pressure test");
            CFRelease(surface);surface=nullptr;
            [NSDistributedNotificationCenter.defaultCenter postNotificationName:remoteSurface::channel(@"org.mak4.panel.status-pixels-ready") object:[NSString stringWithFormat:@"%d",getpid()] userInfo:nil deliverImmediately:YES];
            pumpUntil(^{return surface || mak4_status_receive_pixels(receiver,0,&owner,&identity,&surface,nullptr)==KERN_SUCCESS;});
            require(surface,"queue-pressure retry did not publish the latest frame");
            CFRelease(surface);surface=nullptr;
            unsigned idleRenders=counter(call,"pixelRenders");settle();
            require(counter(call,"pixelRenders")==idleRenders,"idle windowless owner keeps rendering");
            require([[NSSet setWithArray:NSApp.windows] isSubsetOfSet:before],"conversion created an AppKit source window");
            require(strstr(call("verify",""),"sourceContexts=0"),"conversion published a source layer context");
            // A forwarded press on an item with a menu presents it from the slot.
            NSMenu *menu=[NSMenu new];[menu addItemWithTitle:@"Fixture" action:nil keyEquivalent:@""];item.menu=menu;
            NSTimer *cancel=[NSTimer timerWithTimeInterval:.2 repeats:NO block:^(NSTimer *){[menu cancelTracking];}];
            [NSRunLoop.mainRunLoop addTimer:cancel forMode:NSRunLoopCommonModes];
            unsigned presented=counter(call,"presents");
            NSString *press=[NSString stringWithFormat:@"%llu 1 10 24 0 0",ownedIdentity];
            require(!strncmp(call("remote-input",press.UTF8String),"PASS:",5),"remote-input press failed");
            require(counter(call,"presents")==presented+1,"forwarded press did not present the item's menu");
            item.menu=nil;
            call("restore","");
            require(view.window==native && native.windowNumber>0 && fixed.active && NSEqualRects(view.frame,saved),"windowless owner restoration differs");
            native=view.window;parent=view.superview;
            slot=remoteSurface::encode(@[@{@"window":@(native.windowNumber),@"frame":NSStringFromRect(NSMakeRect(970,800,30,48)),@"visible":@YES,@"scale":@(native.backingScaleFactor)}]);
            require(registered(),"restored item is not registered with WindowServer again");
            // A third-party custom view, declaring nothing, converts with customViews.
            view.ownedTray=NO;view.windowlessTray=NO;view.alternate=NO;view.layer.backgroundColor=nil;
            sink=[KVOSink new];[view addObserver:sink forKeyPath:@"alternate" options:0 context:nullptr];
            require(strncmp(call("set",directory.UTF8String),"ERROR",5),"custom status set failed");
            uint64_t customIdentity=[ownState(item)[@"identity"] unsignedLongLongValue];
            require(customIdentity>UINT32_MAX,"custom identity depends on a native model window");
            slot=remoteSurface::encode(@[@{@"window":@(customIdentity),@"frame":NSStringFromRect(NSMakeRect(970,800,30,48)),@"visible":@YES,@"scale":@(native.backingScaleFactor)}]);
            call("remote-status-layout",layout.UTF8String);
            call("remote-layout",slot.UTF8String);
            try{pumpUntil(^{return surface || mak4_status_receive_pixels(receiver,0,&owner,&identity,&surface,nullptr)==KERN_SUCCESS;});}
            catch(const std::exception &){fprintf(stderr,"custom frame: %s",call("verify",""));throw;}
            require(counter(call,"raster")==1 && view.window==nil && view.superview==nil,"third-party custom view did not convert");
            require(NSHeight(view.bounds)==NSHeight(saved),"generic tray content was stretched instead of centred");
            CFRelease(surface);surface=nullptr;
            // A drawRect: view under KVO repaints into a new frame when its state changes.
            view.alternate=YES;[view setNeedsDisplay:YES];

            try{pumpUntil(^{return surface || mak4_status_receive_pixels(receiver,0,&owner,&identity,&surface,nullptr)==KERN_SUCCESS;});}
            catch(const std::exception &){fprintf(stderr,"custom repaint: %s",call("verify",""));throw;}
            require(IOSurfaceLock(surface,kIOSurfaceLockReadOnly,nullptr)==kIOReturnSuccess,"custom repaint lock failed");
            const unsigned char *painted=(const unsigned char *)IOSurfaceGetBaseAddress(surface);
            size_t centre=(IOSurfaceGetHeight(surface)/2)*IOSurfaceGetBytesPerRow(surface);
            bool blue=painted[centre]==255 && painted[centre+2]==0 && painted[centre+3]==255;
            IOSurfaceUnlock(surface,kIOSurfaceLockReadOnly,nullptr);CFRelease(surface);surface=nullptr;
            require(blue,"custom drawRect: repaint did not reach the panel");
            failed=counter(call,"pixelFailures");
            view.failDraw=YES;view.alternate=NO;[view setNeedsDisplay:YES];settle();
            require(counter(call,"pixelFailures")>failed,"throwing render did not reach the failure path");
            view.failDraw=NO;[view setNeedsDisplay:YES];
            pumpUntil(^{return surface || mak4_status_receive_pixels(receiver,0,&owner,&identity,&surface,nullptr)==KERN_SUCCESS;});
            require(surface,"content change after drawing exception did not recover");
            CFRelease(surface);surface=nullptr;
            view.alternate=NO;
            // The host's tray cell: the view keeps its width, centred where it is drawn, so input still lands on it.
            CGFloat customWidth=NSWidth(view.frame),customCell=customWidth+10,customScale=native.backingScaleFactor;
            auto cellSlot=^NSString *(id cell){
                NSMutableDictionary *placement=[@{@"window":@(customIdentity),@"frame":NSStringFromRect(NSMakeRect(970,800,customCell,48)),@"visible":@YES,@"scale":@(customScale)} mutableCopy];
                if(cell)placement[@"cell"]=cell;
                return remoteSurface::encode(@[placement]);
            };
            call("remote-layout",cellSlot(NSStringFromSize(NSMakeSize(customCell,48))).UTF8String);
            try{pumpUntil(^{
                IOSurfaceRef next=nullptr;
                while(mak4_status_receive_pixels(receiver,0,&owner,&identity,&next,nullptr)==KERN_SUCCESS){
                    if(IOSurfaceGetWidth(next)==(size_t)ceil(customCell*customScale)){if(surface)CFRelease(surface);surface=next;}else CFRelease(next);
                }
                return surface!=nullptr;
            });}
            catch(const std::exception &){fprintf(stderr,"custom cell: %s",call("verify",""));throw;}
            CFRelease(surface);surface=nullptr;
            require(NSWidth(view.frame)==customWidth,"a host cell resized a custom view");
            // Malformed cells, or none from an older host, leave the last cell.
            unsigned cellRenders=counter(call,"pixelRenders");
            call("remote-layout",cellSlot(@"{-4, 48}").UTF8String);call("remote-layout",cellSlot(@7).UTF8String);call("remote-layout",cellSlot(nil).UTF8String);settle();
            require(counter(call,"pixelRenders")==cellRenders,"a malformed cell changed the item");
            unsigned clicked=view.clicks;
            NSString *customPress=[NSString stringWithFormat:@"%llu 1 10 24 0 0",customIdentity];
            require(!strncmp(call("remote-input",customPress.UTF8String),"PASS:",5),"custom remote-input failed");
            require(view.clicks==clicked+1,"forwarded press did not reach the custom view");
            require(view.pressedAt.x==10-round(5*customScale)/customScale && view.pressedAt.y==NSMidY(view.bounds),"a press in the cell missed where the custom view is drawn");
            // Its popover shows from the slot through an anchor WindowServer does not know.
            settle();
            NSWindow *bubble=view.popover.contentViewController.view.window;
            require(view.popover.shown && bubble.visible,"custom view popover did not show from the slot");
            require(fabs(NSMidX(bubble.frame)-(970+customCell/2))<=1,"custom view popover is not centred on its item");
            require(bubble.parentWindow && bubble.parentWindow.windowNumber<=0,"popover anchor has a WindowServer window");
            [view.popover close];
            [view removeObserver:sink forKeyPath:@"alternate"];
            sink=nil;
            [NSNotificationCenter.defaultCenter postNotificationName:NSWindowWillCloseNotification object:native];
            require(!native.visible && !view.window && native.windowNumber==-1,"raster close recreated its retired source");
            [native orderFrontRegardless];settle();
            require(!view.window && native.windowNumber==-1,"retained raster recreated native backing");
            call("restore","");
            require(view.window==native && view.superview==parent && fixed.active,"custom view restoration differs");
            // A plain button is drawn by the panel too: no window, its width from the item's
            // length, centred in the cell, the press judged as its cell would, exact restoration.
            NSStatusItem *plain=[NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
            plain.button.title=@"Plain";
            StatusAction *target=[StatusAction new];plain.button.target=target;plain.button.action=@selector(invoke:);
            settle();
            NSButton *button=plain.button;NSView *wrapper=button.superview,*wrapperParent=wrapper.superview;
            NSWindow *plainNative=button.window;Class buttonClass=object_getClass(button);
            require(plainNative && wrapperParent && wrapper.subviews.count==1,"fixture plain item missing");
            CGFloat plainWidth=NSWidth(wrapper.frame),scale=plainNative.backingScaleFactor;
            NSSet *plainBefore=[NSSet setWithArray:NSApp.windows];
            require(strncmp(call("set",directory.UTF8String),"ERROR",5),"plain button set failed");
            auto lifecycleState=(NSDictionary *(*)(NSStatusItem *))dlsym(library,"mak4_status_lifecycle_state");
            require(lifecycleState,"lifecycle state entry unavailable");
            NSDictionary *plainState=lifecycleState(plain);
            uint64_t plainIdentity=[plainState[@"identity"] unsignedLongLongValue];
            require(plainIdentity>UINT32_MAX,"plain item identity depends on its native window");
            wrapper=plainState[@"root"];
            call("remote-status-layout",layout.UTF8String);
            __block CGFloat expectedPlainWidth=plainWidth;
            auto plainSlot=^NSString *(CGFloat width){
                expectedPlainWidth=width;
                return remoteSurface::encode(@[@{@"window":@(plainIdentity),@"frame":NSStringFromRect(NSMakeRect(900,800,width,48)),@"cell":NSStringFromSize(NSMakeSize(width,48)),@"visible":@YES,@"scale":@(scale)}]);
            };
            call("remote-layout",plainSlot(plainWidth).UTF8String);
            // Frames of this item only, newest last.
            auto plainFrame=^IOSurfaceRef(void){
                __block IOSurfaceRef got=nullptr;
                pumpUntil(^{
                    IOSurfaceRef next=nullptr;
                    while(mak4_status_receive_pixels(receiver,0,&owner,&identity,&next,nullptr)==KERN_SUCCESS){
                        if(identity==plainIdentity && IOSurfaceGetWidth(next)==(size_t)ceil(expectedPlainWidth*scale)){if(got)CFRelease(got);got=next;}else CFRelease(next);
                    }
                    return got!=nullptr;
                });
                return got;
            };
            auto ink=^unsigned long(IOSurfaceRef frame,size_t *top){
                IOSurfaceLock(frame,kIOSurfaceLockReadOnly,nullptr);
                const unsigned char *p=(const unsigned char *)IOSurfaceGetBaseAddress(frame);
                size_t row=IOSurfaceGetBytesPerRow(frame);unsigned long sum=0;*top=SIZE_MAX;
                for(size_t y=0;y<IOSurfaceGetHeight(frame);y++)for(size_t x=0;x<IOSurfaceGetWidth(frame);x++)
                    if(p[y*row+x*4+3]){sum+=p[y*row+x*4]+p[y*row+x*4+1]+p[y*row+x*4+2];if(*top==SIZE_MAX)*top=y;}
                IOSurfaceUnlock(frame,kIOSurfaceLockReadOnly,nullptr);
                return sum;
            };
            IOSurfaceRef frame;
            try{frame=plainFrame();}
            catch(const std::exception &){fprintf(stderr,"plain frame: %s",call("verify",""));throw;}
            require(wrapper.superview==nil && !button.window && [[NSSet setWithArray:NSApp.windows] isSubsetOfSet:plainBefore],"plain button kept a parent or made a window");
            require(IOSurfaceGetWidth(frame)==(size_t)ceil(plainWidth*scale) && IOSurfaceGetHeight(frame)==(size_t)ceil(48*scale),"plain button cell size differs");
            size_t top=0;unsigned long plainInk=ink(frame,&top);
            require(plainInk>0 && top>=(size_t)(12*scale),"plain button is not drawn centred in its cell");
            CFRelease(frame);
            auto plainRegistered=[&]{return [[object_getIvar(plain,class_getInstanceVariable(NSStatusItem.class,"_cgsItem")) valueForKey:@"installed"] boolValue];};
            require(!plainRegistered(),"a windowless plain button is still registered with WindowServer");
            NSString *accessibleIdentity=@(plainIdentity).stringValue;
            unsigned accessibleActions=actions;
            button.enabled=NO;
            require(!strncmp(call("remote-ax",accessibleIdentity.UTF8String),"ERROR:",6) && actions==accessibleActions,"disabled accessibility action ran");
            button.enabled=YES;
            const char *axReply=call("remote-ax",accessibleIdentity.UTF8String);
            if(strncmp(axReply,"PASS:",5))fprintf(stderr,"accessibility reply: %s",axReply);
            require(!strncmp(axReply,"PASS:",5),"accessibility press was refused after enabling");
            pumpUntil(^{return actions==accessibleActions+1;});
            require(!strncmp(call("remote-ax","0 invalid"),"ERROR:",6) && actions==accessibleActions+1,"malformed accessibility identity acted");
            plain.visible=NO;settle();
            require(!strncmp(call("remote-ax",accessibleIdentity.UTF8String),"ERROR:",6),"hidden item accepted accessibility action");
            plain.visible=YES;settle();
            require(!strncmp(call("remote-ax",accessibleIdentity.UTF8String),"PASS:",5),"accessibility press was refused after showing");
            pumpUntil(^{return actions==accessibleActions+2;});
            // A press lights the cell (Icon.active) and the release sends the action once.
            unsigned acted=actions;
            NSString *down=[NSString stringWithFormat:@"%ld 1 10 24 1 0",(long)plainIdentity];
            NSString *up=[NSString stringWithFormat:@"%ld 2 10 24 1.1 0",(long)plainIdentity];
            require(!strncmp(call("remote-input",down.UTF8String),"PASS:",5),"plain button press failed");
            require(actions==acted,"plain button acted on the press with a release mask");
            frame=plainFrame();require(ink(frame,&top)>plainInk,"a held plain button is not drawn with Icon.active");CFRelease(frame);
            require(!strncmp(call("remote-input",up.UTF8String),"PASS:",5),"plain button release failed");
            require(actions==acted+1,"plain button release did not send its action once");
            frame=plainFrame();require(ink(frame,&top)==plainInk,"Icon.active stayed on after release");CFRelease(frame);
            // A right press acts only when the button's mask names it.
            NSString *rightDown=[NSString stringWithFormat:@"%ld 3 10 24 2 0",(long)plainIdentity];
            NSString *rightUp=[NSString stringWithFormat:@"%ld 4 10 24 2.1 0",(long)plainIdentity];
            call("remote-input",rightDown.UTF8String);call("remote-input",rightUp.UTF8String);
            require(actions==acted+1,"a right press acted without a right-mouse mask");
            [button sendActionOn:NSEventMaskLeftMouseUp|NSEventMaskRightMouseUp];
            call("remote-input",rightDown.UTF8String);call("remote-input",rightUp.UTF8String);
            require(actions==acted+2,"a right release did not act with a right-mouse mask");
            while(mak4_status_receive_pixels(receiver,0,&owner,&identity,&frame,nullptr)==KERN_SUCCESS)CFRelease(frame);
            // A longer title widens the item without a window.
            plain.button.title=@"Plain and longer";settle();
            CGFloat wider=NSWidth(wrapper.frame);
            require(wider>plainWidth,"a windowless plain button did not follow its title's length");
            call("remote-layout",plainSlot(wider).UTF8String);
            frame=plainFrame();
            require(IOSurfaceGetWidth(frame)==(size_t)ceil(wider*scale),"a wider plain button kept its old cell");
            CFRelease(frame);
            // A host cell wider than the button: the button is drawn centred in all of it.
            CGFloat plainCell=ceil(wider)+16;
            expectedPlainWidth=plainCell;
            call("remote-layout",remoteSurface::encode(@[@{@"window":@(plainIdentity),@"frame":NSStringFromRect(NSMakeRect(900,800,plainCell,48)),
                @"visible":@YES,@"scale":@(scale),@"cell":NSStringFromSize(NSMakeSize(plainCell,48))}]).UTF8String);
            frame=plainFrame();
            size_t frameWidth=IOSurfaceGetWidth(frame),first=SIZE_MAX,last=0;
            IOSurfaceLock(frame,kIOSurfaceLockReadOnly,nullptr);
            const unsigned char *cellPixels=(const unsigned char *)IOSurfaceGetBaseAddress(frame);
            for(size_t y=0;y<IOSurfaceGetHeight(frame);y++)for(size_t x=0;x<frameWidth;x++)
                if(cellPixels[y*IOSurfaceGetBytesPerRow(frame)+x*4+3]){first=std::min(first,x);last=std::max(last,x);}
            IOSurfaceUnlock(frame,kIOSurfaceLockReadOnly,nullptr);CFRelease(frame);
            require(frameWidth==(size_t)ceil(plainCell*scale),"a plain button ignored its host cell");
            NSViewController *bubbleContent=[NSViewController new];bubbleContent.view=[[NSView alloc] initWithFrame:NSMakeRect(0,0,160,60)];
            NSPopover *plainPopover=[NSPopover new];plainPopover.contentViewController=bubbleContent;
            plainPopover.behavior=NSPopoverBehaviorApplicationDefined;plainPopover.animates=NO;
            [plainPopover showRelativeToRect:button.bounds ofView:button preferredEdge:NSRectEdgeMinY];settle();
            NSRect plainBubble=bubbleContent.view.window.frame;bool plainShown=plainPopover.shown;[plainPopover close];
            require(plainShown && fabs(NSMidX(plainBubble)-(900+plainCell/2))<=1 && NSMaxY(plainBubble)<=800+1,"plain button's popover is not under where it is drawn");
            require(first!=SIZE_MAX && first>=(size_t)(7*scale) && labs((long)first-(long)(frameWidth-1-last))<=(long)ceil(scale)+1,"plain button is not centred in its host cell");
            // A button naming a panel applet (an associated object, as icons.cpp sets on the
            // input menu's) publishes it, and once the host draws it nothing renders.
            __block NSString *trayMessage=nil;
            id trayObserver=[NSDistributedNotificationCenter.defaultCenter addObserverForName:remoteSurface::channel(@"org.mak4.panel.tray-surfaces") object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){trayMessage=note.object;}];
            objc_setAssociatedObject(button,sel_registerName("mak4TrayApplet"),@"keyboard",OBJC_ASSOCIATION_RETAIN_NONATOMIC);
            [button setNeedsDisplay:YES];
            pumpUntil(^{return (BOOL)[trayMessage containsString:@"\"applet\":\"keyboard\""];});
            [NSDistributedNotificationCenter.defaultCenter removeObserver:trayObserver];
            NSString *drawn=remoteSurface::encode(@[@{@"window":@(plainIdentity),@"frame":NSStringFromRect(NSMakeRect(900,800,wider,48)),@"visible":@YES,@"scale":@(scale),@"drawn":@YES}]);
            call("remote-layout",drawn.UTF8String);settle();
            unsigned panelRenders=counter(call,"pixelRenders");
            plain.button.title=@"Plain";settle();
            require(counter(call,"pixelRenders")==panelRenders && strstr(call("verify",""),"=panel"),"a panel-drawn plain button still renders");
            objc_setAssociatedObject(button,sel_registerName("mak4TrayApplet"),nil,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
            call("restore","");
            require(button.window && button.window!=plainNative && plain.button==button && object_getClass(button)==buttonClass,"plain button restoration differs");
            require(!strncmp(call("remote-ax",accessibleIdentity.UTF8String),"ERROR:",6),"retired runtime accepted a stale accessibility request");
            require(wrapper.appearance==nil && plainRegistered(),"restored plain button kept panel state");
            require(strncmp(call("set",directory.UTF8String),"ERROR",5),"plain close fixture set failed");
            [NSStatusBar.systemStatusBar removeStatusItem:plain];
            call("refresh","");
            require(!strncmp(call("remote-ax",accessibleIdentity.UTF8String),"ERROR:",6),"removed item accepted a stale accessibility request");
            call("restore","");
        }@finally{
            if(sink)[view removeObserver:sink forKeyPath:@"alternate"];
            [NSDistributedNotificationCenter.defaultCenter removeObserver:retryObserver];
            call("restore","");[NSStatusBar.systemStatusBar removeStatusItem:item];
            mak4_status_pixels_close(receiver);
            [NSFileManager.defaultManager removeItemAtPath:directory error:nil];
        }
        puts("PASS: windowless owned, custom and plain-button status items publish changed IOSurfaces, suppress identical pixels, create no source window/context, judge presses and restore their native parents and constraints");return 0;
    }
    if(argc==4 && !strcmp(argv[3],"--owned-tray-only")){
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        mach_port_t receiver=MACH_PORT_NULL;
        require(mak4_status_pixels_listen(remoteSurface::channel(@"org.mak4.panel.status-pixels").UTF8String,&receiver)==KERN_SUCCESS,"fixture receiver registration failed");
        Class module=objc_allocateClassPair(NSPanel.class,"ControlCenterApp.ModuleWindow",0);
        require(module,"cannot create disposable module window class");
        class_addMethod(module,@selector(constrainFrameRect:toScreen:),imp_implementationWithBlock(^NSRect(id,NSRect frame,NSScreen *){return frame;}),
            method_getTypeEncoding(class_getInstanceMethod(NSWindow.class,@selector(constrainFrameRect:toScreen:))));
        objc_registerClassPair(module);
        void *library=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);require(library,"status runtime load failed");
        Call call=(Call)dlsym(library,"mak4_menubar_status_call");
        NSString *directory=[NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
        [NSFileManager.defaultManager createDirectoryAtPath:directory withIntermediateDirectories:YES attributes:nil error:nil];
        NSStatusItem *item=[NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
        CustomStatusView *view=[[CustomStatusView alloc] initWithFrame:NSMakeRect(0,0,22,22)];view.ownedTray=YES;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        item.view=view;
#pragma clang diagnostic pop
        NSWindow *native=view.window;NSView *parent=view.superview,*root=native.contentView;NSRect frame=view.frame;
        NSLayoutConstraint *fixed=[view.heightAnchor constraintEqualToConstant:22];fixed.active=YES;
        [native orderFrontRegardless];
        writeConfig(directory,@{@"location":@"top",@"thickness":@48,@"integrated":@YES,@"windowlessButtons":@NO,@"customViews":@YES});
        Method monitor=class_getClassMethod(NSEvent.class,@selector(addGlobalMonitorForEventsMatchingMask:handler:));
        IMP nativeMonitor=method_getImplementation(monitor);
        require(strncmp(call("set",directory.UTF8String),"ERROR",5),"owned tray set failed");
        require(method_getImplementation(monitor)!=nativeMonitor,"hosted item presses still reach global monitors");
        NSRect screen=NSScreen.mainScreen.frame;
        NSString *layout=[NSString stringWithFormat:@"%d %g %g 48 1",getpid(),NSMaxX(screen)-100,NSMaxY(screen)-100];
        [NSDistributedNotificationCenter.defaultCenter postNotificationName:remoteSurface::channel(@"org.mak4.panel.status-layout") object:layout userInfo:nil deliverImmediately:YES];
        pumpUntil(^{return view.window!=native && NSWidth(view.bounds)==30 && NSHeight(view.bounds)==48;});
        require(!fixed.active && view.translatesAutoresizingMaskIntoConstraints,"native icon constraints still control owned hitbox");
        require(native.contentView==root && view.superview!=parent,"owned view did not leave native hierarchy");
        NSWindow *host=view.window;
        require(NSMaxX(host.frame)<NSMinX(screen) && NSMaxY(host.frame)<NSMinY(screen),"tray source still occupies the visible panel");
        require([[host.contentView.layer valueForKey:@"context"] valueForKey:@"contextId"]!=nil,"tray source has no live layer context");
        for(CGFloat x:{.5,29.5})for(CGFloat y:{.5,47.5})
            require([host.contentView hitTest:NSMakePoint(x,y)]==view,"KDE cell corner is not clickable");
        // WindowServer gives a source placed at its slot that slot's clicks; post them straight to it.
        // The host publishes the popup edge with the slot: here a floating panel's, largeSpacing below.
        auto deliver=^(NSWindow *window,NSRect at,NSEventType type){
            NSString *placed=remoteSurface::encode(@[@{@"window":@(window.windowNumber),@"frame":NSStringFromRect(at),@"visible":@YES,@"popup":@(NSMinY(at)-8)}]);
            require(!strncmp(call("remote-layout",placed.UTF8String),"PASS:",5),"source layout failed");
            [NSApp postEvent:[NSEvent mouseEventWithType:type location:NSMakePoint(15,24) modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
                windowNumber:window.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1] atStart:NO];
        };
        view.trackRelease=YES;
        for(NSEventType type:{NSEventTypeLeftMouseDown,NSEventTypeLeftMouseUp})
            deliver(host,NSMakeRect(NSMaxX(screen)-130,NSMaxY(screen)-100,30,48),type);
        pumpUntil(^{return view.clicks>0;});
        require(view.releaseInside && view.currentEventMatches,"hosted tray gesture lost tracking release or currentEvent");
        view.trackRelease=NO;view.moduleSize=NSMakeSize(200,200);
        NSRect slot=NSMakeRect(700,500,30,48);
        deliver(host,slot,NSEventTypeLeftMouseDown);
        call("refresh","");
        pumpUntil(^{return view.clicks>1;});
        require(view.module.visible,"hosted tray popup did not open");
        // The module meets the published edge; it has no inset.
        require(fabs(NSMaxY(view.module.frame)-(NSMinY(slot)-8))<.01,"tray popup does not meet the host's popup edge");
        // Switching to another module item while this one's module is open.
        [view.module orderFrontRegardless];
        NSStatusItem *otherItem=[NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
        CustomStatusView *other=[[CustomStatusView alloc] initWithFrame:NSMakeRect(0,0,22,22)];other.ownedTray=YES;
        other.moduleSize=NSMakeSize(200,200);other.previous=view;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        otherItem.view=other;
#pragma clang diagnostic pop
        call("refresh","");
        pumpUntil(^{return NSMaxX(other.window.frame)<NSMinX(screen) && NSHeight(other.bounds)==48;});
        NSRect otherSlot=NSMakeRect(640,500,30,48);
        deliver(other.window,otherSlot,NSEventTypeLeftMouseDown);
        pumpUntil(^{return other.clicks>0;});
        require(fabs(NSMaxY(other.module.frame)-(NSMinY(otherSlot)-8))<.01,"switching tray items left the new module away from the panel body");
        [other.module orderOut:nil];
        [NSStatusBar.systemStatusBar removeStatusItem:otherItem];
        [view.module orderOut:nil];
        // A legacy custom view whose root follows a status window clipped to 0x0 (no native
        // menu-bar outputs): the content draws centred on a 0-high root, out of hit testing.
        NSStatusItem *legacyItem=[NSStatusBar.systemStatusBar statusItemWithLength:30];
        CustomStatusView *legacy=[[CustomStatusView alloc] initWithFrame:NSMakeRect(0,0,30,22)];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        legacyItem.view=legacy;
#pragma clang diagnostic pop
        // A third-party custom view is drawn by the panel: no source window, input forwarded.
        NSInteger legacyNative=legacy.window.windowNumber;
        call("refresh","");
        pumpUntil(^{return legacy.window==nil && legacy.superview==nil;});
        unsigned legacyClicks=legacy.clicks;
        NSString *legacyPress=[NSString stringWithFormat:@"%ld 1 15 24 0 0",(long)legacyNative];
        require(!strncmp(call("remote-input",legacyPress.UTF8String),"PASS:",5),"remote-input to a custom item failed");
        require(legacy.clicks>legacyClicks,"a forwarded press on a custom item did not reach its view");
        [legacy.popover close];
        [NSStatusBar.systemStatusBar removeStatusItem:legacyItem];
        NSStatusItem *menuItem=[NSStatusBar.systemStatusBar statusItemWithLength:30];
        menuItem.button.title=@"M";
        StatusAction *delegate=[StatusAction new];
        NSMenu *menu=[NSMenu new];[menu addItemWithTitle:@"Rehosted" action:nil keyEquivalent:@""];menu.delegate=delegate;menuItem.menu=menu;
        call("refresh","");
        pumpUntil(^{return menuItem.button.window!=nil && NSMaxX(menuItem.button.window.frame)<NSMinX(screen);});
        NSWindow *menuHost=menuItem.button.window;
        // A press elsewhere on the panel closes the menu at once, as the Global Menu does,
        // instead of through AppKit's outside-press fade.
        __block double pressed=0;menuClosed=0;
        __block bool activeCopy=false,boxed=true;
        auto activeLayer=^CALayer *(void){
            for(CALayer *layer in menuHost.contentView.layer.sublayers)if(layer.zPosition==1 && layer.contents)return layer;
            return (CALayer *)nil;
        };
        onOpen=^(NSMenu *){
            activeCopy=activeLayer() && !activeLayer().hidden;boxed=menuItem.button.isHighlighted;
            after(100,^{
                pressed=NSProcessInfo.processInfo.systemUptime;
                [NSApp postEvent:[NSEvent mouseEventWithType:NSEventTypeLeftMouseDown location:NSMakePoint(NSMidX(screen),NSMaxY(screen)-10) modifierFlags:0
                    timestamp:pressed windowNumber:0 context:nil eventNumber:0 clickCount:1 pressure:1] atStart:NO];
            });
        };
        deliver(menuHost,slot,NSEventTypeLeftMouseDown);
        pumpUntil(^{return menuClosed>0;});
        onOpen=nil;
        require(menuClosed-pressed<.1,"a press on the panel faded the tray menu out instead of closing it");
        require(activeCopy && !boxed,"an open tray menu showed AppKit's selection box instead of Icon.active");
        require(!activeLayer() || activeLayer().hidden,"Icon.active stayed on after the tray menu closed");
        // An app-opened menu: AppKit highlights the button cell for the whole tracking.
        StatusPopup *popup=[StatusPopup new];popup.item=menuItem;popup.menu=menu;
        menuItem.menu=nil;menuItem.button.target=popup;menuItem.button.action=@selector(open:);
        menuClosed=0;__block bool cellLit=true;
        onOpen=^(NSMenu *open){
            activeCopy=activeLayer() && !activeLayer().hidden;cellLit=((NSCell *)menuItem.button.cell).isHighlighted;
            after(100,^{[open cancelTrackingWithoutAnimation];});
        };
        // A whole click: the cell tracks the press until its release.
        deliver(menuHost,slot,NSEventTypeLeftMouseDown);
        deliver(menuHost,slot,NSEventTypeLeftMouseUp);
        pumpUntil(^{return menuClosed>0;});
        onOpen=nil;
        require(activeCopy && !cellLit,"an app-opened tray menu showed AppKit's cell highlight instead of Icon.active");
        NSString *nativeLayout=remoteSurface::encode(@[@{@"window":@(host.windowNumber),@"frame":NSStringFromRect(slot),@"visible":@YES}]);
        require(!strncmp(call("remote-layout",nativeLayout.UTF8String),"PASS:",5),"native source layout failed");
        require(NSEqualRects(host.frame,slot) && host.visible,"native source did not move to its composed slot");
        require(host.alphaValue==1 && !host.hasShadow,"native source changed client-context alpha or enabled a shadow");
        require(NSEqualRects([host convertRectToScreen:host.contentView.bounds],slot),"AppKit reports a different native source frame");
        {NSRect cellSlot=NSMakeRect(NSMinX(slot)+200,NSMinY(slot),NSWidth(menuHost.frame)-8,NSHeight(slot));
        call("remote-layout",remoteSurface::encode(@[@{@"window":@(menuHost.windowNumber),@"frame":NSStringFromRect(cellSlot),@"visible":@YES}]).UTF8String);settle();
        // A cell narrower than the status window's padded content: the window takes the cell, the button centred.
        NSRect shown=[menuItem.button convertRect:menuItem.button.bounds toView:nil];
        require(NSEqualRects(menuHost.frame,cellSlot) && fabs(NSMidX(shown)-NSWidth(cellSlot)/2)<=1,"a hosted item did not centre in its narrower cell");
        call("remote-layout",remoteSurface::encode(@[@{@"window":@(menuHost.windowNumber),@"frame":NSStringFromRect(slot),@"visible":@YES}]).UTF8String);settle();}
        call("remote-layout","[]");
        require(host.ignoresMouseEvents,"a source without a visible slot still receives input");
        require([[host.contentView.layer valueForKey:@"context"] valueForKey:@"contextId"]!=nil,"hiding input discarded the hosted context");
        [view.module orderOut:nil];
        [NSStatusBar.systemStatusBar removeStatusItem:menuItem];
        call("restore","");
        require(method_getImplementation(monitor)==nativeMonitor,"global monitor registration not restored");
        require(view.superview==parent && native.contentView==root && fixed.active && NSEqualRects(view.frame,frame),"owned view constraints or parent did not restore exactly");
        [NSStatusBar.systemStatusBar removeStatusItem:item];
        [NSFileManager.defaultManager removeItemAtPath:directory error:nil];
        mach_port_mod_refs(mach_task_self(),receiver,MACH_PORT_RIGHT_RECEIVE,-1);
        puts("PASS: 30x48 KDE-owned tray cell, all corners clickable, native constraints retired and restored");return 0;
    }
    if(argc==4 && !strcmp(argv[3],"--tracking-only")){
        // No native bar or foreground activation needed for the host's tracking contract.
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        require(dlopen(argv[1],RTLD_NOW|RTLD_LOCAL),"status runtime load failed");
        unsigned count=0;Class *classes=objc_copyClassList(&count);Class panelClass=Nil;
        for(unsigned i=0;i<count;++i){NSString *name=NSStringFromClass(classes[i]);
            if([name hasPrefix:@"MAK4StatusTest_"] && [name hasSuffix:@"_Panel"])panelClass=classes[i];}
        free(classes);require(panelClass,"status panel class missing");
        NSPanel *host=[[panelClass alloc] initWithContentRect:NSMakeRect(-10000,-10000,52,56)
            styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
        host.releasedWhenClosed=NO;
        [host orderFrontRegardless];
        CustomStatusView *view=[[CustomStatusView alloc] initWithFrame:NSMakeRect(10,17,30,22)];
        [host.contentView addSubview:view];[host setValue:view forKey:@"itemContent"];view.trackRelease=YES;
        for(CGFloat y:{0.5,55.5}){
            NSPoint point=NSMakePoint(26,y);
            [NSApp postEvent:[NSEvent mouseEventWithType:NSEventTypeLeftMouseUp location:point modifierFlags:0
                timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:host.windowNumber context:nil eventNumber:1 clickCount:1 pressure:0] atStart:NO];
            [host sendEvent:[NSEvent mouseEventWithType:NSEventTypeLeftMouseDown location:point modifierFlags:0
                timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:host.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1]];
            require(view.currentEventMatches,"currentEvent retained uncorrected padding coordinates");
            require(view.releaseInside,"tracking loop received release outside native content");
            require(![host valueForKey:@"pressMonitor"],"release left tracking monitor installed");
        }
        [host close];puts("PASS: currentEvent and tracking-loop release corrected at both padding edges");return 0;
    }
    struct Foreground {
        __strong NSRunningApplication *previous=NSWorkspace.sharedWorkspace.frontmostApplication;
        __strong NSWindow *window;
        ~Foreground(){[window close];[previous activateWithOptions:0];}
    } foreground;
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    NSMenu *main=[NSMenu new];NSMenuItem *app=[main addItemWithTitle:@"mak4 test" action:nil keyEquivalent:@""];
    app.submenu=[NSMenu new];NSApp.mainMenu=main;
    [NSApp finishLaunching];
    foreground.window=[[NSWindow alloc] initWithContentRect:NSMakeRect(320,320,240,60) styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
    foreground.window.releasedWhenClosed=NO;foreground.window.title=@"mak4 status tests";
    [foreground.window makeKeyAndOrderFront:nil];[NSApp activateIgnoringOtherApps:YES];settle();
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
    customItem.view=[[CustomStatusView alloc] initWithFrame:NSMakeRect(0,0,30,22)];
    settle();
    CustomStatusView *customView=(CustomStatusView *)customItem.view;NSWindow *customWindow=customView.window;
    NSView *customRoot=customWindow.contentView;NSRect customRootFrame=customRoot.frame,customFrame=customView.frame;
#pragma clang diagnostic pop
    Native menuNative=capture(menuItem),actionNative=capture(actionItem);
    NSStatusItem *retiredItem=nil;NSWindow *retiredWindow=nil;
    NSDate *placementDeadline=[NSDate dateWithTimeIntervalSinceNow:3];
    while((NSIsEmptyRect(windowBounds(menuNative.window)) || NSIsEmptyRect(windowBounds(actionNative.window))) && placementDeadline.timeIntervalSinceNow>0)
        [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.02]];
    if(NSIsEmptyRect(windowBounds(menuNative.window)) || NSIsEmptyRect(windowBounds(actionNative.window))){
        fputs("Native status tests require a visible menu bar; leave fullscreen and rerun.\n",stderr);
        for(NSStatusItem *item in @[menuItem,actionItem,customItem])[NSStatusBar.systemStatusBar removeStatusItem:item];
        [NSFileManager.defaultManager removeItemAtPath:directory error:nil];
        return 2;
    }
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
        writeConfig(directory,@{@"location":@"left"});
        require(!strncmp(call("set",directory.UTF8String),"ERROR",5),"bad location accepted");
        writeConfig(directory,@{@"edge":@"top"});
        require(!strncmp(call("set",directory.UTF8String),"ERROR",5),"legacy edge key accepted");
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
        writeConfig(directory,@{@"location":@"bottom",@"thickness":@40,@"background":@[@0.16,@0.18,@0.2]});
        std::string reply=call("set",directory.UTF8String);
        require(reply.find("hosted=2")!=std::string::npos && reply.find("custom=0")!=std::string::npos,reply.c_str());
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
    check("invalid Oxygen settings preserve hosted status items",[&]{
        NSWindow *host=menuItem.button.window;
        for(NSDictionary *invalid in @[@{@"panelStyle":@"unknown"},@{@"panelAssets":@"/nonexistent/mak4-panel"},@{@"floating":@"yes"}]){
            writeConfig(directory,invalid);
            require(!strncmp(call("set",directory.UTF8String),"ERROR:",6),"invalid panel configuration accepted");
            require(menuItem.button.window==host && host.visible && counter(call,"hosted")==2,"invalid panel configuration unhosted items");
        }
        writeConfig(directory,@{@"location":@"bottom",@"thickness":@40,@"background":@[@0.16,@0.18,@0.2]});
    });
    check("menu pops from the rehosted button in screen coordinates",[&]{
        __block NSRect popup=NSZeroRect;
        onOpen=^(NSMenu *opened){after(150,^{popup=popupFrame();[opened cancelTrackingWithoutAnimation];});};
        [menuItem.button performClick:nil];onOpen=nil;
        NSRect host=menuItem.button.window.frame;
        NSRect button=[menuItem.button.window convertRectToScreen:[menuItem.button convertRect:menuItem.button.bounds toView:nil]];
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
    check("cmd-drag off the native bar is refused safely on rehosted buttons",[&]{
        // A bottom host is outside the native bar, where WindowServer would treat the drag as
        // dragging the item out of the bar (removal for items that allow it).
        unsigned before=actions;
        click(actionItem.button,NSEventModifierFlagCommand);
        [NSApp discardEventsMatchingMask:NSEventMaskAny beforeEvent:nil];
        require(actions==before && counter(call,"unsupported")==1 && counter(call,"drags")==0,"cmd-drag not marked unsupported");
        require(!nativeDragging(actionItem),"native drag started off the bar");
    });
    check("cmd-drag over the native bar runs the native status item drag",[&]{
        NSDictionary *bottom=@{@"location":@"bottom",@"thickness":@40,@"background":@[@0.16,@0.18,@0.2]};
        writeConfig(directory,@{@"location":@"top",@"thickness":@32});
        require(std::string(call("set",directory.UTF8String)).find("hosted=2")!=std::string::npos,"top config not hosted");
        NSWindow *host=actionItem.button.window;
        unsigned before=actions;unsigned long refused=counter(call,"unsupported"),started=counter(call,"drags"),presented=counter(call,"presents");
        for(NSStatusItem *item in @[actionItem,menuItem]){
            DragCursor cursor;cursor.move(item.button);
            __block unsigned opens=0;onOpen=^(NSMenu *opened){++opens;[opened cancelTrackingWithoutAnimation];};
            postOne(item.button,NSEventTypeLeftMouseDown,NSEventModifierFlagCommand);settle();
            require(nativeDragging(item),"native drag not started from the host");
            postOne(item.button,NSEventTypeLeftMouseDragged,NSEventModifierFlagCommand);
            postOne(item.button,NSEventTypeLeftMouseUp,NSEventModifierFlagCommand);
            pumpUntil(^{return !nativeDragging(item);});
            settle();onOpen=nil;
            require(opens==0,"cmd-drag opened the menu");
            require([item.button.window.identifier isEqual:@"mak4.status-preview"] && item.button.window.visible,"item left its host after the drag");
        }
        require(actions==before && counter(call,"presents")==presented,"cmd-drag reached the button");
        require(counter(call,"drags")==started+2 && counter(call,"unsupported")==refused,"drags not counted");
        require(!NSIsEmptyRect(windowBounds(actionNative.window)) && host==actionItem.button.window,"native window or host lost after the drag");
        // Command with another modifier is an ordinary click natively, and so it is here.
        click(actionItem.button,NSEventModifierFlagCommand|NSEventModifierFlagOption);
        require(actions==before+1 && !nativeDragging(actionItem) && counter(call,"drags")==started+2,"cmd-option click not an ordinary click");
        writeConfig(directory,bottom);call("set",directory.UTF8String);
    });
    check("length change relayouts once through the frame event",[&]{
        unsigned long before=counter(call,"layouts");CGFloat width=menuNative.root.frame.size.width;
        menuItem.length=80;
        pumpUntil(^{return menuNative.root.frame.size.width==width+32 && menuItem.button.window.frame.size.width==width+32;});
        unsigned long passes=counter(call,"layouts")-before;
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
        require(passes>=2 && passes<=6,"visibility changes not coalesced");
        require(NSMaxX(actionHost.frame)<=NSMinX(host.frame)+0.5 || NSMaxX(host.frame)<=NSMinX(actionHost.frame)+0.5,"hosts overlap after show");
        if(!NSIsEmptyRect(menuBounds) && !NSIsEmptyRect(actionBounds))
            require((NSMinX(menuBounds)<NSMinX(actionBounds))==(NSMinX(host.frame)<NSMinX(actionHost.frame)),"hosts not in native order after show");
        unsigned long idle=counter(call,"layouts");settle();
        require(counter(call,"layouts")==idle,"visibility change relayouted while idle");
    });
    check("native slot visibility controls hosts even while item.visible stays true",[&]{
        NSWindow *host=menuItem.button.window;
        require(menuItem.visible && host.visible,"visibility fixture not ready");
        [menuNative.window orderOut:nil];
        pumpUntil(^{return !host.visible;});
        require(menuItem.visible && menuItem.button.window==host,"hiding native slot changed item identity or preference");
        [menuNative.window orderFrontRegardless];
        pumpUntil(^{return host.visible;});
        require(menuItem.visible && menuItem.button.window==host,"native reveal did not restore the same host");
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
        onOpen=^(NSMenu *opened){(void)opened;after(80,^{reply=call("set",directory.UTF8String);});};
        [menuItem.button performClick:nil];onOpen=nil;
        require(reply.find("hosted=2")!=std::string::npos,"re-set mid-tracking failed");
        pumpUntil(^{return hostCount()==2;});
        require([menuItem.button.window.identifier isEqual:@"mak4.status-preview"],"menu item not rehosted");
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
        __block bool restored=false;
        onOpen=^(NSMenu *opened){
            if(opened==innerMenu){after(80,^{[opened cancelTrackingWithoutAnimation];});return;}
            after(80,^{[inner.button performClick:nil];call("restore","");restored=true;});
        };
        unsigned long presented=counter(call,"presents");
        auto start=std::chrono::steady_clock::now();
        [menuItem.button performClick:nil];onOpen=nil;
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
    check("a new item is adopted from its window event and removal drops it",[&]{
        unsigned long adopted=counter(call,"adopted"),observers=counter(call,"observers");
        // Created and captured in one turn: the event arrives from the run loop afterwards.
        later=[NSStatusBar.systemStatusBar statusItemWithLength:40];later.button.title=@"New";
        Native laterNative=capture(later);
        pumpUntil(^{return (bool)[later.button.window.identifier isEqual:@"mak4.status-preview"] && later.button.window.visible;});
        require(counter(call,"hosted")==3 && counter(call,"adopted")==adopted+1,"new item not adopted automatically");
        require(counter(call,"observers")==observers+5,"adopted item not watched");
        // Idle: once the new window's own move events settle, nothing relayouts (no timer or rescan).
        settle();unsigned long before=counter(call,"layouts");settle();
        require(counter(call,"layouts")==before,"idle preview kept relayouting");
        require(!strncmp(call("refresh",""),"PASS",4) && counter(call,"hosted")==3,"refresh changed an adopted item");
        NSWindow *host=later.button.window,*native=laterNative.window;
        retiredItem=later;retiredWindow=native;
        [NSStatusBar.systemStatusBar removeStatusItem:later];
        require(counter(call,"hosted")==2 && !host.visible,"removed item not dropped");
        require(object_getClass(later.button)==laterNative.buttonClass,"removed button class not restored");
        // Its closed window stays retained here and still posts occlusion changes.
        [NSNotificationCenter.defaultCenter postNotificationName:NSWindowDidChangeOcclusionStateNotification object:native];
        settle();
        require(counter(call,"hosted")==2 && counter(call,"adopted")==adopted+1 && native.contentView==laterNative.root,"removed window re-adopted");
        later=nil;
    });
    check("after restore and a new set, only the new installation adopts",[&]{
        call("restore","");
        NSStatusItem *offItem=[NSStatusBar.systemStatusBar statusItemWithLength:30];offItem.button.title=@"Off";
        Native offNative=capture(offItem);settle();
        require(offItem.button.window==offNative.window && hostCount()==0 && counter(call,"observers")==0,"item adopted while off");
        call("set",directory.UTF8String);
        require(counter(call,"hosted")==3,"set did not host the item created while off");
        unsigned long adopted=counter(call,"adopted");
        NSStatusItem *onItem=[NSStatusBar.systemStatusBar statusItemWithLength:30];onItem.button.title=@"On";
        pumpUntil(^{return (bool)[onItem.button.window.identifier isEqual:@"mak4.status-preview"];});
        require(counter(call,"hosted")==4 && counter(call,"adopted")==adopted+1,"new installation did not adopt exactly once");
        [NSStatusBar.systemStatusBar removeStatusItem:onItem];[NSStatusBar.systemStatusBar removeStatusItem:offItem];
        settle();
        require(counter(call,"hosted")==2 && counter(call,"adopted")==adopted+1,"removed items re-adopted");
        requireNative(offNative);
    });
    check("a second build retires the first",[&]{
        // A retained removed window can be visible again while AppKit drains its
        // events. The next runtime must not turn it into a current status item.
        [retiredWindow orderFront:nil];
        void *second=dlopen(argv[2],RTLD_NOW|RTLD_LOCAL);require(second,"second build failed to load");
        Call next=(Call)dlsym(second,"mak4_menubar_status_call");
        std::string reply=next("set",directory.UTF8String);
        require(reply.find("hosted=2")!=std::string::npos,"second build did not host");
        require(retiredItem.button.window==retiredWindow,"removed status item was rehosted by the next build");
        [retiredWindow orderOut:nil];retiredItem=nil;retiredWindow=nil;
        require(!strncmp(call("verify",""),"ERROR",5),"first build still live");
        require(strstr(class_getName(object_getClass(menuItem.button)),"MAK4StatusSecond")!=nullptr,"second build proxy missing");
        next("restore","");
        requireNative(menuNative);requireNative(actionNative);
        call("set",directory.UTF8String);
    });
    check("customViews hosts a custom view with its own clicks, popover anchor and exact restore",[&]{
        // Floating at the top: below the native bar, so a Cmd-press is off it, with room below for popovers.
        NSDictionary *plain=floatingPanel(@"top",100,600);
        NSMutableDictionary *config=[plain mutableCopy];config[@"customViews"]=@"yes";writeConfig(directory,config);
        require(!strncmp(call("set",directory.UTF8String),"ERROR",5),"non-boolean customViews accepted");
        config[@"customViews"]=@YES;writeConfig(directory,config);
        std::string reply=call("set",directory.UTF8String);
        require(reply.find("hosted=3")!=std::string::npos && reply.find("custom=1")!=std::string::npos,reply.c_str());
        NSWindow *host=customView.window;
        require([host.identifier isEqual:@"mak4.status-preview"] && host.visible && customWindow.contentView!=customRoot,"custom root not rehosted");
        require(customRoot.frame.origin.y==round((40-customRootFrame.size.height)/2) && NSEqualRects(customView.frame,customFrame),"custom content not centred unchanged");
        // Hosts of all three items stay disjoint.
        NSArray<NSWindow *> *hosts=@[menuItem.button.window,actionItem.button.window,host];
        for(NSWindow *a in hosts)for(NSWindow *b in hosts)if(a!=b)require(NSMaxX(a.frame)<=NSMinX(b.frame)+0.5 || NSMaxX(b.frame)<=NSMinX(a.frame)+0.5,"custom host overlaps");
        auto anchoredTo=[&](NSWindow *host){
            NSWindow *window=customView.popover.contentViewController.view.window;
            NSRect source=[host convertRectToScreen:[customView convertRect:customView.bounds toView:nil]],frame=window.frame;
            return window.visible && NSMaxX(frame)>=NSMinX(source) && NSMinX(frame)<=NSMaxX(source) && fabs(NSMaxY(frame)-NSMinY(source))<40;
        };
        auto anchored=[&]{return anchoredTo(host);};
        unsigned clicks=customView.clicks;
        click(customView,0);pumpUntil(^{return (bool)customView.popover.shown;});
        require(customView.clicks==clicks+1 && anchored(),"custom click/popover not anchored to the host");
        [customView.popover close];settle();
        unsigned long refused=counter(call,"unsupported");
        click(customView,NSEventModifierFlagCommand);
        require(customView.clicks==clicks+1 && counter(call,"unsupported")==refused+1 && !customView.popover.shown,"cmd-press reached the custom view");
        // Over the native bar the press starts the native drag; the view sees none of the gesture.
        NSMutableDictionary *top=[config mutableCopy];top[@"floating"]=@NO;top[@"thickness"]=@32;writeConfig(directory,top);
        call("set",directory.UTF8String);
        unsigned long started=counter(call,"drags");
        DragCursor cursor;cursor.move(customView);
        postOne(customView,NSEventTypeLeftMouseDown,NSEventModifierFlagCommand);settle();
        require(nativeDragging(customItem) && customView.clicks==clicks+1,"custom cmd-press did not start the native drag");
        postOne(customView,NSEventTypeLeftMouseDragged,NSEventModifierFlagCommand);
        postOne(customView,NSEventTypeLeftMouseUp,NSEventModifierFlagCommand);
        pumpUntil(^{return !nativeDragging(customItem);});
        settle();
        require(customView.clicks==clicks+1 && !customView.popover.shown && counter(call,"drags")==started+1,"custom drag reached the view");
        click(customView,0);pumpUntil(^{return (bool)customView.popover.shown;});
        require(customView.clicks==clicks+2 && anchoredTo(customView.window),"custom view not clickable after the drag");
        [customView.popover close];settle();clicks=customView.clicks;
        writeConfig(directory,config);call("set",directory.UTF8String);host=customView.window;
        // Restore with the popover open: the view returns to its native window and the open
        // popover must not stay attached to the closed host.
        [customView show];pumpUntil(^{return (bool)customView.popover.shown;});
        call("restore","");settle();
        NSWindow *popoverWindow=customView.popover.contentViewController.view.window;
        require(customWindow.contentView==customRoot && customView.window==customWindow && NSEqualRects(customRoot.frame,customRootFrame),"custom root not restored");
        // An open popover moves with its item, still attached to it, like the native one.
        NSRect source=windowBounds(customWindow);
        require(customView.popover.shown && popoverWindow.visible && popoverWindow.parentWindow==customWindow,"popover not carried to the native window");
        require(NSMaxX(popoverWindow.frame)>=NSMinX(source) && NSMinX(popoverWindow.frame)<=NSMaxX(source) && fabs(NSMaxY(popoverWindow.frame)-NSMinY(source))<40,"popover left at the old host");
        // Hosting with a popover open: AppKit closes a popover whose view leaves its window.
        // Nothing may stay on screen at the old place, and the view must still open a new one.
        call("set",directory.UTF8String);settle();
        require(!popoverWindow.visible || popoverWindow.parentWindow==customView.window,"popover left behind at the native window");
        if(!customView.popover.shown){click(customView,0);pumpUntil(^{return (bool)customView.popover.shown;});}
        require(anchoredTo(customView.window),"popover not reopened from the host");
        clicks=customView.clicks;
        call("restore","");settle();
        [customView.popover close];settle();
        require(hostCount()==0 && counter(call,"observers")==0,"custom restore left hosts or observers");
        // Native status windows take Cmd-press for their own drag; the monitor must not count it.
        unsigned long before=counter(call,"unsupported");
        click(customView,NSEventModifierFlagCommand);click(customView,0);
        require(customView.clicks==clicks+1 && counter(call,"unsupported")==before,"drag monitor survived restore");
        [customView.popover close];settle();
        writeConfig(directory,plain);call("set",directory.UTF8String);
    });
    check("module popups of rehosted custom items stay on screen; others and restore stay native",[&]{
        SEL selector=@selector(setFrameTopLeftPoint:);
        auto same=[](NSRect a,NSRect b){return fabs(NSMinX(a)-NSMinX(b))<0.5 && fabs(NSMinY(a)-NSMinY(b))<0.5 && fabs(NSWidth(a)-NSWidth(b))<0.5 && fabs(NSHeight(a)-NSHeight(b))<0.5;};
        NSRect screen=(customWindow.screen ?: NSScreen.mainScreen).frame;
        NSDictionary *floating=floatingPanel(@"bottom",100,1200,@{@"customViews":@YES});
        NSMutableDictionary *bottom=[floating mutableCopy];bottom[@"floating"]=@NO;
        NSMutableDictionary *top=[bottom mutableCopy];top[@"location"]=@"top";
        // Without the native class nothing is hooked and custom hosting still works.
        writeConfig(directory,floating);
        std::string reply=call("set",directory.UTF8String);
        require(reply.find("moduleHook=unavailable")!=std::string::npos && reply.find("custom=1")!=std::string::npos,"missing module class not reported");
        call("restore","");
        // Disposable stand-in named like the native class (inherits the public setter); never Control Center.
        Class type=objc_allocateClassPair(NSPanel.class,"ControlCenterApp.ModuleWindow",0);
        require(type,"module fixture class already exists");
        // Unconstrained like the native popup (measured top 876 over the 875 menu bar edge), so
        // ordering it front does not move it and placements compare exactly.
        class_addMethod(type,@selector(constrainFrameRect:toScreen:),imp_implementationWithBlock(^NSRect(id self,NSRect frame,NSScreen *screen){(void)self;(void)screen;return frame;}),
            method_getTypeEncoding(class_getInstanceMethod(NSWindow.class,@selector(constrainFrameRect:toScreen:))));
        objc_registerClassPair(type);
        reply=call("set",directory.UTF8String);
        require(reply.find("moduleHook=on")!=std::string::npos,"module hook not installed");
        Method method=class_getInstanceMethod(type,selector);
        require(method!=class_getInstanceMethod(NSPanel.class,selector) && object_getClass(customView)==CustomStatusView.class,"hook not on the module class only");
        // Taller than the room above or below the floating host: it would end off screen.
        unsigned long before=counter(call,"bounded");
        customView.moduleSize=NSMakeSize(490,NSHeight(screen)-20);
        click(customView,0);
        NSWindow *module=customView.module,*host=customView.window;NSPoint proposed=customView.proposed;
        require(proposed.y-customView.moduleSize.height<NSMinY(screen),"fixture not off screen natively");
        require(same(module.frame,NSMakeRect(proposed.x,NSMinY(screen),490,NSHeight(screen)-20)) && counter(call,"bounded")==before+1,"floating module not clamped on screen");
        // A later native reposition of the same popup stays bounded.
        [module setFrameTopLeftPoint:proposed];
        require(fabs(NSMinY(module.frame)-NSMinY(screen))<0.5,"reposition not bounded");
        [module setFrameTopLeftPoint:NSMakePoint(NSMaxX(screen)+100,proposed.y)];
        require(fabs(NSMaxX(module.frame)-NSMaxX(screen)-10)<0.5,"horizontal module overflow not bounded to native shadow margin");
        [module setFrameTopLeftPoint:proposed];
        [module orderOut:nil];
        // Bottom edge: a popup that fits above the host flips there.
        writeConfig(directory,bottom);call("set",directory.UTF8String);host=customView.window;
        customView.moduleSize=NSMakeSize(490,300);click(customView,0);proposed=customView.proposed;
        require(same(module.frame,NSMakeRect(proposed.x,NSMaxY(host.frame),490,300)),"bottom module not flipped above the host");
        [module orderOut:nil];
        // A press elsewhere drops a pending custom press: an unrelated module window placed at the
        // same point stays exactly native.
        customView.moduleSize=NSZeroSize;click(customView,0);[customView.popover close];
        click(actionItem.button,0);
        NSWindow *other=[[type alloc] initWithContentRect:NSMakeRect(0,0,200,300) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
        other.releasedWhenClosed=NO;[other setFrameTopLeftPoint:proposed];
        require(same(other.frame,NSMakeRect(proposed.x,proposed.y-300,200,300)),"unrelated module window moved");
        // Top edge: on screen natively, so exactly native, including the overhang past the edge.
        writeConfig(directory,top);call("set",directory.UTF8String);before=counter(call,"bounded");
        customView.moduleSize=NSMakeSize(490,300);click(customView,0);proposed=customView.proposed;
        require(same(module.frame,NSMakeRect(proposed.x,proposed.y-300,490,300)) && NSMaxX(module.frame)>NSMaxX(screen) && counter(call,"bounded")==before,"on-screen module changed");
        [module orderOut:nil];
        // Restore with the popup open reverses the source's vertical displacement;
        // use its original native proposal rather than the bounded bottom position.
        writeConfig(directory,bottom);call("set",directory.UTF8String);
        click(customView,0);NSRect open=module.frame;
        // While hosted the original window has a placeholder; measure the real source root.
        NSView *sourceRoot=customView;
        while(sourceRoot.superview && sourceRoot.superview!=customView.window.contentView)sourceRoot=sourceRoot.superview;
        NSPoint sourceBefore=[customView.window convertRectToScreen:[sourceRoot convertRect:sourceRoot.bounds toView:nil]].origin;
        NSPoint nativeProposal=customView.proposed;
        require(module.visible && NSMinY(open)>=NSMinY(screen),"bottom module not open on screen");
        call("restore","");settle();
        NSPoint sourceAfter=[customWindow convertRectToScreen:[sourceRoot convertRect:sourceRoot.bounds toView:nil]].origin;
        require(module.visible && fabs(NSMaxY(module.frame)-(nativeProposal.y+sourceAfter.y-sourceBefore.y))<0.5,"restore did not reanchor the open popup");
        [module setFrameTopLeftPoint:proposed];
        require(same(module.frame,NSMakeRect(proposed.x,proposed.y-300,490,300)),"restored hook still bounds");
        // An added method cannot be removed: ours stays and forwards. A second build wraps it and
        // puts it back exactly on restore.
        IMP first=method_getImplementation(method);
        Call next=(Call)dlsym(dlopen(argv[2],RTLD_NOW|RTLD_LOCAL),"mak4_menubar_status_call");
        reply=next("set",directory.UTF8String);
        require(reply.find("moduleHook=on")!=std::string::npos && method_getImplementation(method)!=first,"second build did not wrap");
        click(customView,0);host=customView.window;
        require(same(module.frame,NSMakeRect(customView.proposed.x,NSMaxY(host.frame),490,300)),"second build module not flipped");
        next("restore","");settle();
        require(method_getImplementation(method)==first,"second build hook not restored exactly");
        // Natively at the top bar the popup opens where the coordinator puts it.
        [module orderOut:nil];click(customView,0);
        require(customView.window==customWindow && same(module.frame,NSMakeRect(customView.proposed.x,customView.proposed.y-300,490,300)),"native module placement changed");
        [module orderOut:nil];[other close];customView.moduleSize=NSZeroSize;
        require(hostCount()==0,"module test left hosts");
        writeConfig(directory,floatingPanel(@"bottom",100,600));call("set",directory.UTF8String);
    });
    check("integrated status buttons use the full panel hitbox and restore",[&]{
        call("restore","");settle();
        writeConfig(directory,@{@"location":@"top",@"thickness":@44,@"integrated":@YES,@"windowlessButtons":@NO});
        call("set",directory.UTF8String);
        NSRect screen=NSScreen.mainScreen.frame;
        NSString *layout=[NSString stringWithFormat:@"%d %g %g 44 1",getpid(),NSMaxX(screen),NSMaxY(screen)-44];
        [NSDistributedNotificationCenter.defaultCenter postNotificationName:remoteSurface::channel(@"org.mak4.panel.status-layout") object:layout userInfo:nil deliverImmediately:YES];
        pumpUntil(^{return menuItem.button.window.visible && NSHeight(menuItem.button.window.frame)==44;});
        require(NSEqualSizes(menuItem.button.frame.size,menuNative.buttonFrame.size),"panel slot stretched the native button");
        for(CGFloat y:{0.5,43.5}){
            NSPoint p=NSMakePoint(NSMidX(menuItem.button.frame),y);
            NSView *hit=[menuItem.button.window.contentView hitTest:p];
            require(hit==menuItem.button || [hit isDescendantOf:menuItem.button],"panel edge does not hit the native button");
        }
        call("restore","");settle();requireNative(menuNative);requireNative(actionNative);
    });
    check("integrated custom status padding forwards clicks into the native tree",[&]{
        call("restore","");settle();
        writeConfig(directory,@{@"location":@"top",@"thickness":@56,@"integrated":@YES,@"windowlessButtons":@NO,@"customViews":@YES});
        call("set",directory.UTF8String);
        NSRect screen=NSScreen.mainScreen.frame;
        NSString *layout=[NSString stringWithFormat:@"%d %g %g 56 1",getpid(),NSMaxX(screen),NSMaxY(screen)-56];
        [NSDistributedNotificationCenter.defaultCenter postNotificationName:remoteSurface::channel(@"org.mak4.panel.status-layout") object:layout userInfo:nil deliverImmediately:YES];
        pumpUntil(^{return customView.window!=customWindow && customView.window.visible;});
        NSWindow *host=customView.window;
        require(NSHeight(customRoot.frame)==NSHeight(customRootFrame),"native custom tree was resized");
        for(CGFloat y:{0.5,55.5}){
            unsigned before=customView.clicks;
            NSPoint p=[customView convertPoint:NSMakePoint(NSMidX(customView.bounds),NSMidY(customView.bounds)) toView:nil];p.y=y;
            for(NSEventType type:{NSEventTypeLeftMouseDown,NSEventTypeLeftMouseUp})
                [NSApp postEvent:[NSEvent mouseEventWithType:type location:p modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
                    windowNumber:host.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1] atStart:NO];
            pumpUntil(^{return customView.clicks==before+1;});
            [customView.popover close];settle();
        }
        // A custom control can dequeue its release without sending it to NSWindow.
        // Both the initial currentEvent and the tracked release must use item coordinates.
        customView.trackRelease=YES;
        for(CGFloat y:{0.5,55.5}){
            unsigned before=customView.clicks;
            customView.releaseInside=NO;customView.currentEventMatches=NO;
            NSPoint p=NSMakePoint(NSMidX(host.contentView.bounds),y);
            for(NSEventType type:{NSEventTypeLeftMouseDown,NSEventTypeLeftMouseUp})
                [NSApp postEvent:[NSEvent mouseEventWithType:type location:p modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
                    windowNumber:host.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1] atStart:NO];
            pumpUntil(^{return customView.clicks==before+1;});
            require(customView.currentEventMatches,"currentEvent retained uncorrected padding coordinates");
            require(customView.releaseInside,"tracking loop received release outside the native item");
        }
        customView.trackRelease=NO;
        call("restore","");settle();
        require(customView.window==customWindow && NSEqualRects(customRoot.frame,customRootFrame),"custom padding restore changed native geometry");
    });
    check("final restore is exact",[&]{
        call("restore","");settle();
        requireNative(menuNative);requireNative(actionNative);
        require(customView.window==customWindow && customWindow.contentView==customRoot && NSEqualRects(customRoot.frame,customRootFrame),"custom view moved");
        require(hostCount()==0 && counter(call,"observers")==0,"leftovers after restore");
        require(!strncmp(call("refresh",""),"ERROR",5),"refresh accepted while off");
    });
    [NSStatusBar.systemStatusBar removeStatusItem:menuItem];[NSStatusBar.systemStatusBar removeStatusItem:actionItem];[NSStatusBar.systemStatusBar removeStatusItem:customItem];
    [NSFileManager.defaultManager removeItemAtPath:directory error:nil];
    printf("%s: %d failure(s)\n",failures?"FAIL":"PASS",failures);
    return failures?1:0;
}}
