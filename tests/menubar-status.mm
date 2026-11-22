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
#include "../src/objc.h"
#include "../src/objc.h"
#include "../src/menubar/remote.h"
#include "../src/menubar/status-pixels.h"
#include "../src/menubar/status-canvas.h"
#include "../src/menubar/status-view.h"
#include "../src/menubar/hosted-panel.h"
using Call=const char *(*)(const char *,const char *);
static const char *runtimePath;
static const char *invoke(const char *command,const char *argument){
    // Restore consumes the injected-load reference, so reacquire every call.
    void *library=dlopen(runtimePath,RTLD_NOW|RTLD_NOLOAD);
    if(!library && dlopen(runtimePath,RTLD_NOW|RTLD_LOCAL))
        library=dlopen(runtimePath,RTLD_NOW|RTLD_NOLOAD);
    if(!library)return "ERROR: fixture runtime load failed.";
    Call entry=(Call)dlsym(library,"mak4_menubar_status_call");
    const char *reply=entry?entry(command,argument):"ERROR: fixture entry missing.";
    dlclose(library);
    return reply;
}
static NSDictionary *itemState(NSStatusItem *item){
    void *library=dlopen(runtimePath,RTLD_NOW|RTLD_LOCAL);
    auto state=(NSDictionary *(*)(NSStatusItem *))dlsym(library,"mak4_status_lifecycle_state");
    NSDictionary *result=state?state(item):nil;
    if(library)dlclose(library);
    return result;
}
static unsigned actions;
static void require(bool condition,const char *message){if(!condition)throw std::runtime_error(message);}
static bool itemRegistered(NSStatusItem *item){
    Class local=objc_getClass("NSLocalStatusItem");
    if(local && [item isKindOfClass:local]){
        Ivar cgs=class_getInstanceVariable(local,"_cgsItem");
        id value=cgs?object_getIvar(item,cgs):nil;
        return [[value valueForKey:@"installed"] boolValue];
    }
    Class scene=objc_getClass("NSSceneStatusItem");
    if(scene && [item isKindOfClass:scene]){
        Ivar identifier=class_getInstanceVariable(scene,"_sceneIdentifier");
        Ivar hosted=class_getInstanceVariable(scene,"_scene");
        return (identifier && object_getIvar(item,identifier)!=nil) ||
            (hosted && object_getIvar(item,hosted)!=nil);
    }
    return false;
}
@interface StatusAction : NSObject
- (void)invoke:(id)sender;
@end
@implementation StatusAction
- (void)invoke:(id)sender{(void)sender;++actions;}
@end
@interface SceneProbeView : NSView
@property (copy) NSString *sceneIdentifier;
@end
@implementation SceneProbeView
- (BOOL)isAccessibilityElement{return YES;}
- (NSAccessibilityRole)accessibilityRole{return NSAccessibilityMenuBarItemRole;}
- (NSString *)accessibilityIdentifier{return self.sceneIdentifier;}
- (BOOL)accessibilityPerformPress{return YES;}
@end
// A custom status view records the coordinates delivered by hosted tray input.
// Observes nothing; observing a view gives it a runtime NSKVONotifying_ class, as apps do.
@interface KVOSink : NSObject
@end
@implementation KVOSink
- (void)observeValueForKeyPath:(NSString *)path ofObject:(id)object change:(NSDictionary *)change context:(void *)context{(void)path;(void)object;(void)change;(void)context;}
@end
@interface CustomStatusView : NSView
@property unsigned clicks;
@property unsigned rightPresses, enters, exits, scrolls;
@property CGFloat lastDelta;
@property BOOL inputWasCurrent;
@property NSPoint pressedAt;
@property BOOL trackRelease, releaseInside, currentEventMatches;
@property BOOL ownedTray;
@property BOOL windowlessTray,alternate,failUpdate,failDraw;
@end
@implementation CustomStatusView
- (void)rightMouseDown:(NSEvent *)event{++self.rightPresses;self.inputWasCurrent=NSApp.currentEvent==event;self.pressedAt=[self convertPoint:event.locationInWindow fromView:nil];}
- (void)mouseEntered:(NSEvent *)event{++self.enters;self.inputWasCurrent=NSApp.currentEvent==event;}
- (void)mouseExited:(NSEvent *)event{++self.exits;self.inputWasCurrent=NSApp.currentEvent==event;}
- (void)scrollWheel:(NSEvent *)event{++self.scrolls;self.lastDelta=event.scrollingDeltaY;self.inputWasCurrent=NSApp.currentEvent==event;}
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
}
@end
static void pumpUntil(bool (^done)(void)){
    auto start=std::chrono::steady_clock::now();
    // Dequeues events too, so posted mouse events reach their windows.
    while(!done() && std::chrono::steady_clock::now()-start<std::chrono::seconds(5))
        if(NSEvent *event=[NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate dateWithTimeIntervalSinceNow:0.02] inMode:NSDefaultRunLoopMode dequeue:YES])[NSApp sendEvent:event];
    require(done(),"timed out waiting for run loop work");
}
static void settle(){auto start=std::chrono::steady_clock::now();pumpUntil(^{return std::chrono::steady_clock::now()-start>std::chrono::milliseconds(250);});}
static unsigned long counter(Call call,const char *name){
    std::string reply=call("verify","");auto offset=reply.find(std::string(name)+"=");
    require(offset!=std::string::npos,"missing counters");return std::stoul(reply.substr(offset+strlen(name)+1));
}
static void writeConfig(NSString *directory,NSDictionary *config){
    NSData *data=[NSJSONSerialization dataWithJSONObject:config options:0 error:nil];
    require([data writeToFile:[directory stringByAppendingPathComponent:@"bar.json"] atomically:YES],"config write failed");
}
int main(int argc,char **argv){@autoreleasepool{
    setvbuf(stdout,nullptr,_IONBF,0);
    // Unique channel names keep a running panel host from adopting this process's items.
    setenv("MAK4_PANEL_CHANNEL",[NSString stringWithFormat:@"test-%d",getpid()].UTF8String,1);
    if(argc!=3){fputs("usage: menubar-status-test STATUS.dylib MODE\n",stderr);return 2;}
    runtimePath=argv[1];
    [NSApplication sharedApplication];
    if(!strcmp(argv[2],"--hidden-item-only")){
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        mach_port_t receiver=MACH_PORT_NULL;
        require(mak4_status_pixels_listen([mak4_remote_channel("org.mak4.panel.status-pixels") UTF8String],&receiver)==KERN_SUCCESS,"fixture receiver registration failed");
        void *library=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);require(library,"status runtime load failed");
        Call call=invoke;
        auto state=itemState;
        NSString *directory=[NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
        [NSFileManager.defaultManager createDirectoryAtPath:directory withIntermediateDirectories:YES attributes:nil error:nil];
        NSStatusItem *item=[NSStatusBar.systemStatusBar statusItemWithLength:22];
        item.autosaveName=[NSString stringWithFormat:@"mak4-hidden-test-%d",getpid()];
        CustomStatusView *view=[[CustomStatusView alloc] initWithFrame:NSMakeRect(0,0,22,22)];
        view.ownedTray=YES;view.windowlessTray=YES;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        item.view=view;
#pragma clang diagnostic pop
        NSWindow *window=object_getIvar(item,class_getInstanceVariable(NSStatusItem.class,"_fWindow"));
        item.visible=NO;settle();[window orderOut:nil];
        window.contentView=nil;
        require(window && !window.visible,"hidden fixture still visible");
        @try{
            writeConfig(directory,@{@"location":@"top",@"thickness":@48,@"integrated":@YES,@"customViews":@YES});
            require(strncmp(call("set",directory.UTF8String),"ERROR",5),"hidden status set failed");
            require(state(item) && window.windowNumber==-1,"hidden item kept native backing");
            require(!item.visible,"retirement changed item visibility");
            item.visible=YES;settle();
            require(window.windowNumber==-1 && !itemRegistered(item),"show recreated native registration");
            item.visible=NO;
            require(strncmp(call("restore",""),"ERROR",5),"hidden restoration failed");
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            require(item.view==view && object_getIvar(item,class_getInstanceVariable(NSStatusItem.class,"_fWindow")) && !item.visible,"hidden restoration changed view or visibility");
#pragma clang diagnostic pop
        }@finally{
            call("restore","");item.visible=YES;[NSStatusBar.systemStatusBar removeStatusItem:item];
            mak4_status_pixels_close(receiver);
            [NSFileManager.defaultManager removeItemAtPath:directory error:nil];
        }
        puts("PASS: preexisting hidden item retires backing, rejects recreation and restores view and visibility");return 0;
    }
    if(argc==3 && !strcmp(argv[2],"--windowless-tray-only")){
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        mach_port_t receiver=MACH_PORT_NULL;
        require(mak4_status_pixels_listen([mak4_remote_channel("org.mak4.panel.status-pixels") UTF8String],&receiver)==KERN_SUCCESS,"fixture receiver registration failed");
        void *library=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);require(library,"status runtime load failed");
        Call call=invoke;
        NSString *directory=[NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
        [NSFileManager.defaultManager createDirectoryAtPath:directory withIntermediateDirectories:YES attributes:nil error:nil];
        NSStatusItem *item=[NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
        item.visible=YES;
        CustomStatusView *view=[[CustomStatusView alloc] initWithFrame:NSMakeRect(0,0,22,22)];view.ownedTray=YES;view.windowlessTray=YES;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        item.view=view;
#pragma clang diagnostic pop
        NSWindow *native=view.window;NSView *parent=view.superview;NSRect saved=view.frame;
        require(native && parent,"fixture native item missing");
        NSLayoutConstraint *fixed=[view.heightAnchor constraintEqualToConstant:22];fixed.active=YES;
        NSSet *before=[NSSet setWithArray:NSApp.windows];
        KVOSink *sink=nil;
        @try{
            writeConfig(directory,@{@"location":@"top",@"thickness":@48,@"integrated":@YES,@"customViews":@YES});
            require(strncmp(call("set",directory.UTF8String),"ERROR",5),"windowless status set failed");
            auto ownState=itemState;
            uint64_t ownedIdentity=[ownState(item)[@"identity"] unsignedLongLongValue];
            require(ownedIdentity>UINT32_MAX,"owned identity depends on a native model window");
            NSString *layout=[NSString stringWithFormat:@"%d 1000 800 48 1",getpid()];
            call("remote-status-layout",layout.UTF8String);
            // A hidden panel acknowledges the item without a slot; it must still publish.
            NSString *hidden=mak4_remote_encode(@[@{@"window":@(ownedIdentity),@"frame":NSStringFromRect(NSZeroRect),@"visible":@NO,@"scale":@(native.backingScaleFactor)}]);
            call("remote-layout",hidden.UTF8String);
            __block IOSurfaceRef surface=nullptr;__block pid_t owner=0;__block uint64_t identity=0;
            try{pumpUntil(^{return surface || mak4_status_receive_pixels(receiver,0,&owner,&identity,&surface,nullptr)==KERN_SUCCESS;});}
            catch(const std::exception &){fprintf(stderr,"first frame: view=%s frame=%s window=%p\n%s",object_getClassName(view),NSStringFromRect(view.frame).UTF8String,view.window,call("verify",""));throw;}
            require(surface && owner==getpid() && identity==ownedIdentity,"owner surface missing or identity changed");
            require(view.window==nil && view.superview==nil,"converted view still has a window or parent");
            // The converted item leaves WindowServer's system status bar, also when shown again.
            auto registered=[&]{return itemRegistered(item);};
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
            NSString *slot=mak4_remote_encode(@[@{@"window":@(ownedIdentity),@"frame":NSStringFromRect(NSMakeRect(970,800,30,48)),@"visible":@YES,@"scale":@(native.backingScaleFactor)}]);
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
            unsigned failures=counter(call,"pixelFailures");
            view.alternate=YES;[view setNeedsDisplay:YES];
            pumpUntil(^{return counter(call,"pixelFailures")>failures;});
            require(mak4_status_receive_pixels(receiver,0,&owner,&identity,&surface,nullptr)==KERN_SUCCESS,"queued frame missing during pressure test");
            CFRelease(surface);surface=nullptr;
            pumpUntil(^{return surface || mak4_status_receive_pixels(receiver,0,&owner,&identity,&surface,nullptr)==KERN_SUCCESS;});
            require(surface,"queue-pressure retry did not publish the latest frame");
            CFRelease(surface);surface=nullptr;
            unsigned idleRenders=counter(call,"pixelRenders");settle();
            require(counter(call,"pixelRenders")==idleRenders,"idle windowless owner keeps rendering");
            require([[NSSet setWithArray:NSApp.windows] isSubsetOfSet:before],"conversion created an AppKit source window");
            require(strstr(call("verify",""),"sourceContexts=0"),"conversion published a source layer context");
            call("restore","");
            require(view.window==native && native.windowNumber>0 && fixed.active && NSEqualRects(view.frame,saved),"windowless owner restoration differs");
            native=view.window;parent=view.superview;
            slot=mak4_remote_encode(@[@{@"window":@(native.windowNumber),@"frame":NSStringFromRect(NSMakeRect(970,800,30,48)),@"visible":@YES,@"scale":@(native.backingScaleFactor)}]);
            require(registered(),"restored item is not registered with WindowServer again");
            // A third-party custom view, declaring nothing, converts with customViews.
            view.ownedTray=NO;view.windowlessTray=NO;view.alternate=NO;view.layer.backgroundColor=nil;
            sink=[KVOSink new];[view addObserver:sink forKeyPath:@"alternate" options:0 context:nullptr];
            require(strncmp(call("set",directory.UTF8String),"ERROR",5),"custom status set failed");
            uint64_t customIdentity=[ownState(item)[@"identity"] unsignedLongLongValue];
            require(customIdentity>UINT32_MAX,"custom identity depends on a native model window");
            slot=mak4_remote_encode(@[@{@"window":@(customIdentity),@"frame":NSStringFromRect(NSMakeRect(970,800,30,48)),@"visible":@YES,@"scale":@(native.backingScaleFactor)}]);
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
                return mak4_remote_encode(@[placement]);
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
            NSEvent *previousEvent=NSApp.currentEvent;
            for(unsigned type:{3u,8u,9u,22u}){
                NSString *input=[NSString stringWithFormat:@"%llu %u 10 24 1.25 -2.5",customIdentity,type];
                require(!strncmp(call("remote-input",input.UTF8String),"PASS:",5),"custom event delivery failed");
                require(view.inputWasCurrent,"custom event did not become currentEvent");
                require(NSApp.currentEvent==previousEvent,"custom event replaced the prior currentEvent");
            }
            require(view.rightPresses==1 && view.enters==1 && view.exits==1 && view.scrolls==1,"custom event type was not routed exactly once");
            require(fabs(view.lastDelta+2.5)<0.001,"custom scroll delta changed");
            require(view.pressedAt.x==10-round(5*customScale)/customScale && view.pressedAt.y==NSMidY(view.bounds),"right press lost cell coordinates");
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
            plain.visible=YES;
            plain.button.title=@"Plain";
            StatusAction *target=[StatusAction new];plain.button.target=target;plain.button.action=@selector(invoke:);
            settle();
            NSButton *button=plain.button;NSView *wrapper=button.superview,*wrapperParent=wrapper.superview;
            NSWindow *plainNative=button.window;Class buttonClass=object_getClass(button);
            require(plainNative && wrapperParent && wrapper.subviews.count==1,"fixture plain item missing");
            CGFloat plainWidth=NSWidth(wrapper.frame),scale=plainNative.backingScaleFactor;
            NSSet *plainBefore=[NSSet setWithArray:NSApp.windows];
            require(strncmp(call("set",directory.UTF8String),"ERROR",5),"plain button set failed");
            auto lifecycleState=itemState;
            require(lifecycleState,"lifecycle state entry unavailable");
            NSDictionary *plainState=lifecycleState(plain);
            uint64_t plainIdentity=[plainState[@"identity"] unsignedLongLongValue];
            require(plainIdentity>UINT32_MAX,"plain item identity depends on its native window");
            wrapper=plainState[@"root"];
            call("remote-status-layout",layout.UTF8String);
            __block CGFloat expectedPlainWidth=plainWidth;
            auto plainSlot=^NSString *(CGFloat width){
                expectedPlainWidth=width;
                return mak4_remote_encode(@[@{@"window":@(plainIdentity),@"frame":NSStringFromRect(NSMakeRect(900,800,width,48)),@"cell":NSStringFromSize(NSMakeSize(width,48)),@"visible":@YES,@"scale":@(scale)}]);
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
            auto plainRegistered=[&]{return itemRegistered(plain);};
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
            plain.visible=NO;settle();
            require(!strncmp(call("remote-input",down.UTF8String),"ERROR:",6) &&
                !strncmp(call("remote-input",up.UTF8String),"ERROR:",6),"hidden item accepted queued pointer input");
            require(actions==acted,"hidden pointer input activated an item");
            plain.visible=YES;settle();
            call("remote-layout",[mak4_remote_encode(@[@{@"window":@(plainIdentity),@"frame":NSStringFromRect(NSZeroRect),@"visible":@NO,@"scale":@(scale)}]) UTF8String]);
            require(!strncmp(call("remote-input",down.UTF8String),"ERROR:",6) &&
                !strncmp(call("remote-input",up.UTF8String),"ERROR:",6),"withdrawn slot accepted queued pointer input");
            require(actions==acted,"withdrawn slot activated an item");
            call("remote-layout",plainSlot(NSWidth(wrapper.frame)).UTF8String);
            require(!strncmp(call("remote-input",down.UTF8String),"PASS:",5),"withdrawal fixture press failed");
            call("remote-layout",[mak4_remote_encode(@[@{@"window":@(plainIdentity),@"frame":NSStringFromRect(NSZeroRect),@"visible":@NO,@"scale":@(scale)}]) UTF8String]);
            call("remote-layout",plainSlot(NSWidth(wrapper.frame)).UTF8String);
            require(!strncmp(call("remote-input",up.UTF8String),"PASS:",5),"reshown slot release failed");
            require(actions==acted,"withdrawn press survived slot recreation");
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
            call("remote-layout",[mak4_remote_encode(@[@{@"window":@(plainIdentity),@"frame":NSStringFromRect(NSMakeRect(900,800,plainCell,48)),
                @"visible":@YES,@"scale":@(scale),@"cell":NSStringFromSize(NSMakeSize(plainCell,48))}]) UTF8String]);
            frame=plainFrame();
            size_t frameWidth=IOSurfaceGetWidth(frame),first=SIZE_MAX,last=0;
            IOSurfaceLock(frame,kIOSurfaceLockReadOnly,nullptr);
            const unsigned char *cellPixels=(const unsigned char *)IOSurfaceGetBaseAddress(frame);
            for(size_t y=0;y<IOSurfaceGetHeight(frame);y++)for(size_t x=0;x<frameWidth;x++)
                if(cellPixels[y*IOSurfaceGetBytesPerRow(frame)+x*4+3]){first=std::min(first,x);last=std::max(last,x);}
            IOSurfaceUnlock(frame,kIOSurfaceLockReadOnly,nullptr);CFRelease(frame);
            require(frameWidth==(size_t)ceil(plainCell*scale),"a plain button ignored its host cell");
            require(first!=SIZE_MAX && first>=(size_t)(7*scale) && labs((long)first-(long)(frameWidth-1-last))<=(long)ceil(scale)+1,"plain button is not centred in its host cell");
            // A button naming a panel applet (an associated object, as icons.cpp sets on the
            // input menu's) publishes it, and once the host draws it nothing renders.
            __block NSString *trayMessage=nil;
            id trayObserver=[NSDistributedNotificationCenter.defaultCenter addObserverForName:mak4_remote_channel("org.mak4.panel.tray-surfaces") object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){trayMessage=note.object;}];
            objc_setAssociatedObject(button,sel_registerName("mak4TrayApplet"),@"keyboard",OBJC_ASSOCIATION_RETAIN_NONATOMIC);
            [button setNeedsDisplay:YES];
            pumpUntil(^{return (BOOL)[trayMessage containsString:@"\"applet\":\"keyboard\""];});
            [NSDistributedNotificationCenter.defaultCenter removeObserver:trayObserver];
            NSString *drawn=mak4_remote_encode(@[@{@"window":@(plainIdentity),@"frame":NSStringFromRect(NSMakeRect(900,800,wider,48)),@"visible":@YES,@"scale":@(scale),@"drawn":@YES}]);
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
            call("restore","");[NSStatusBar.systemStatusBar removeStatusItem:item];
            mak4_status_pixels_close(receiver);
            [NSFileManager.defaultManager removeItemAtPath:directory error:nil];
        }
        puts("PASS: windowless owned, custom and plain-button status items publish changed IOSurfaces, suppress identical pixels, create no source window/context, judge presses and restore their native parents and constraints");return 0;
    }
    if(argc==3 && !strcmp(argv[2],"--tracking-only")){
        // No native bar or foreground activation needed for the host's tracking contract.
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        CGFloat outside=0;
        for(NSScreen *screen in NSScreen.screens)outside=std::max(outside,NSMaxX(screen.frame));
        NSPanel *host=mak4_hosted_panel_create(NSMakeRect(outside+100,0,52,56),nullptr);
        require(host,"status panel creation failed");
        host.releasedWhenClosed=NO;
        // AppKit tracking needs native backing, outside every display.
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
    if(argc==3 && !strcmp(argv[2],"--scene-only")){
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        Class sceneWindow=objc_getClass("AppKit.NSHostedViewSceneWindow");
        require(sceneWindow!=nil,"AppKit.NSHostedViewSceneWindow missing");
        void *library=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);require(library,"status runtime load failed");
        Call call=invoke;
        NSString *directory=[NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
        [NSFileManager.defaultManager createDirectoryAtPath:directory withIntermediateDirectories:YES attributes:nil error:nil];
        auto makeScene=^NSWindow *(NSString *identifier,BOOL show){
            NSWindow *w=[[sceneWindow alloc] initWithContentRect:NSMakeRect(-2000,-2000,24,24)
                styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
            w.releasedWhenClosed=NO;
            SceneProbeView *v=[[SceneProbeView alloc] initWithFrame:NSMakeRect(0,0,24,24)];
            v.sceneIdentifier=identifier;
            [w.contentView addSubview:v];
            if(show)[w orderFrontRegardless];
            return w;
        };
        NSWindow *clockVis=makeScene(@"com.apple.menuextra.clock",YES);
        NSWindow *clockHid=makeScene(@"com.apple.menuextra.clock",NO);
        NSWindow *wifiVis=makeScene(@"com.apple.menuextra.wifi",YES);
        NSWindow *wifiHid=makeScene(@"com.apple.menuextra.wifi",NO);
        NSWindow *focusVis=makeScene(@"com.apple.menuextra.focus",YES);
        NSWindow *focusHid=makeScene(@"com.apple.menuextra.focus",NO);
        @try{
            writeConfig(directory,@{@"location":@"top",@"thickness":@48,@"integrated":@YES,@"customViews":@YES});
            require(strncmp(call("set",directory.UTF8String),"ERROR",5),"scene status set failed");
            require(counter(call,"retiredClocks")==1,"scene clock did not report retiredClocks=1");
            require(counter(call,"raster")==0,"built-in scene entered raster transport");
            require(!clockVis.visible && !clockHid.visible,"clock scene replicas stayed visible");
            require(!wifiVis.visible && !wifiHid.visible,"wifi scene replicas stayed visible");
            require(!focusVis.visible && !focusHid.visible,"unmapped built-in scene replicas stayed visible");
            [clockVis orderFrontRegardless];
            [clockVis orderFront:nil];
            [focusVis orderFrontRegardless];
            require(!clockVis.visible && !focusVis.visible,"retired scene replica ordered back in while active");
            call("restore","");
            require(clockVis.visible && wifiVis.visible && focusVis.visible,"originally visible scene replicas did not restore");
            require(!clockHid.visible && !wifiHid.visible && !focusHid.visible,"originally hidden scene replicas became visible on restore");
        }@finally{
            call("restore","");
            [clockVis close];[clockHid close];[wifiVis close];[wifiHid close];
            [focusVis close];[focusHid close];
            dlclose(library);
            [NSFileManager.defaultManager removeItemAtPath:directory error:nil];
        }
        puts("PASS: scene replicas and clock retired and restored cleanly");return 0;
    }
    return 2;
}}
