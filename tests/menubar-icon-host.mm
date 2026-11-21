// Own-process replacement ownership and input tests; no system status owner is touched.
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include "../src/menubar/icons.cpp"
#include <stdexcept>
static void require(bool condition,const char *message){if(!condition)throw std::runtime_error(message);}
int main(void){@autoreleasepool{try{
    [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    require(!mak4_status_activation_ready(&activation, nil),"native action bridge admitted an unrelated process");
    {
        std::ostringstream report;
        try { runtime::handle({"list"},report); } catch(const std::exception &) {}
        controlCenter=true;
        for(const char *command:{"set","verify"}){
            bool refused=false;
            try { runtime::handle({command,"assets/tray","wifi"},report); }
            catch(const std::exception &error){refused=std::string(error.what()).find("Unsupported ControlCenter build")!=std::string::npos;}
            require(refused && !items[Wifi].on,"unsupported action contract reported success or armed an icon");
        }
        controlCenter=false;
    }
    makeClasses();assets="assets/tray";clearIcons();
    NSStatusItem *nativeItem=[NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
    NSView *original=[[NSView alloc] initWithFrame:NSMakeRect(0,0,22,22)];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    nativeItem.view=original;
    NSWindow *window=original.window;require(window,"fixture has no status window");
    NSView *root=window.contentView;
    NSView *replacement=[[overlayClass alloc] initWithFrame:NSMakeRect(0,0,22,22)];
    auto &item=items[Wifi];item.on=true;item.nativeView=original;item.overlay=replacement;mak4_icon_owner_set(Wifi,nativeItem);
    nativeItem.view=replacement;
    require(original.window==nil && original.superview==nil,"original renderer remains in a window");
    require(nativeItem.view==replacement && replacement.window==window,"replacement does not own native item content");
    require(original.alphaValue==1 && replacement.alphaValue==1,"replacement changed view opacity");
    require(attached(Wifi),"replacement ownership not recognised");
    replacement.wantsLayer=YES;
    updateTracking(replacement,@selector(updateTrackingAreas));
    require(item.trackingView==replacement && [replacement.trackingAreas containsObject:item.tracking],"tracking is not owned by the movable tray view");
    for(CGFloat x:{.5,11.,21.5})for(CGFloat y:{.5,11.,21.5}){
        NSPoint point=[replacement convertPoint:NSMakePoint(x,y) toView:replacement.superview];
        require(hitTest(replacement,nullptr,point)==replacement,"owned icon pixel rejected input");
    }
    NSPoint outside=[replacement convertPoint:NSMakePoint(-.5,11) toView:replacement.superview];
    require(hitTest(replacement,nullptr,outside)==nil,"icon consumes outside input");
    require([replacement acceptsFirstMouse:nil],"replacement drops inactive-owner presses");
    require([replacement accessibilityRole]==NSAccessibilityButtonRole || [[replacement accessibilityRole] isEqual:NSAccessibilityButtonRole],"replacement has no button accessibility role");
    NSPanel *host=[[NSPanel alloc] initWithContentRect:NSMakeRect(100,100,30,48) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
    host.releasedWhenClosed=NO;host.identifier=@"mak4.status-preview";
    window.contentView=[[[NSView alloc] initWithFrame:root.frame] autorelease];host.contentView=root;
    require(attached(Wifi),"moving owned content lost its native item");
    replacement.wantsLayer=YES;
    updateTracking(replacement,@selector(updateTrackingAreas));
    require(item.trackingView==replacement && [replacement.trackingAreas containsObject:item.tracking],"reparenting moved hover tracking away from the tray view");
    item.icon="network-wireless-connected-100";updateLayer(replacement,nullptr);
    id ordinary=replacement.layer.contents;hoverEntered(replacement,nullptr,nil);updateLayer(replacement,nullptr);
    require(item.hovered && replacement.layer.contents!=ordinary,"tray hover did not change the rendered artwork");
    hoverExited(replacement,nullptr,nil);updateLayer(replacement,nullptr);
    require(!item.hovered && replacement.layer.contents==ordinary,"tray hover artwork did not restore");
    host.identifier=@"unrelated";require(!attached(Wifi),"foreign window accepted");host.identifier=@"mak4.status-preview";
    [item.trackingView removeTrackingArea:item.tracking];[item.tracking release];item.tracking=nil;
    [item.trackingView release];item.trackingView=nil;
    host.contentView=[[[NSView alloc] initWithFrame:root.frame] autorelease];window.contentView=root;
    nativeItem.view=original;
    require(original.window==window && replacement.window==nil,"native renderer did not restore exactly");
    require(original.alphaValue==1,"native renderer restored with altered opacity");
    item={};[replacement release];[original release];[host close];[host release];
    [NSStatusBar.systemStatusBar removeStatusItem:nativeItem];
#pragma clang diagnostic pop
    NSView *arrow=[[overlayClass alloc] initWithFrame:NSMakeRect(0,0,34,48)];
    NSView *container=[[NSView alloc] initWithFrame:arrow.bounds];[container addSubview:arrow];
    auto &control=items[ControlCenter];control.overlay=arrow;control.icon="arrow-down";
    arrow.wantsLayer=YES;updateLayer(arrow,nullptr);updateTracking(arrow,@selector(updateTrackingAreas));
    require(arrow.trackingAreas.count==1,"hover tracking missing");
    NSArray *glyphs=arrow.layer.sublayers;
    require(glyphs.count==2 && [[glyphs[0] valueForKey:@"opacity"] floatValue]==1,"collapsed expander incorrect");
    hoverEntered(arrow,nullptr,nil);updateLayer(arrow,nullptr);
    require(control.hovered,"hover state not shared with artwork");hoverExited(arrow,nullptr,nil);
    // The 100 ms ExpanderArrow animation steps on the main queue.
    auto runFor=[](double seconds){[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:seconds]];};
    expanderState(true);runFor(.05);
    float midway=[[glyphs[1] valueForKey:@"opacity"] floatValue];
    require(midway>0 && midway<1,"expander does not animate");
    runFor(.15);
    require([[glyphs[1] valueForKey:@"opacity"] floatValue]==1 && [[glyphs[0] valueForKey:@"opacity"] floatValue]==0,"expanded expander incorrect");
    expanderState(false);runFor(.2);
    require([[glyphs[0] valueForKey:@"opacity"] floatValue]==1,"collapsed expander incorrect after animation");
    [control.trackingView removeTrackingArea:control.tracking];[control.tracking release];[control.trackingView release];
    control={};[arrow removeFromSuperview];[arrow release];[container release];clearIcons();
    NSView *clockView=[[NSView alloc] initWithFrame:NSMakeRect(0,0,100,48)];
    auto &clock=items[Clock];clock.on=true;clock.overlay=clockView;
    for(unsigned cycle=0;cycle<3;++cycle){
        trackClock(true);
        require(clockObservers.size()==4 && clockTimer && clockState.time,"clock startup did not register its observers and timer");
        trackClock(false);
        require(clockObservers.empty() && !clockTimer && !clockState.time && !clockState.formats.formatters[0] && !clockState.formats.formatters[1],"clock retirement retained its timer, text or formatters");
        [NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidWakeNotification object:nil];
        [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.01]];
        require(!clockTimer && !clockState.time,"a retired clock wake observer restarted rendering");
    }
    NSStatusItem *clockOwner=[NSStatusBar.systemStatusBar statusItemWithLength:47];
    mak4_icon_owner_set(Clock,clockOwner);trackClock(true);
    require(clockLength>0 && clockOwner.length==clockLength,"clock owner length was not updated");
    [clockView retain];turn(Clock,false);
    require(clockOwner.length==47 && !mak4_icon_owner_get(Clock),"clock detached before restoring its original length");
    [NSStatusBar.systemStatusBar removeStatusItem:clockOwner];
    clock={};[clockView release];clearIcons();
    puts("PASS: clock restart/retirement releases observers, timers, text and formatters; wake cannot revive a retired clock");
    puts("PASS: renderer replacement/removal/restoration, whole-slot input and hover, accessibility, fail-closed action admission and Oxygen expander");return 0;
}catch(const std::exception &error){fprintf(stderr,"FAIL: %s\n",error.what());return 1;}}}
