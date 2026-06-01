// Exercise only this disposable process's menu-bar registration. No application
// activation, input, other connection IDs, global overrides or server injection.
// Exit releases this process's registration. This is not a replacement runtime.
#import <AppKit/AppKit.h>
#include "../../src/menubar/native-presentation.hpp"
#include <cstdio>

int main(int argc,char **argv){ @autoreleasepool {
    if(argc!=2 || strcmp(argv[1],"--own-connection")) {
        fputs("usage: menu-bar-bounds-probe --own-connection\n",stderr);return 64;
    }
    using Connection=uint32_t(*)();
    using SetBounds=int(*)(uint32_t,CGRect,double,bool);
    auto connection=(Connection)dlsym(RTLD_DEFAULT,"SLSMainConnectionID");
    auto bounds=(SetBounds)dlsym(RTLD_DEFAULT,"SLSSetMenuBarBounds");
    if(!nativePresentation::matchingSkyLight((void *)connection) ||
       !nativePresentation::matchingSkyLight((void *)bounds))return 2;
    // Inspected 0x185d56b98 takes x0=connection, d0..d3=CGRect,
    // d4=reveal and w1=override. The server 0x185fdcb24 reads only
    // connection/reveal/override from the packet; its CGRect is ignored.
    uint32_t display=CGMainDisplayID(),cid=connection();
    if(!display || !cid)return 2;
    int before=nativePresentation::menuBarHeight(display);
    CGRect rectangle=CGDisplayBounds(display);rectangle.size.height=48;
    int result=bounds(cid,rectangle,1.0,false);
    // This synchronous server snapshot on our connection follows SetMenuBar.
    // Do not infer completion from a shared-memory height read alone.
    NSArray *barrier=nativePresentation::managedDisplays();
    int after=nativePresentation::menuBarHeight(display);
    printf("ownConnection=%u display=%u requestedBoundsHeight=48 override=0 "
        "sendResult=%d serverBarrier=%s nativeHeightBefore=%d nativeHeightAfter=%d\n",
        cid,display,result,barrier?"ok":"failed",before,after);
    if(result || !barrier || before<=0 || after<=0)return 2;
    return before==after?0:1;
} }
