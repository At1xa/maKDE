// Test native status ownership and rehosting only in a disposable process.
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
static NSArray *rect(NSRect r){return @[@(r.origin.x),@(r.origin.y),@(r.size.width),@(r.size.height)];}
static NSArray *methods(Class type){
    NSMutableArray *out=[NSMutableArray new];unsigned count=0;Method *list=class_copyMethodList(type,&count);
    for(unsigned i=0;i<count;++i)[out addObject:@{@"selector":NSStringFromSelector(method_getName(list[i])),@"type":[NSString stringWithUTF8String:method_getTypeEncoding(list[i])]}];
    free(list);return out;
}
static NSArray *windows(){
    NSMutableArray *out=[NSMutableArray new];
    NSArray *list=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly,kCGNullWindowID));
    for(NSDictionary *window in list)if([window[(id)kCGWindowOwnerPID] intValue]==getpid())
        [out addObject:window];
    return out;
}
static void settle(){[NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.2]];}
static NSMenu *scopedMenu;
static void proxyClick(NSButton *button,SEL selector,id sender){
    (void)selector;(void)sender;[scopedMenu update];
    NSRect screen=[button.window convertRectToScreen:[button convertRect:button.bounds toView:nil]];
    [scopedMenu popUpMenuPositioningItem:nil atLocation:NSMakePoint(NSMinX(screen),NSMaxY(screen)+scopedMenu.size.height) inView:nil];
}
int main(int argc,char **argv){@autoreleasepool{
    if(argc!=2){fputs("usage: status-probe OUTPUT.json\n",stderr);return 2;}
    [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];[NSApp finishLaunching];
    NSStatusItem *item=[NSStatusBar.systemStatusBar statusItemWithLength:48];item.button.title=@"MAK4";
    NSMenu *menu=[NSMenu new];[menu addItemWithTitle:@"Rehosting probe" action:nil keyEquivalent:@""];item.menu=menu;settle();
    NSWindow *original=item.button.window;NSView *root=original.contentView;
    if(!original || !root){fputs("No native status window\n",stderr);return 1;}
    NSMutableDictionary *report=[NSMutableDictionary new];
    report[@"native"]=@{@"windowClass":NSStringFromClass(original.class),@"rootClass":NSStringFromClass(root.class),@"buttonClass":NSStringFromClass(item.button.class),@"buttonFrame":rect(item.button.frame),@"windowFrame":rect(original.frame),@"rootMethods":methods(root.class),@"windowMethods":methods(original.class),@"buttonMethods":methods(item.button.class),@"buttonFlipped":@(item.button.flipped),@"buttonAction":item.button.action?NSStringFromSelector(item.button.action):@"",@"buttonTarget":item.button.target?NSStringFromClass([item.button.target class]):@""};
    NSRect saved=root.frame;NSPanel *host=[[NSPanel alloc] initWithContentRect:NSMakeRect(900,120,48,40) styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
    host.releasedWhenClosed=NO;host.level=NSStatusWindowLevel+1;host.hidesOnDeactivate=NO;
    __block BOOL tracking=NO;NSString *phase=@"native";
    id observer=[NSNotificationCenter.defaultCenter addObserverForName:NSMenuDidBeginTrackingNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
        if(note.object==menu || note.object==scopedMenu)tracking=YES;
    }];
    auto click=[&](NSMenu *activeMenu){
        NSString *samplePhase=phase;
        NSTimer *timer=[NSTimer timerWithTimeInterval:0.15 repeats:NO block:^(NSTimer *ignored){
            (void)ignored;report[[samplePhase stringByAppendingString:@"PopupWindows"]]=windows();[activeMenu cancelTrackingWithoutAnimation];
        }];
        [NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
        [item.button performClick:nil];[timer invalidate];
    };
    Class originalButtonClass=object_getClass(item.button);
    @try{
        original.contentView=[[NSView alloc] initWithFrame:saved];
        NSView *container=[[NSView alloc] initWithFrame:NSMakeRect(0,0,64,40)];
        host.contentView=container;[container addSubview:root];
        root.frame=NSMakeRect(0,8,64,24);root.autoresizingMask=NSViewMinYMargin|NSViewMaxYMargin;
        [host setFrame:NSMakeRect(900,120,64,40) display:YES];[host orderFrontRegardless];settle();
        report[@"rehosted"]=@{@"buttonWindowClass":NSStringFromClass(item.button.window.class),@"buttonFrame":rect(item.button.frame),@"rootFrame":rect(root.frame),@"hostFrame":rect(host.frame),@"windows":windows()};
        click(menu);
        report[@"trackingStarted"]=@(tracking);
        report[@"buttonStillHosted"]=@(item.button.window==host);
        // Scoped experiment: preserve the original menu model and anchor it to its actual view.
        phase=@"proxy";tracking=NO;scopedMenu=[NSMenu new];[scopedMenu addItemWithTitle:@"Rehosting probe" action:nil keyEquivalent:@""];
        Class proxy=objc_allocateClassPair(originalButtonClass,"MAK4StatusProbeButton",0);
        class_addMethod(proxy,@selector(performClick:),(IMP)proxyClick,"v@:@");objc_registerClassPair(proxy);
        object_setClass(item.button,proxy);
        report[@"proxyMenuSize"]=@[@(scopedMenu.size.width),@(scopedMenu.size.height)];
        click(scopedMenu);report[@"proxyTrackingStarted"]=@(tracking);
    }@catch(NSException *error){report[@"exception"]=@{@"name":error.name,@"reason":error.reason ?: @""};}
    @finally{
        [menu cancelTrackingWithoutAnimation];[NSNotificationCenter.defaultCenter removeObserver:observer];
        object_setClass(item.button,originalButtonClass);scopedMenu=nil;
        host.contentView=[[NSView alloc] initWithFrame:host.contentView.frame];original.contentView=root;root.frame=saved;[host close];
        report[@"restored"]=@(item.button.window==original);[NSStatusBar.systemStatusBar removeStatusItem:item];
    }
    NSError *error=nil;NSData *data=[NSJSONSerialization dataWithJSONObject:report options:NSJSONWritingPrettyPrinted|NSJSONWritingSortedKeys error:&error];
    if(!data || ![data writeToFile:[NSString stringWithUTF8String:argv[1]] options:NSDataWritingAtomic error:&error]){fprintf(stderr,"Save failed: %s\n",error.localizedDescription.UTF8String);return 1;}
    printf("Status rehosting probe saved; restored=%d, menu tracking=%d.\n",[report[@"restored"] boolValue],tracking);
    return [report[@"restored"] boolValue]?0:1;
}}
