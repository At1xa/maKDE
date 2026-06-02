// Exercise the real standalone host without injecting any user application.
#import "../src/panel/panel-host.mm"
#include <cstdio>
static unsigned failures;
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
static void check(bool ok,const char *what){printf("%s: %s\n",ok?"PASS":"FAIL",what);if(!ok)++failures;}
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
int main(int argc,char **argv){@autoreleasepool{
 if(argc!=2 && argc!=3)return 2;
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
 [NSApp finishLaunching];
 NSRunningApplication *original=NSWorkspace.sharedWorkspace.frontmostApplication;
 if([original.bundleIdentifier isEqual:@"com.apple.loginwindow"]){fputs("Unlock the macOS session before running foreground panel checks.\n",stderr);return 2;}
 MAK4PanelHost *host=nil;
 @try {
  // Reuse the existing ordinary desktop app. No new fullscreen window is made.
  NSRunningApplication *desktop=original;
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
    if(!nativePresentation::fullscreen([NSScreen.mainScreen.deviceDescription[@"NSScreenNumber"] unsignedIntValue])){desktop=candidate;break;}
   }
  }
  if(nativePresentation::fullscreen([NSScreen.mainScreen.deviceDescription[@"NSScreenNumber"] unsignedIntValue])){
   fputs("An existing ordinary desktop window is required for panel-host checks.\n",stderr);return 2;
  }
  uint64_t desktopSpace=nativePresentation::space();
  NSString *root=@(argv[1]);
  host=[[MAK4PanelHost alloc] initWithRoot:root configuration:panelConfiguration(root)];host.coordinatesStatus=NO;[host start];pump(.4);
  [host measure];
  NSArray *hostWindows=[host valueForKey:@"windows"];
  MAK4PanelPreview *layoutView=[host viewIn:hostWindows.firstObject];
  layoutView.trayChanged();
  check(![[host valueForKey:@"coverageDirty"] boolValue],"Applet layout changes do not invalidate the window-coverage snapshot during animation");
  unsigned long snapshots=[[host valueForKey:@"snapshots"] unsignedLongValue];
  double worstLayout=0;
  for(int i=0;i<12;++i){double start=CACurrentMediaTime();[host measure];worstLayout=std::max(worstLayout,CACurrentMediaTime()-start);}
  printf("Cached host layout maximum: %.2f ms\n",worstLayout*1000);
  check([[host valueForKey:@"snapshots"] unsignedLongValue]==snapshots,"Repeated animation layout reuses window coverage");
  pid_t fixtureOwner=NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier;
  NSMutableArray *menuFixtures=[NSMutableArray new];
  for(NSPanel *output in hostWindows){auto target=menuSpaces::target(output);
   [menuFixtures addObject:@{@"target":@(target.key().c_str()),@"window":@123,@"context":@0,@"width":@1440,@"height":@48,@"inset":@6}];
  }
  [host remoteChanged:remoteSurface::encode(@{@"pid":@(fixtureOwner),@"end":@200,@"surfaces":menuFixtures}) kind:@"menu"];
  host.coordinatesStatus=YES;
  [host statusChanged:[NSString stringWithFormat:@"%d 32",getpid()]];
  [host remoteChanged:remoteSurface::encode(@{@"pid":@(getpid()),@"surfaces":@[@{@"window":@124,@"context":@0,@"x":@-32,@"y":@0,@"width":@32,@"height":@48}]}) kind:@"tray"];
  [host measure];
  snapshots=[[host valueForKey:@"snapshots"] unsignedLongValue];
  double worstComposition=0;bool unified=true,anchors=true;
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
     if(remote.limitsHitRegion)unified &= [remote hitTest:NSMakePoint(NSMinX(remote.frame)+250,24)]==nil;
     if(menuSpaces::current(menuSpaces::target(output))){
      NSRect screen=[output convertRectToScreen:[remote convertRect:remote.bounds toView:nil]];
      anchors &= NSEqualRects(NSRectFromString([host placement:@{@"pid":@(remote.owner),@"window":@(remote.sourceWindow)}]),screen);
     }
    }
   }
  }
  printf("Complete composition geometry maximum: %.2f ms\n",worstComposition*1000);
  check(unified,"Tasks, clock, global menu and tray share one body coordinate system throughout docking and undocking");
  check(anchors,"Popup geometry comes from the composed panel throughout docking and undocking");
  check([[host valueForKey:@"snapshots"] unsignedLongValue]==snapshots,"Whole-panel animation performs no window-coverage queries");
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
  check(exact && count>0,"fade ownership contains only panel outputs, excluding unrelated windows at the same level");
  check(unrelated.collectionBehavior==behavior,"panel ownership discovery preserves ordinary window behavior");
  [unrelated close];
  printf("initial host: %s\n",host.status.UTF8String);
  NSPanel *panel=nil,*background=nil;
  for(NSWindow *window in NSApp.windows){
   if([window.identifier isEqual:@"mak4.panel"] && menuSpaces::current(menuSpaces::target(window)))panel=(NSPanel *)window;
   if([window.identifier isEqual:@"mak4.panel-background"] && menuSpaces::current(menuSpaces::target(window)))background=(NSPanel *)window;
  }
  check(!background,"Integrated panel does not allocate a separate artwork window");
  background=panel;
  std::map<std::string,NSInteger> spaceWindows;
  for(NSWindow *window in NSApp.windows)if([window.identifier isEqual:@"mak4.panel"]){
   auto target=menuSpaces::target(window);spaceWindows[target.key()]=window.windowNumber;
   check(target.space && !(window.collectionBehavior & (NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorFullScreenAuxiliary)),"Each panel is confined to its native output Space");
  }
  check(spaceWindows.size()==menuSpaces::targets().size(),"All native menu Spaces have an output before first arrival");
  MAK4PanelPreview *view=[host viewIn:panel];
  check(panel.visible && nativePresentation::visible(),"Host uses native visibility on the ordinary desktop");
  check(panel.onActiveSpace,"Panel belongs to the current ordinary Space");
  check(background.visible && NSHeight(background.frame)>NSHeight(view.tasksFrame),"Oxygen shadow surrounds the body inside its floating margins");
  check(!view.drawsBackground && view.drawsChrome,"Host draws one shared background and one KDE clock");
  check(NSHeight(view.tasksFrame)==[panelConfiguration(root)[@"thickness"] doubleValue],"Task hitboxes fill the body without consuming floating gaps");
  if(argc==3){
   NSString *directory=@(argv[2]);[NSFileManager.defaultManager createDirectoryAtPath:directory withIntermediateDirectories:YES attributes:nil error:nil];
   auto capture=[&](NSWindow *window,NSString *name){
    CGImageRef image=CGWindowListCreateImage(CGRectNull,kCGWindowListOptionIncludingWindow,(CGWindowID)window.windowNumber,kCGWindowImageBoundsIgnoreFraming|kCGWindowImageBestResolution);
    if(image){
     NSBitmapImageRep *bitmap=[[NSBitmapImageRep alloc] initWithCGImage:image];CGImageRelease(image);
     check([[bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:[directory stringByAppendingPathComponent:name] atomically:YES],"Captured the test host's own panel surface");
    }else check(false,"Captured the test host's own panel surface");
   };
   capture(panel,[panel.identifier stringByAppendingString:@".png"]);
   // Inspect the actual hover event/drawing path on our own AX fallback, never
   // clicking a native menu or clock. Restore the cursor even if capture fails.
   MAK4AXMenuView *fallback=[host fallbackIn:panel];
   CGEventRef savedEvent=CGEventCreate(nullptr);CGPoint saved=CGEventGetLocation(savedEvent);CFRelease(savedEvent);
   auto move=[](CGPoint point){CGEventRef event=CGEventCreateMouseEvent(nullptr,kCGEventMouseMoved,point,kCGMouseButtonLeft);CGEventPost(kCGHIDEventTap,event);CFRelease(event);};
   @try{
    if(fallback.menuEnd>0){
     NSPoint point=[panel convertPointToScreen:[fallback convertPoint:NSMakePoint(fallback.contentLeft+8,NSMidY(fallback.bounds)) toView:nil]];
     move(CGPointMake(point.x,CGDisplayBounds(CGMainDisplayID()).size.height-point.y));pump(.12);
     check([[fallback valueForKey:@"_hovered"] integerValue]==0,"Physical pointer enters the first global-menu title's full slot");
     capture(panel,@"mak4.panel-hover.png");
     NSBitmapImageRep *bitmap=[fallback bitmapImageRepForCachingDisplayInRect:fallback.bounds];
     [fallback cacheDisplayInRect:fallback.bounds toBitmapImageRep:bitmap];
     [[bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:[directory stringByAppendingPathComponent:@"fallback-view.png"] atomically:YES];
    }
   }@finally{move(saved);pump(.05);}
  }
  id clock=view.accessibilityChildren.lastObject;
  check([[clock accessibilityRole] isEqual:NSAccessibilityStaticTextRole],"Clock is inert static text");
  NSButton *task=view.taskApplet.taskButtons.firstObject;
  NSMenu *(^originalContext)(void)=[task valueForKey:@"contextMenu"];
  ContextDismissFixture *dismiss=[ContextDismissFixture new];
  [task setValue:^NSMenu *{NSMenu *menu=originalContext();menu.delegate=dismiss;return menu;} forKey:@"contextMenu"];
  @try{
   NSPoint point=[task convertPoint:NSMakePoint(NSMidX(task.bounds),NSMidY(task.bounds)) toView:nil];
   NSEvent *event=[NSEvent mouseEventWithType:NSEventTypeRightMouseDown location:point modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:panel.windowNumber context:nil eventNumber:790 clickCount:1 pressure:1];
   [NSApp sendEvent:event];
   check(dismiss.opened && dismiss.closed,"Right click routes through the task hitbox and opens/dismisses a real context menu without executing an action");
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
   check(host.overviewActive && panel.visible && panel.alphaValue==1,"Mission Control leaves client visibility and alpha to the native fade transaction");
   check(fixedGeometry && samples>0 && NSEqualRects(panel.frame,beforeOverview),"Desktop panel keeps its WindowServer width and client frame throughout Mission Control");
  }@finally{
   if(host.overviewActive)[NSWorkspace.sharedWorkspace openURL:missionControl];
   NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:4];
   while(host.overviewActive && deadline.timeIntervalSinceNow>0)pump(.02);
  }
  check(!host.overviewActive && panel.visible && background.visible && panel.alphaValue==1,"Native overview exit restores the persistent desktop panel without polling");
  NSRunningApplication *fullscreen=getenv("MAK4_FULLSCREEN_PID")?[NSRunningApplication runningApplicationWithProcessIdentifier:atoi(getenv("MAK4_FULLSCREEN_PID"))]:nil;
  if(fullscreen){
   AXUIElementRef app=AXUIElementCreateApplication(fullscreen.processIdentifier);CFTypeRef window=nullptr,value=nullptr;
   AXUIElementCopyAttributeValue(app,kAXFocusedWindowAttribute,&window);
   if(window)AXUIElementCopyAttributeValue((AXUIElementRef)window,CFSTR("AXFullScreen"),&value);
   bool existing=value && CFGetTypeID(value)==CFBooleanGetTypeID() && CFBooleanGetValue((CFBooleanRef)value);
   if(value)CFRelease(value);if(window)CFRelease(window);CFRelease(app);
   if(existing){
    [fullscreen activateWithOptions:0];pump(1);
    NSPanel *fullPanel=nil,*fullBackground=nil;
    for(NSWindow *window in NSApp.windows){
     if(!menuSpaces::current(menuSpaces::target(window)))continue;
     if([window.identifier isEqual:@"mak4.panel"])fullPanel=(NSPanel *)window;
     if([window.identifier isEqual:@"mak4.panel-background"])fullBackground=(NSPanel *)window;
    }
    check(!fullBackground,"Fullscreen composition has no separate artwork window");fullBackground=fullPanel;
    check(!nativePresentation::visible() && fullPanel && fullBackground && !fullPanel.visible && !fullBackground.visible,"Fullscreen output and shadow are hidden before reveal");
    check(panel.visible && background.visible && !panel.onActiveSpace,"Desktop output persists on its own Space during fullscreen");
    MAK4PanelPreview *fullView=[host viewIn:fullPanel];
    printf("full panel=%s view=%s tasks=%s configuration=%s\n",NSStringFromRect(fullPanel.frame).UTF8String,NSStringFromRect(fullView.frame).UTF8String,NSStringFromRect(fullView.tasksFrame).UTF8String,fullView.surfaceConfiguration.description.UTF8String);
    check(![fullView.surfaceConfiguration[@"floating"] boolValue] && NSHeight(fullPanel.frame)>=NSHeight(fullView.tasksFrame),"Fullscreen output includes its attached body and shadow");
    for(NSWindow *window in NSApp.windows)if([window.identifier isEqual:@"mak4.panel"]){
     auto found=spaceWindows.find(menuSpaces::target(window).key());
     if(found!=spaceWindows.end())check(found->second==window.windowNumber,"Space transition preserves the pre-existing output window");
    }
    raiseApplication(desktop);pump(.3);
    for(unsigned attempt=0;nativePresentation::space()!=desktopSpace && attempt<12;++attempt){
     auto targets=menuSpaces::targets();NSInteger here=-1,there=-1;
     for(NSUInteger i=0;i<targets.size();++i){if(targets[i].parent==nativePresentation::space())here=i;if(targets[i].parent==desktopSpace)there=i;}
     if(here<0 || there<0)break;
     for(bool down:{true,false}){CGEventRef key=CGEventCreateKeyboardEvent(nullptr,there<here?123:124,down);CGEventSetFlags(key,kCGEventFlagMaskControl);CGEventPost(kCGHIDEventTap,key);CFRelease(key);}
     pump(.8);
    }
    // AppKit may rebuild windows when display parameters change across Spaces.
    for(NSWindow *window in NSApp.windows){
     if([window.identifier isEqual:@"mak4.panel"] && menuSpaces::current(menuSpaces::target(window)))panel=(NSPanel *)window;
     if([window.identifier isEqual:@"mak4.panel-background"] && menuSpaces::current(menuSpaces::target(window)))background=(NSPanel *)window;
    }
    background=panel;
    printf("  return front=%s space=%llu native=%d panel=%d shadow=%d\n",NSWorkspace.sharedWorkspace.frontmostApplication.bundleIdentifier.UTF8String,(unsigned long long)nativePresentation::space(),nativePresentation::visible(),panel.visible,background.visible);
    bool native=nativePresentation::visible();
    check(panel.visible==native && background.visible==native,"Application activation follows the native Space even when macOS keeps the current fullscreen desktop");
    check(panel.alphaValue==1 && background.alphaValue==1,"Space changes do not introduce a custom opacity fade");
   }
  }
 }@finally{[host stop];raiseApplication(original);pump(.3);}
 printf("Panel host: %u failure(s)\n",failures);return failures?1:0;
}}
