// Disposable foreground app: observe public bar visibility and screen reservation.
// Always restore the original visibility before leaving the process.
#import <AppKit/AppKit.h>
static NSArray *rect(NSRect value){return @[@(value.origin.x),@(value.origin.y),@(value.size.width),@(value.size.height)];}
static NSDictionary *sample(){
    NSMutableArray *screens=[NSMutableArray new];
    for(NSScreen *screen in NSScreen.screens)[screens addObject:@{@"frame":rect(screen.frame),@"visibleFrame":rect(screen.visibleFrame),@"display":screen.deviceDescription[@"NSScreenNumber"] ?: @0}];
    NSMutableArray *windows=[NSMutableArray new];
    NSArray *info=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly,kCGNullWindowID));
    for(NSDictionary *window in info){
        NSInteger layer=[window[(id)kCGWindowLayer] integerValue];
        if(layer!=24 && layer!=25)continue;
        [windows addObject:@{@"id":window[(id)kCGWindowNumber] ?: @0,@"pid":window[(id)kCGWindowOwnerPID] ?: @0,
            @"owner":window[(id)kCGWindowOwnerName] ?: @"",@"name":window[(id)kCGWindowName] ?: @"",
            @"bounds":window[(id)kCGWindowBounds] ?: @{},@"layer":@(layer),@"alpha":window[(id)kCGWindowAlpha] ?: @0}];
    }
    return @{@"visible":@([NSMenu menuBarVisible]),@"menuHeight":@(NSApp.mainMenu.menuBarHeight),@"screens":screens,@"windows":windows,
        @"active":@(NSApp.active),@"pid":@(getpid()),@"frontmostPID":@(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier)};
}
static void settle(){[NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.5]];}
int main(int argc,char **argv){@autoreleasepool{
    if(argc!=2){fputs("usage: menubar-geometry OUTPUT.json\n",stderr);return 2;}
    [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    NSMenu *main=[NSMenu new];NSMenuItem *app=[main addItemWithTitle:@"Geometry probe" action:nil keyEquivalent:@""];
    app.submenu=[NSMenu new];[app.submenu addItemWithTitle:@"Quit" action:@selector(terminate:) keyEquivalent:@"q"];
    NSApp.mainMenu=main;[NSApp finishLaunching];
    NSWindow *window=[[NSWindow alloc] initWithContentRect:NSMakeRect(300,300,240,80) styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
    window.title=@"Temporary menu geometry probe";window.releasedWhenClosed=NO;[window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];settle();
    BOOL original=[NSMenu menuBarVisible];NSMutableDictionary *report=[NSMutableDictionary new];
    @try{
        report[@"before"]=sample();
        [NSMenu setMenuBarVisible:NO];settle();report[@"hidden"]=sample();
        [NSMenu setMenuBarVisible:original];settle();report[@"restored"]=sample();
        report[@"restorationPassed"]=@([NSMenu menuBarVisible]==original);
        NSError *error=nil;NSData *data=[NSJSONSerialization dataWithJSONObject:report options:NSJSONWritingPrettyPrinted|NSJSONWritingSortedKeys error:&error];
        if(!data || ![data writeToFile:[NSString stringWithUTF8String:argv[1]] options:NSDataWritingAtomic error:&error]){
            fprintf(stderr,"Cannot save probe: %s\n",error.localizedDescription.UTF8String);return 1;
        }
        puts("Visibility/reservation probe saved; original visibility restored.");
        return [report[@"restorationPassed"] boolValue]?0:1;
    }@catch(NSException *error){fprintf(stderr,"Probe failed: %s\n",error.reason.UTF8String);return 1;}
    @finally{[NSMenu setMenuBarVisible:original];[window close];}
}}
