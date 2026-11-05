// The real panel host on the current ordinary desktop, without injecting any application:
// one window per Space, shared body coordinates through docking, the 50 ms
// layout limit, fade ownership, a task context menu and Mission Control (opened and closed).
#import "../src/panel/panel-host.mm"
#include "check.hpp"
@interface UpdateScheduleFixture : MAK4PanelHost
@end
@implementation UpdateScheduleFixture
- (void)buildWindows {}
- (void)layoutPanels {}
- (void)postStatusLayout {}
- (void)updateFallback:(pid_t)pid {(void)pid;}
@end
@interface ContextDismissFixture : NSObject<NSMenuDelegate>
@property BOOL opened,closed;
@end
@implementation ContextDismissFixture
- (void)menuWillOpen:(NSMenu *)menu {
 self.opened=YES;
 NSTimer *timer=[NSTimer timerWithTimeInterval:.08 repeats:NO block:^(NSTimer *){[menu cancelTrackingWithoutAnimation];}];
 [NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
}
- (void)menuDidClose:(NSMenu *)menu{(void)menu;self.closed=YES;}
@end
static void pump(double seconds){
 NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:seconds];
 while(deadline.timeIntervalSinceNow>0){
  NSEvent *event=[NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate dateWithTimeIntervalSinceNow:std::min(.01,deadline.timeIntervalSinceNow)] inMode:NSDefaultRunLoopMode dequeue:YES];
  if(event)[NSApp sendEvent:event];
  [NSApp updateWindows];
 }
}
static void raiseApplication(NSRunningApplication *application){
 AXUIElementRef app=AXUIElementCreateApplication(application.processIdentifier);CFTypeRef window=nullptr;
 if(AXUIElementCopyAttributeValue(app,kAXFocusedWindowAttribute,&window)==kAXErrorSuccess && window)AXUIElementPerformAction((AXUIElementRef)window,kAXRaiseAction);
 if(window)CFRelease(window);CFRelease(app);[application activateWithOptions:NSApplicationActivateIgnoringOtherApps];
}
static int dockingState(NSString *root){
 MAK4PanelHost *host=[[MAK4PanelHost alloc] initWithRoot:root configuration:@{@"integrated":@YES,@"floating":@YES}];
 [host adoptDesktop:std::string("desktop-a")];
 [host setTouching:true];
 check::that([[host valueForKey:@"docked"] boolValue],"A touching window docks its desktop");
 [host adoptDesktop:std::string()];
 [host updateTouching:@[]];[host setTouching:false];
 [host adoptDesktop:std::string("desktop-a")];
 check::that([[host valueForKey:@"docked"] boolValue] && menuSurface::floatingness==0,
             "Returning from fullscreen restores the docked pose immediately");
 [host adoptDesktop:std::string("desktop-b")];
 check::that(![[host valueForKey:@"docked"] boolValue] && menuSurface::floatingness==1,
             "A different desktop keeps its independent floating pose");
 [host adoptDesktop:std::string("desktop-a")];
 check::that([[host valueForKey:@"docked"] boolValue] && menuSurface::floatingness==0,
             "Switching desktops preserves the saved docked pose");
 [host setTouching:false];
 check::that(![[host valueForKey:@"docked"] boolValue],"Coverage changes apply without waiting for a timer");
 [host setTouching:true];
 [host adoptDesktop:std::string()];
 [host setTouching:false];
 check::that(![[host valueForKey:@"docked"] boolValue],
             "Fullscreen has no desktop coverage state");
 [host adoptDesktop:std::string("desktop-a")];
 check::that([[host valueForKey:@"docked"] boolValue] && menuSurface::floatingness==0,
             "Fullscreen coverage cannot overwrite the saved desktop pose");
 return check::finish("Panel docking state");
}
static int updateSchedule(NSString *root){
 UpdateScheduleFixture *host=[[UpdateScheduleFixture alloc] initWithRoot:root configuration:@{@"panelCovered":@NO}];
 host.coordinatesStatus=NO;[host setValue:@YES forKey:@"running"];
 [host scheduleMeasure];[host scheduleFrameRefreshWithCoverage:NO];pump(.04);
 check::that([[host valueForKey:@"snapshots"] unsignedLongValue]==1,"Measure before frame refresh consumes coverage only once");
 [host scheduleFrameRefresh];[host scheduleMeasure];pump(.04);
 check::that([[host valueForKey:@"snapshots"] unsignedLongValue]==2,"Frame refresh before measure consumes coverage only once");
 [host scheduleMeasure];[host measure];
 [host scheduleFrameRefreshWithCoverage:NO];pump(.04);
 check::that([[host valueForKey:@"snapshots"] unsignedLongValue]==3,"A synchronous Space measurement survives the later frame refresh");
 [host scheduleFrameRefreshWithCoverage:NO];[host scheduleFrameRefresh];pump(.04);
 check::that([[host valueForKey:@"snapshots"] unsignedLongValue]==4,"A new window invalidates coverage even with a refresh already queued");
 [host setValue:@NO forKey:@"running"];
 return check::finish("Panel update scheduling");
}
static int ownerWatch(NSString *root){
 __weak MAK4PanelHost *released=nil;
 @autoreleasepool{
  MAK4PanelHost *host=[[MAK4PanelHost alloc] initWithRoot:root configuration:@{}];
  released=host;
  [host watchOwner:getpid()];
  NSDictionary *watches=[host valueForKey:@"ownerExits"];
  NSValue *token=watches[@(getpid())];
  bool same=token.pointerValue!=nullptr;
  for(unsigned i=0;i<1000;++i){[host watchOwner:getpid()];same&=watches[@(getpid())]==token;}
  check::that(same && watches.count==1,"Host announcements retain one watcher and one token for an unchanged process");
  NSMutableDictionary *rebinds=[host valueForKey:@"statusRebinds"];
  rebinds[@(getpid())]=@123;
  [host statusChanged:[NSString stringWithFormat:@"%d -1",getpid()]];
  check::that(rebinds.count==0 && watches.count==0,"Retired status owners release rebind state and their exit watcher");
  [host statusChanged:[NSString stringWithFormat:@"%d 0",getpid()]];
  check::that(watches.count==1,"A retired owner can announce a new item and receive a fresh watcher");
  [host statusChanged:[NSString stringWithFormat:@"%d -1",getpid()]];
 }
 @autoreleasepool{
  // An owner that publishes and exits, with no width or retirement notice of its own.
  UpdateScheduleFixture *host=[[UpdateScheduleFixture alloc] initWithRoot:root configuration:@{}];
  NSTask *transient=[NSTask launchedTaskWithLaunchPath:@"/bin/sleep" arguments:@[@"0.2"]];
  pid_t gone=transient.processIdentifier;
  host.coordinatesStatus=YES;
  [host remoteChanged:remoteSurface::encode(@{@"pid":@(gone),@"surfaces":@[@{@"window":@125,@"context":@0,@"x":@-32,@"y":@0,@"width":@32,@"height":@48}]}) kind:@"tray"];
  [host remoteChanged:remoteSurface::encode(@{@"pid":@(gone),@"end":@100,@"surfaces":@[]}) kind:@"menu"];
  NSDictionary *tray=[host valueForKey:@"traySurfaces"],*menus=[host valueForKey:@"menuSurfaces"],*watches=[host valueForKey:@"ownerExits"];
  check::that(tray[@(gone)] && menus[@(gone)] && watches[@(gone)],"A publishing owner's tray and menu content is held and watched");
  [transient waitUntilExit];
  for(int i=0;i<100 && (tray[@(gone)] || menus[@(gone)]);++i)pump(.02);
  check::that(!tray[@(gone)] && !menus[@(gone)] && !watches[@(gone)],"An owner's tray and menu content leaves with its process");
  host.coordinatesStatus=NO;
 }
 pump(.04);
 check::that(released==nil,"Exit watcher callbacks do not retain the host after teardown");
 @autoreleasepool{
  MAK4PanelHost *host=[[MAK4PanelHost alloc] initWithRoot:root configuration:@{}];
  auto events=mak4_window_events_start(^(uint32_t type,uint32_t window){(void)type;(void)window;});
  Ivar field=class_getInstanceVariable(MAK4PanelHost.class,"_windowEvents");
  check::that(events && field,"Coverage watcher can belong to an unstarted host");
  if(events && field)memcpy((char *)(__bridge void *)host+ivar_getOffset(field),&events,sizeof events);
  else mak4_window_events_stop(events);
 }
 auto events=mak4_window_events_start(^(uint32_t type,uint32_t window){(void)type;(void)window;});
 check::that(events!=nullptr,"Host deallocation releases coverage subscriptions without an explicit stop");
 mak4_window_events_stop(events);
 return check::finish("Panel owner watcher");
}
int main(int argc,char **argv){@autoreleasepool{
 if(argc!=2 && !(argc==3 && (!strcmp(argv[2],"--docking-state-only") || !strcmp(argv[2],"--update-schedule-only") || !strcmp(argv[2],"--owner-watch-only"))))return 2;
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
 if(argc==3){
  if(!strcmp(argv[2],"--docking-state-only"))return dockingState(@(argv[1]));
  if(!strcmp(argv[2],"--owner-watch-only"))return ownerWatch(@(argv[1]));
  return updateSchedule(@(argv[1]));
 }
 [NSApp finishLaunching];
 NSRunningApplication *original=NSWorkspace.sharedWorkspace.frontmostApplication;
 if([original.bundleIdentifier isEqual:@"com.apple.loginwindow"]){fputs("Unlock the macOS session before running foreground panel checks.\n",stderr);return 2;}
 MAK4PanelHost *host=nil;
 @try {
  // Reuse the existing ordinary desktop app. No new fullscreen window is made.
  if(nativePresentation::fullscreen([NSScreen.mainScreen.deviceDescription[@"NSScreenNumber"] unsignedIntValue])){
   for(NSRunningApplication *candidate in NSWorkspace.sharedWorkspace.runningApplications){
    if(candidate.activationPolicy!=NSApplicationActivationPolicyRegular || candidate.processIdentifier==getpid())continue;
    AXUIElementRef app=AXUIElementCreateApplication(candidate.processIdentifier);CFTypeRef window=nullptr,value=nullptr;
    AXUIElementCopyAttributeValue(app,kAXFocusedWindowAttribute,&window);
    if(window)AXUIElementCopyAttributeValue((AXUIElementRef)window,CFSTR("AXFullScreen"),&value);
    bool ordinary=value && CFGetTypeID(value)==CFBooleanGetTypeID() && !CFBooleanGetValue((CFBooleanRef)value);
    if(value)CFRelease(value);if(window)CFRelease(window);CFRelease(app);
    if(!ordinary)continue;
    raiseApplication(candidate);pump(.5);
    if(!nativePresentation::fullscreen([NSScreen.mainScreen.deviceDescription[@"NSScreenNumber"] unsignedIntValue]))break;
   }
  }
  if(nativePresentation::fullscreen([NSScreen.mainScreen.deviceDescription[@"NSScreenNumber"] unsignedIntValue])){
   fputs("An existing ordinary desktop window is required for panel-host checks.\n",stderr);return 2;
  }
  NSString *root=@(argv[1]);
  host=[[MAK4PanelHost alloc] initWithRoot:root configuration:panelConfiguration(root)];host.coordinatesStatus=NO;[host start];pump(.4);
  [host measure];
  NSArray *hostWindows=[host valueForKey:@"windows"];
  MAK4PanelPreview *layoutView=[host viewIn:hostWindows.firstObject];
  layoutView.trayChanged();
  check::that(![[host valueForKey:@"coverageDirty"] boolValue],"Applet layout changes do not invalidate the window-coverage snapshot during animation");
  unsigned long snapshots=[[host valueForKey:@"snapshots"] unsignedLongValue];
  double worstLayout=0;
  for(int i=0;i<12;++i){double start=CACurrentMediaTime();[host measure];worstLayout=std::max(worstLayout,CACurrentMediaTime()-start);}
  check::that(worstLayout<.05,"Cached host layout stays under the 50 ms interaction limit");
  check::that([[host valueForKey:@"snapshots"] unsignedLongValue]==snapshots,"Repeated animation layout reuses window coverage");
  pid_t fixtureOwner=NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier;
  NSMutableArray *menuFixtures=[NSMutableArray new];
  for(NSPanel *output in hostWindows){auto target=menuSpaces::target(output);
   [menuFixtures addObject:@{@"target":@(target.key().c_str()),@"window":@123,@"context":@0,@"width":@1440,@"height":@48,@"inset":@6}];
  }
  [host remoteChanged:remoteSurface::encode(@{@"pid":@(fixtureOwner),@"end":@200,@"surfaces":menuFixtures}) kind:@"menu"];
  host.coordinatesStatus=YES;
  [host statusChanged:[NSString stringWithFormat:@"%d 32",getpid()]];
  [host remoteChanged:remoteSurface::encode(@{@"pid":@(getpid()),@"surfaces":@[@{@"window":@124,@"context":@0,@"x":@-32,@"y":@0,@"width":@32,@"height":@48,@"length":@32}]}) kind:@"tray"];
  [host measure];
  snapshots=[[host valueForKey:@"snapshots"] unsignedLongValue];
  double worstComposition=0;bool unified=true;
  NSMutableArray *envelopes=[NSMutableArray new];for(NSPanel *output in hostWindows)[envelopes addObject:[NSValue valueWithRect:output.frame]];
  for(int gap: {8,6,3,0,2,5,8}){
   menuSurface::floatingness=gap/8.0;double start=CACurrentMediaTime();[host layoutPanels];
   worstComposition=std::max(worstComposition,CACurrentMediaTime()-start);
   NSUInteger outputIndex=0;
   for(NSPanel *output in hostWindows){
    unified &= NSEqualRects(output.frame,[envelopes[outputIndex++] rectValue]);
    NSView *body=[host compositionIn:output];MAK4PanelPreview *content=[host viewIn:output];
    unified &= content.superview==body && [host fallbackIn:output].superview==body && NSEqualRects(content.frame,body.bounds);
    for(NSView *child in body.subviews)if([child isKindOfClass:MAK4RemoteSurfaceView.class]){
     MAK4RemoteSurfaceView *remote=(MAK4RemoteSurfaceView *)child;
     unified &= remote.superview==body && NSMinY(remote.frame)==0;
     unified &= [remote hitTest:NSMakePoint(NSMinX(remote.frame)+1,24)]==nil;
    }
   }
  }
  check::that(worstComposition<.05,"Whole-panel composition per docking frame stays under 50 ms");
  check::that(unified,"Tasks, clock, global menu and tray share one body coordinate system throughout docking and undocking");
  check::that([[host valueForKey:@"snapshots"] unsignedLongValue]==snapshots,"Whole-panel animation performs no window-coverage queries");
  host.coordinatesStatus=NO;
  [host statusChanged:[NSString stringWithFormat:@"%d -1",getpid()]];
  [host remoteChanged:remoteSurface::encode(@{@"pid":@(fixtureOwner),@"end":@-1,@"surfaces":@[]}) kind:@"menu"];
  [host measure];
  NSWindow *unrelated=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,100,100) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
  unrelated.releasedWhenClosed=NO;unrelated.level=NSStatusWindowLevel+1;
  NSWindowCollectionBehavior behavior=unrelated.collectionBehavior;
  std::istringstream outputs([host fadeWindows].UTF8String);
  uint32_t output;uint64_t space;bool exact=true;NSUInteger count=0;
  while(outputs>>output>>space){
   NSWindow *owned=[NSApp windowWithWindowNumber:output];
   exact=exact && [owned.identifier isEqual:@"mak4.panel"] && output!=(uint32_t)unrelated.windowNumber && menuSpaces::target(owned).parent==space;++count;
  }
  check::that(exact && count>0,"fade ownership contains only panel outputs, excluding unrelated windows at the same level");
  check::that(unrelated.collectionBehavior==behavior,"panel ownership discovery preserves ordinary window behavior");
  [unrelated close];
  NSPanel *panel=nil;bool separateArtwork=false;
  for(NSWindow *window in NSApp.windows){
   if([window.identifier isEqual:@"mak4.panel"] && menuSpaces::current(menuSpaces::target(window)))panel=(NSPanel *)window;
   separateArtwork|=[window.identifier isEqual:@"mak4.panel-background"];
  }
  check::that(!separateArtwork,"Integrated panel does not allocate a separate artwork window");
  std::map<std::string,NSInteger> spaceWindows;
  for(NSWindow *window in NSApp.windows)if([window.identifier isEqual:@"mak4.panel"]){
   auto target=menuSpaces::target(window);spaceWindows[target.key()]=window.windowNumber;
   check::that(target.space && !(window.collectionBehavior & (NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorFullScreenAuxiliary)),"Each panel is confined to its native output Space");
  }
  check::that(spaceWindows.size()==menuSpaces::targets().size(),"All native menu Spaces have an output before first arrival");
  MAK4PanelPreview *view=[host viewIn:panel];
  check::that(panel.visible && nativePresentation::visible(),"Host uses native visibility on the ordinary desktop");
  check::that(panel.onActiveSpace,"Panel belongs to the current ordinary Space");
  check::that(NSHeight(panel.frame)>NSHeight(view.tasksFrame),"Oxygen shadow surrounds the body inside its floating margins");
  check::that(!view.drawsBackground && view.drawsChrome,"Host draws one shared background and one KDE clock");
  check::that(NSHeight(view.tasksFrame)==[panelConfiguration(root)[@"thickness"] doubleValue],"Task hitboxes fill the body without consuming floating gaps");
  id clock=view.accessibilityChildren.lastObject;
  check::that([[clock accessibilityRole] isEqual:NSAccessibilityStaticTextRole],"Clock is inert static text");
  NSButton *task=view.taskApplet.taskButtons.firstObject;
  NSMenu *(^originalContext)(void)=[task valueForKey:@"contextMenu"];
  ContextDismissFixture *dismiss=[ContextDismissFixture new];
  [task setValue:^NSMenu *{NSMenu *menu=originalContext();menu.delegate=dismiss;return menu;} forKey:@"contextMenu"];
  @try{
   NSPoint point=[task convertPoint:NSMakePoint(NSMidX(task.bounds),NSMidY(task.bounds)) toView:nil];
   NSEvent *event=[NSEvent mouseEventWithType:NSEventTypeRightMouseDown location:point modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:panel.windowNumber context:nil eventNumber:790 clickCount:1 pressure:1];
   [NSApp sendEvent:event];
   check::that(dismiss.opened && dismiss.closed,"Right click routes through the task hitbox and opens/dismisses a real context menu without executing an action");
  }@finally{[task setValue:originalContext forKey:@"contextMenu"];}
  NSURL *missionControl=[NSURL fileURLWithPath:@"/System/Applications/Mission Control.app"];
  NSRect beforeOverview=panel.frame;
  @try {
   [NSWorkspace.sharedWorkspace openURL:missionControl];
   NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:4];
   while(!host.overviewActive && deadline.timeIntervalSinceNow>0)pump(.02);
   bool fixedGeometry=true;NSUInteger samples=0;
   NSDate *geometryDeadline=[NSDate dateWithTimeIntervalSinceNow:.6];
   while(geometryDeadline.timeIntervalSinceNow>0){
    pump(.015);
    NSArray *windows=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionAll,kCGNullWindowID));
    for(NSDictionary *entry in windows)if([entry[(id)kCGWindowNumber] integerValue]==panel.windowNumber){
     CGRect frame={};CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)entry[(id)kCGWindowBounds],&frame);
     fixedGeometry=fixedGeometry && std::fabs(frame.size.width-NSWidth(beforeOverview))<.5;++samples;
    }
   }
   check::that(host.overviewActive && panel.visible && panel.alphaValue==1,"Mission Control leaves client visibility and alpha to the native fade transaction");
   check::that(fixedGeometry && samples>0 && NSEqualRects(panel.frame,beforeOverview),"Desktop panel keeps its WindowServer width and client frame throughout Mission Control");
  }@finally{
   if(host.overviewActive)[NSWorkspace.sharedWorkspace openURL:missionControl];
   NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:4];
   while(host.overviewActive && deadline.timeIntervalSinceNow>0)pump(.02);
  }
  check::that(!host.overviewActive && panel.visible && panel.alphaValue==1,"Native overview exit restores the persistent desktop panel without polling");
 }@finally{[host stop];raiseApplication(original);pump(.3);}
 return check::finish("Panel host");
}}
