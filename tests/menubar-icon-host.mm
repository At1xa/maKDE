// Real AppKit trees, production attachment predicate, no system status items.
#import <AppKit/AppKit.h>
#include "../src/menubar/icons.cpp"
#include <stdexcept>
static void require(bool condition,const char *message){if(!condition)throw std::runtime_error(message);}
// A status item stand-in for the hosted-tree lookup; production reads -view/-button.
@interface FakeStatusItem : NSObject
@property(nonatomic,retain) NSView *view;
@property(nonatomic,retain) NSView *button;
@end
@implementation FakeStatusItem
@end
int main(){@autoreleasepool{try{
    [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    NSWindow *original=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,80,24)
        styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
    NSPanel *replacement=[[NSPanel alloc] initWithContentRect:NSMakeRect(100,100,80,40)
        styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
    original.releasedWhenClosed=NO;replacement.releasedWhenClosed=NO;
    replacement.identifier=@"mak4.status-preview";
    NSView *tree=[[NSView alloc] initWithFrame:NSMakeRect(0,0,80,24)];
    NSView *native=[[NSView alloc] initWithFrame:tree.bounds],*overlay=[[NSView alloc] initWithFrame:tree.bounds];
    [tree addSubview:native];[tree addSubview:overlay];original.contentView=tree;
    auto &item=items[Wifi];item.on=true;item.window=original;item.host=native;item.overlay=overlay;
    native.alphaValue=0;frozen.insert(native);
    require(attached(item),"native attachment failed");
    original.contentView=[[[NSView alloc] initWithFrame:tree.frame] autorelease];
    replacement.contentView=tree;
    require(attached(item),"replacement migration lost the Oxygen attachment");
    reattach(); // an active item must keep its attachment without looking in the empty native window
    require(overlay.superview==native.superview && native.alphaValue==0,"migration changed rendering ownership");
    replacement.identifier=@"unrelated";
    require(!attached(item),"an unrelated window was accepted");
    replacement.identifier=@"mak4.status-preview";
    [overlay removeFromSuperview];
    require(!attached(item),"a detached overlay was accepted");
    [tree addSubview:overlay];
    auto &control=items[ControlCenter];control.window=original;control.host=native;control.overlay=overlay;
    frozen.erase(native);glyphless.insert(native);native.alphaValue=1;
    require(attached(control),"live privacy-indicator host was rejected");
    require(native.alphaValue==1,"privacy-indicator host was hidden");
    replacement.contentView=[[[NSView alloc] initWithFrame:tree.frame] autorelease];original.contentView=tree;
    require(attached(control),"native restoration lost attachment");
    // A replacement surface moves the tree and empties the native content view, so the host
    // is found again from the status item's own view (icons.cpp hostedHost).
    Class hostClass=objc_allocateClassPair(NSView.class,"NSHostingViewStub",0);objc_registerClassPair(hostClass);
    Class rootClass=(Class)objc_getClass("NSStatusBarContentView");
    if(!rootClass){rootClass=objc_allocateClassPair(NSView.class,"NSStatusBarContentView",0);objc_registerClassPair(rootClass);}
    NSView *movedRoot=[[rootClass alloc] initWithFrame:NSMakeRect(0,0,40,24)];
    NSView *itemView=[[NSView alloc] initWithFrame:movedRoot.bounds];
    NSView *movedHost=[[hostClass alloc] initWithFrame:movedRoot.bounds];
    [movedRoot addSubview:itemView];[movedRoot addSubview:movedHost];
    FakeStatusItem *movedItem=[[FakeStatusItem alloc] init];movedItem.view=itemView;
    require(hostedHost(movedItem)==movedHost,"hosted status item did not find its moved host");
    FakeStatusItem *plain=[[FakeStatusItem alloc] init];
    NSView *empty=[[NSView alloc] initWithFrame:movedRoot.bounds];plain.view=empty;
    require(!hostedHost(plain),"a view without a host was accepted");
    require(!hostedHost(nil),"a missing status item was accepted");
    FakeStatusItem *buttonItem=[[FakeStatusItem alloc] init];buttonItem.button=movedHost;
    require(hostedHost(buttonItem)==movedHost,"a button-backed status item did not find its host");
    [buttonItem release];[plain release];[empty release];[movedHost release];[itemView release];[movedRoot release];
    control={};item={};glyphless.clear();frozen.clear();
    [replacement close];[original close];
    [overlay release];[native release];[tree release];[replacement release];[original release];
    puts("PASS: native/replacement icon ownership, moved-host lookup, foreign windows, detached overlays, live privacy host and restoration");
    return 0;
}catch(const std::exception &error){fprintf(stderr,"FAIL: %s\n",error.what());return 1;}}}
