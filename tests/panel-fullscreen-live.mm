// Integrated panel in an EXISTING fullscreen app (never creates one): hidden while
// the native bar is hidden, at the native position while it is revealed, hidden
// again afterwards. Restores cursor, runtime, host and the original foreground.
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#include <cstdio>
#include <stdexcept>
#include <string>
static unsigned failures;
static void check(bool pass,const std::string &message){printf("%s: %s\n",pass?"PASS":"FAIL",message.c_str());if(!pass)++failures;}
static void pump(double seconds=0.02){[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:seconds]];}
static std::string run(NSString *tool,NSArray *arguments,NSDictionary *environment){
 NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:tool];task.arguments=arguments;
 NSMutableDictionary *env=[NSProcessInfo.processInfo.environment mutableCopy];[env addEntriesFromDictionary:environment];task.environment=env;
 NSPipe *pipe=[NSPipe pipe];task.standardOutput=pipe;task.standardError=pipe;
 if(![task launchAndReturnError:nil])return "";
 NSData *data=[pipe.fileHandleForReading readDataToEndOfFile];[task waitUntilExit];
 return std::string((const char *)data.bytes,data.length);
}
struct Window {NSRect bounds;bool found;};
// On-screen window of pid at layer (CG coordinates, y down).
static Window onscreen(pid_t pid,int layer){
 NSArray *list=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly,kCGNullWindowID));
 for(NSDictionary *info in list){
  if([info[(id)kCGWindowOwnerPID] intValue]!=pid || [info[(id)kCGWindowLayer] intValue]!=layer)continue;
  CGRect b;CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)info[(id)kCGWindowBounds],&b);
  return {NSRectFromCGRect(b),true};
 }
 return {NSZeroRect,false};
}
static Window nativeBar(){
 NSArray *list=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly,kCGNullWindowID));
 for(NSDictionary *info in list)if([info[(id)kCGWindowName] isEqual:@"Menubar"]){
  CGRect b;CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)info[(id)kCGWindowBounds],&b);return {NSRectFromCGRect(b),true};
 }
 return {NSZeroRect,false};
}
static bool fullscreenWindow(pid_t pid){
 NSArray *list=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly,kCGNullWindowID));
 CGRect display=CGDisplayBounds(CGMainDisplayID());
 for(NSDictionary *info in list){
  if([info[(id)kCGWindowOwnerPID] intValue]!=pid || [info[(id)kCGWindowLayer] intValue]!=0)continue;
  CGRect b;CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)info[(id)kCGWindowBounds],&b);
  if(CGRectEqualToRect(b,display))return true;
 }
 return false;
}
static void move(CGPoint p){CGEventRef e=CGEventCreateMouseEvent(nullptr,kCGEventMouseMoved,p,kCGMouseButtonLeft);CGEventPost(kCGHIDEventTap,e);CFRelease(e);}
int main(int argc,char **argv){@autoreleasepool{
 if(argc!=4){fputs("usage: panel-fullscreen-live ROOT FULLSCREEN_BUNDLE_ID OUTPUT_DIR\n",stderr);return 2;}
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
 NSString *root=@(argv[1]),*controller=[root stringByAppendingPathComponent:@"build/menubar-bar"];
 NSRunningApplication *app=[NSRunningApplication runningApplicationsWithBundleIdentifier:@(argv[2])].firstObject;
 if(!app){fputs("The fullscreen app is not running\n",stderr);return 2;}
 NSRunningApplication *original=NSWorkspace.sharedWorkspace.frontmostApplication;
 CGEventRef c=CGEventCreate(nullptr);CGPoint saved=CGEventGetLocation(c);CFRelease(c);
 CGRect display=CGDisplayBounds(CGMainDisplayID());
 NSString *pid=[NSString stringWithFormat:@"%d",app.processIdentifier];
 NSTask *host=[NSTask new];host.executableURL=[NSURL fileURLWithPath:[root stringByAppendingPathComponent:@"build/panel-items"]];host.arguments=@[@"panel",root,@"90"];
 NSMutableDictionary *evidence=[NSMutableDictionary new];
 @try {
  move(CGPointMake(CGRectGetMidX(display),400));
  [app activateWithOptions:NSApplicationActivateIgnoringOtherApps];
  NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:5];
  while(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier!=app.processIdentifier && deadline.timeIntervalSinceNow>0)pump();
  pump(1);
  bool existing=fullscreenWindow(app.processIdentifier);
  check(existing,"Reusing the existing fullscreen app (no fixture created)");
  if(existing){
   [host launchAndReturnError:nil];
   std::string reply=run(controller,@[root,@"on",@"--pid",pid],@{@"MAK4_MENU_CONFIG":@"config/panel.json"});
   check(reply.find("integrated=1")!=std::string::npos && reply.find("fullScreen=1")!=std::string::npos,"Global Menu runtime loads in the fullscreen app: "+reply.substr(0,reply.find('\n')));
   pump(1.5);
   Window bar=nativeBar(),menu=onscreen(app.processIdentifier,NSStatusWindowLevel+2),task=onscreen(host.processIdentifier,kCGStatusWindowLevel);
   check(!bar.found && !menu.found && !task.found,"Hidden native bar: no Global Menu or task strip over fullscreen content");
   for(int y=40;y>=0;y-=10){move(CGPointMake(CGRectGetMidX(display),y));pump(.03);}
   Window revealedBar{},revealedMenu{},revealedTask{};
   deadline=[NSDate dateWithTimeIntervalSinceNow:3];
   while(deadline.timeIntervalSinceNow>0){
    revealedBar=nativeBar();revealedMenu=onscreen(app.processIdentifier,NSStatusWindowLevel+2);revealedTask=onscreen(host.processIdentifier,kCGStatusWindowLevel);
    if(revealedBar.found && NSMinY(revealedBar.bounds)==0 && revealedMenu.found && NSMinY(revealedMenu.bounds)==0 && revealedTask.found && NSMinY(revealedTask.bounds)==0)break;
    pump(.05);
   }
   check(revealedBar.found && NSMinY(revealedBar.bounds)==0,"Top-edge hover reveals the native bar");
   check(revealedMenu.found && NSMinY(revealedMenu.bounds)==0,"Global Menu follows the native reveal");
   check(revealedTask.found && NSMinY(revealedTask.bounds)==0,"Task strip follows the native reveal");
   check(revealedTask.found && revealedMenu.found && NSMinX(revealedMenu.bounds)>NSMinX(revealedTask.bounds),"Global Menu starts after the leftmost application task slot");
   move(CGPointMake(CGRectGetMidX(display),400));
   bool hidden=false;deadline=[NSDate dateWithTimeIntervalSinceNow:4];
   while(!hidden && deadline.timeIntervalSinceNow>0){
    pump(.1);
    hidden=!onscreen(app.processIdentifier,NSStatusWindowLevel+2).found && !onscreen(host.processIdentifier,kCGStatusWindowLevel).found;
   }
   check(hidden,"Both hide again when the native bar hides");
   reply=run(controller,@[root,@"status",@"--pid",pid],@{});
   evidence[@"runtime"]=@(reply.c_str());
  }
 }@catch(NSException *exception){check(false,exception.reason.UTF8String);}
 run(controller,@[root,@"off",@"--pid",pid],@{});
 if(host.running){[host terminate];[host waitUntilExit];}
 move(saved);[original activateWithOptions:0];pump(1);
 check(app.terminated==NO,"Fullscreen app is still running");
 check(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier==original.processIdentifier,"Original foreground restored");
 evidence[@"failures"]=@(failures);
 [[NSJSONSerialization dataWithJSONObject:evidence options:NSJSONWritingPrettyPrinted error:nil] writeToFile:[@(argv[3]) stringByAppendingPathComponent:@"fullscreen-result.json"] atomically:YES];
 puts(failures?"Fullscreen panel: FAILED":"Fullscreen panel: passed");return failures?1:0;
}}
