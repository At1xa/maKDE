// Native AX fallback tracking, using only our own disposable menu application.
#import "../src/panel/panel-host.mm"
#include <cstdio>
static void pump(double seconds){
 NSDate *until=[NSDate dateWithTimeIntervalSinceNow:seconds];
 while(until.timeIntervalSinceNow>0){
  NSEvent *event=[NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate dateWithTimeIntervalSinceNow:.01] inMode:NSDefaultRunLoopMode dequeue:YES];
  if(event)[NSApp sendEvent:event];[NSApp updateWindows];
 }
}
static bool selected(id item){
 CFTypeRef value=nullptr;bool active=false;
 if(AXUIElementCopyAttributeValue((__bridge AXUIElementRef)item,kAXSelectedAttribute,&value)==kAXErrorSuccess && value && CFGetTypeID(value)==CFBooleanGetTypeID())active=CFBooleanGetValue((CFBooleanRef)value);
 if(value)CFRelease(value);return active;
}
int main(int argc,char **argv){@autoreleasepool{
 if(argc!=2)return 2;
 setvbuf(stdout,nullptr,_IONBF,0);
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];[NSApp finishLaunching];
 NSRunningApplication *original=NSWorkspace.sharedWorkspace.frontmostApplication;
 if([original.bundleIdentifier isEqual:@"com.apple.loginwindow"])return 2;
 NSString *report=[NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
 NSTask *fixture=[NSTask new];fixture.executableURL=[NSURL fileURLWithPath:@(argv[1])];fixture.arguments=@[report,@"--menus"];
 NSError *error=nil;if(![fixture launchAndReturnError:&error]){fprintf(stderr,"%s\n",error.localizedDescription.UTF8String);return 1;}
 unsigned failures=0;
 auto check=[&](bool pass,const char *message){printf("%s: %s\n",pass?"PASS":"FAIL",message);if(!pass)++failures;};
 MAK4AXMenuView *view=nil;
 NSWindow *host=nil;
 @try {
  NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:4];
  while(![NSFileManager.defaultManager fileExistsAtPath:report] && deadline.timeIntervalSinceNow>0)pump(.02);
  [[NSRunningApplication runningApplicationWithProcessIdentifier:fixture.processIdentifier] activateWithOptions:NSApplicationActivateIgnoringOtherApps];pump(.3);
  view=[[MAK4AXMenuView alloc] initWithFrame:NSMakeRect(0,0,800,48)];view.font=[NSFont menuBarFontOfSize:14];view.foreground=NSColor.whiteColor;view.highlightedText=appletHover::foreground(view.foreground);
  host=[[NSWindow alloc] initWithContentRect:view.frame styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];host.releasedWhenClosed=NO;host.contentView=view;
  __block BOOL completed=NO;
  [view showApplication:fixture.processIdentifier screen:NSScreen.mainScreen.frame finished:^{completed=YES;CFRunLoopStop(CFRunLoopGetMain());}];
  CFRunLoopTimerRef queryDeadline=CFRunLoopTimerCreateWithHandler(nullptr,CFAbsoluteTimeGetCurrent()+2,0,0,0,^(CFRunLoopTimerRef){CFRunLoopStop(CFRunLoopGetMain());});
  CFRunLoopAddTimer(CFRunLoopGetMain(),queryDeadline,kCFRunLoopCommonModes);CFRunLoopRun();
  CFRunLoopTimerInvalidate(queryDeadline);CFRelease(queryDeadline);
  check(completed,"Fallback discovery completes asynchronously without blocking the panel");
  MAK4AXMenuView *copy=[[MAK4AXMenuView alloc] initWithFrame:view.frame];
  copy.font=view.font;copy.foreground=view.foreground;copy.highlightedText=view.highlightedText;
  [copy showItems:view.menuItems];[view clear];view=copy;host.contentView=view;
  NSArray *items=[view valueForKey:@"_items"];NSDictionary *file=nil;
  for(NSDictionary *item in items)if([item[@"title"] isEqual:@"File"])file=item;
  check(file!=nil,"Own fixture exposes its File menu through the fallback");
  check([file[@"enabled"] boolValue],"Fixture File menu is enabled");
  if(file){
   for(unsigned cycle=0;cycle<2;++cycle){
    NSRect rect=[file[@"rect"] rectValue];
    NSEvent *event=[NSEvent mouseEventWithType:NSEventTypeLeftMouseDown location:[view convertPoint:NSMakePoint(NSMidX(rect),NSMidY(rect)) toView:nil] modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:host.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1];
    [view mouseDown:event];
    check([view valueForKey:@"_pressedElement"]==file[@"element"],"Fallback hitbox dispatches to the intended AX menu item");
    deadline=[NSDate dateWithTimeIntervalSinceNow:3];
    while(!selected(file[@"element"]) && deadline.timeIntervalSinceNow>0)pump(.02);
    check(selected(file[@"element"]),"Fallback begins native menu tracking in its owner");
    if(cycle)[view clear];else [view cancelMenu];
    deadline=[NSDate dateWithTimeIntervalSinceNow:3];
    while(selected(file[@"element"]) && deadline.timeIntervalSinceNow>0)pump(.02);
    check(!selected(file[@"element"]),cycle?"Fallback withdrawal ends native menu tracking":"Space/overview cancellation ends native menu tracking");
   }
  }
 }@finally{
  [view clear];[view finishMenuWork];
  [host close];
  if(fixture.running){[fixture terminate];[fixture waitUntilExit];}
  [NSFileManager.defaultManager removeItemAtPath:report error:nil];
  [original activateWithOptions:NSApplicationActivateIgnoringOtherApps];pump(.2);
 }
 return failures?1:0;
}}
