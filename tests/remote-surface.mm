#include "check.hpp"
#include "../src/panel/remote-view.hpp"
#include "../src/dock/menubar-fade.hpp"
#include "../src/menubar/control-port.hpp"
#include "../src/panel/fade-sources.h"
static NSWindow *sourceWindow;
static NSWindow *ordinaryWindow;
static unsigned forwardedSets,forwardedClears;
static uint64_t forwardedSpace;
static float forwardedAlpha;
static std::vector<std::pair<uint32_t,float>> alphaCalls;
static void originalFade(void *,uint64_t space,float alpha){++forwardedSets;forwardedSpace=space;forwardedAlpha=alpha;}
static void originalClear(void *){++forwardedClears;}
static void windowFade(void *,uint32_t window,float alpha){alphaCalls.push_back({window,alpha});}
@interface RemoteFixture : NSView
@end
@implementation RemoteFixture
- (void)drawRect:(NSRect)rect {[NSColor.blueColor setFill];NSRectFill(rect);}
@end
static CFDataRef receive(CFMessagePortRef,SInt32 message,CFDataRef,void *) {
    if(message==3){
        NSString *outputs=[NSString stringWithFormat:@"%u 1\n",(uint32_t)sourceWindow.windowNumber];
        NSData *data=[outputs dataUsingEncoding:NSUTF8StringEncoding];
        return CFDataCreate(nullptr,(const UInt8 *)data.bytes,data.length);
    }
    return nullptr;
}
static void pump(double seconds) {
    NSDate *until=[NSDate dateWithTimeIntervalSinceNow:seconds];
    while(until.timeIntervalSinceNow>0){
        NSEvent *event=[NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate dateWithTimeIntervalSinceNow:.01] inMode:NSDefaultRunLoopMode dequeue:YES];
        if(event)[NSApp sendEvent:event];
    }
}
int main(int argc,char **argv){@autoreleasepool{
    [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];[NSApp finishLaunching];
    if(argc==3){
        NSString *directory=@(argv[2]);
        sourceWindow=[[NSWindow alloc] initWithContentRect:NSMakeRect(-20000,-20000,60,40) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
        sourceWindow.contentView=[[RemoteFixture alloc] initWithFrame:NSMakeRect(0,0,60,40)];
        ordinaryWindow=[[NSWindow alloc] initWithContentRect:NSMakeRect(200,200,100,100) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
        RemoteFixture *ordinary=[[RemoteFixture alloc] initWithFrame:NSMakeRect(0,0,100,100)];ordinary.wantsLayer=YES;
        ordinaryWindow.contentView=ordinary;[ordinaryWindow orderFrontRegardless];pump(.05);
        uint32_t ordinaryContext=[[[ordinary.layer valueForKey:@"context"] valueForKey:@"contextId"] unsignedIntValue];
        uint32_t context=remoteSurface::context(sourceWindow);
        NSString *name=remoteSurface::ownPort();
        CFMessagePortRef port=CFMessagePortCreateLocal(nullptr,(__bridge CFStringRef)name,receive,nullptr,nullptr);
        if(!port)return 2;
        CFRunLoopSourceRef source=CFMessagePortCreateRunLoopSource(nullptr,port,0);
        CFRunLoopAddSource(CFRunLoopGetMain(),source,kCFRunLoopCommonModes);
        NSString *fadeName=[NSString stringWithFormat:@"org.mak4.panel.fade-fixture.%d",getpid()];
        CFMessagePortRef fadePort=CFMessagePortCreateLocal(nullptr,(__bridge CFStringRef)fadeName,receive,nullptr,nullptr);
        if(!fadePort)return 2;
        CFRunLoopSourceRef fadeSource=CFMessagePortCreateRunLoopSource(nullptr,fadePort,0);
        CFRunLoopAddSource(CFRunLoopGetMain(),fadeSource,kCFRunLoopCommonModes);
        [@{@"pid":@(getpid()),@"window":@(sourceWindow.windowNumber),@"context":@(context),@"port":name,@"ordinaryContext":@(ordinaryContext)} writeToFile:[directory stringByAppendingPathComponent:@"source.plist"] atomically:YES];
        pump(15);CFRelease(fadeSource);CFRelease(fadePort);CFRelease(source);CFRelease(port);return 0;
    }
    NSString *directory=[NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
    [NSFileManager.defaultManager createDirectoryAtPath:directory withIntermediateDirectories:YES attributes:nil error:nil];
    NSTask *owner=[NSTask new];owner.executableURL=[NSURL fileURLWithPath:[@(argv[0]) stringByStandardizingPath]];owner.arguments=@[@"source",directory];
    if(![owner launchAndReturnError:nil])return 2;
    NSDictionary *description=nil;
    for(int i=0;i<200 && !description;++i){pump(.01);description=[NSDictionary dictionaryWithContentsOfFile:[directory stringByAppendingPathComponent:@"source.plist"]];}
    check::that(description!=nil,"a separate owner publishes its live source context");
    Dl_info image{};dladdr((void *)&main,&image);
    check::that([remoteSurface::ownPort() isEqual:@(menuControl::name(image.dli_fname,getpid()).c_str())],
                "a surface names the control port its runtime listens on");
    if(description){
        check::that([description[@"ordinaryContext"] unsignedIntValue]!=0 && [description[@"ordinaryContext"] unsignedIntValue]!=[description[@"context"] unsignedIntValue],"an ordinary app window has a distinct context from the panel source");
        NSWindow *host=[[NSWindow alloc] initWithContentRect:NSMakeRect(20,20,60,40) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
        host.releasedWhenClosed=NO;
        host.level=NSStatusWindowLevel+2;
        MAK4RemoteSurfaceView *view=[[MAK4RemoteSurfaceView alloc] initWithFrame:NSMakeRect(0,0,60,40)];
        check::that([view hitTest:NSMakePoint(30,20)]==nil,"the panel slot takes no clicks; the source at the slot takes them");
        view.owner=[description[@"pid"] intValue];view.sourceWindow=[description[@"window"] integerValue];view.port=description[@"port"];
        host.contentView=view;[host orderFrontRegardless];pump(.15);
        check::that(view.layer.sublayers.count==0,"the panel slot holds no copy of the source; the source draws itself");
        NSString *fadeName=[NSString stringWithFormat:@"org.mak4.panel.fade-fixture.%d",view.owner];
        MAK4FadeSources *sources=[MAK4FadeSources new];
        [sources updateSurfaces:@{@(view.owner):@[description]}];
        check::that([[sources windowsOnSpace:1] isEqual:[NSString stringWithFormat:@"%u 1\n",(uint32_t)view.sourceWindow]],
                    "the host admits a live source from its declared owner, excluding unrelated windows");
        menubarFade::collect((__bridge CFStringRef)fadeName);
        check::that(menubarFade::windows.size()==1 && menubarFade::windows.front().id==(uint32_t)view.sourceWindow,
                    "fade discovery uses exact declared IDs and ignores unrelated windows at panel level");
        menubarFade::originalSet=originalFade;menubarFade::originalClear=originalClear;menubarFade::setSystemAlpha=windowFade;
        menubarFade::wrappedSet(nullptr,1,.37f);
        check::that(forwardedSets==1 && forwardedSpace==1 && forwardedAlpha==.37f,
                    "the wrapper forwards the native Space and alpha unchanged exactly once");
        check::that(alphaCalls.size()==1 && alphaCalls.front().first==(uint32_t)view.sourceWindow && alphaCalls.front().second==.37f,
                    "an animation frame uses only its pre-registered output and exact native alpha");
        menubarFade::wrappedSet(nullptr,2,.2f);
        check::that(alphaCalls.size()==1,"a different Space cannot fade the registered output");
        menubarFade::wrappedClear(nullptr);
        check::that(forwardedClears==1 && alphaCalls.size()==2 && alphaCalls.back().second==1 && menubarFade::windows.size()==1,
                    "clear restores the registered output and retains registration for the next frame");
        [host orderOut:nil];[host close];
    }
    if(owner.running)[owner terminate];[owner waitUntilExit];
    [NSFileManager.defaultManager removeItemAtPath:directory error:nil];
    return check::finish("Remote surfaces");
}}
