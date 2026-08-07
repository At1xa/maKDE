// Mission Control signal probe: records distributed/workspace/Darwin notifications
// and the Dock's window set while Mission Control opens and closes once.
// No capture, no input events, no injection.
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#include <notify.h>
#include <initializer_list>
static NSDate *start;
static void say(NSString *what){printf("%.3f %s\n",-start.timeIntervalSinceNow,what.UTF8String);fflush(stdout);}
static NSString *dock(){
 NSArray *list=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly,kCGNullWindowID));
 NSMutableArray *parts=[NSMutableArray new];
 for(NSDictionary *w in list)if([w[(id)kCGWindowOwnerName] isEqual:@"Dock"]){
  CGRect b;CGRectMakeWithDictionaryRepresentation((CFDictionaryRef)w[(id)kCGWindowBounds],&b);
  [parts addObject:[NSString stringWithFormat:@"L%@ %.0fx%.0f '%@'",w[(id)kCGWindowLayer],b.size.width,b.size.height,w[(id)kCGWindowName] ?: @""]];
 }
 return [parts componentsJoinedByString:@", "];
}
int main(){@autoreleasepool{
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
 start=NSDate.date;
 [NSDistributedNotificationCenter.defaultCenter addObserverForName:nil object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){say([NSString stringWithFormat:@"distributed %@ %@",n.name,n.object ?: @""]);}];
 [NSWorkspace.sharedWorkspace.notificationCenter addObserverForName:nil object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){say([@"workspace " stringByAppendingString:n.name]);}];
 int token;
 for(const char *name:{"com.apple.expose.awake","com.apple.expose.front.awake","com.apple.showdesktop.awake","com.apple.workspaces.awake","com.apple.dock.spaces","com.apple.spaces","com.apple.ec.MissionControl.shown"}){
  NSString *label=@(name);notify_register_dispatch(name,&token,dispatch_get_main_queue(),^(int){say([@"darwin " stringByAppendingString:label]);});
 }
 // Accessibility notifications from the Dock process (public AXObserver).
 pid_t dockPid=[NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.dock"].firstObject.processIdentifier;
 AXObserverRef observer=nullptr;
 if(AXObserverCreate(dockPid,[](AXObserverRef,AXUIElementRef element,CFStringRef name,void *){
   CFTypeRef role=nullptr,title=nullptr;AXUIElementCopyAttributeValue(element,kAXRoleAttribute,&role);AXUIElementCopyAttributeValue(element,kAXTitleAttribute,&title);
   say([NSString stringWithFormat:@"ax %@ role=%@ title=%@",(__bridge NSString *)name,(__bridge id)role,(__bridge id)title]);
   if(role)CFRelease(role);if(title)CFRelease(title);
  },&observer)==kAXErrorSuccess){
  AXUIElementRef app=AXUIElementCreateApplication(dockPid);
  for(CFStringRef name:{kAXCreatedNotification,kAXUIElementDestroyedNotification,kAXWindowCreatedNotification,kAXFocusedUIElementChangedNotification,kAXLayoutChangedNotification,kAXSelectedChildrenChangedNotification,kAXValueChangedNotification,kAXTitleChangedNotification,CFSTR("AXExposeShowAllWindows"),CFSTR("AXExposeExit")}){
   AXError e=AXObserverAddNotification(observer,app,name,nullptr);say([NSString stringWithFormat:@"register %@ -> %d",(__bridge NSString *)name,e]);
  }
  CFRunLoopAddSource(CFRunLoopGetMain(),AXObserverGetRunLoopSource(observer),kCFRunLoopDefaultMode);
 }
 __block NSString *last=dock();say([@"dock " stringByAppendingString:last]);
 NSTimer *watch=[NSTimer scheduledTimerWithTimeInterval:0.05 repeats:YES block:^(NSTimer *){NSString *now=dock();if(![now isEqual:last]){last=now;say([@"dock " stringByAppendingString:now]);}}];
 [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.5]];
 say(@"open Mission Control");
 [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:@"/System/Applications/Mission Control.app"]];
 [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:1.5]];
 say(@"close Mission Control");
 [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:@"/System/Applications/Mission Control.app"]];
 [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:1.5]];
 [watch invalidate];
}}
