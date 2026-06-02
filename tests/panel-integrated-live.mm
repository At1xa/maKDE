// Integrated panel, live: real host (panel-items panel) + Global Menu runtime in
// the dedicated signed fixture only (never T3 or other user apps). Restores the
// fixture, host and original foreground/fullscreen state on every exit path.
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#include <cstdio>
#include <csignal>
#include <stdexcept>
#include <string>
static unsigned failures;
static void check(bool pass,const std::string &message){printf("%s: %s\n",pass?"PASS":"FAIL",message.c_str());if(!pass)++failures;}
static void require(bool condition,const char *message){if(!condition)throw std::runtime_error(message);}
static void pump(double seconds=0.02){[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:seconds]];}
static id fullscreen(pid_t pid){
 AXUIElementRef app=AXUIElementCreateApplication(pid);CFTypeRef window=nullptr,value=nullptr;
 AXError error=AXUIElementCopyAttributeValue(app,kAXFocusedWindowAttribute,&window);
 if(error==kAXErrorSuccess && window)error=AXUIElementCopyAttributeValue((AXUIElementRef)window,CFSTR("AXFullScreen"),&value);
 id result=error==kAXErrorSuccess && value && CFGetTypeID(value)==CFBooleanGetTypeID()?(__bridge id)value:NSNull.null;
 if(window)CFRelease(window);CFRelease(app);if(value)CFRelease(value);return result;
}
static std::string run(NSString *tool,NSArray *arguments,NSDictionary *environment){
 NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:tool];task.arguments=arguments;
 NSMutableDictionary *env=[NSProcessInfo.processInfo.environment mutableCopy];[env addEntriesFromDictionary:environment];task.environment=env;
 NSPipe *pipe=[NSPipe pipe];task.standardOutput=pipe;task.standardError=pipe;
 NSError *error=nil;require([task launchAndReturnError:&error],"Cannot start menu controller");
 NSData *data=[pipe.fileHandleForReading readDataToEndOfFile];[task waitUntilExit];
 return std::string((const char *)data.bytes,data.length);
}
struct Window {NSRect bounds;int layer;bool found;};
// CG coordinates (y down from the primary display's top).
static Window windowOf(pid_t pid,int layer){
 NSArray *list=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly,kCGNullWindowID));
 for(NSDictionary *info in list){
  if([info[(id)kCGWindowOwnerPID] intValue]!=pid || (layer>=0 && [info[(id)kCGWindowLayer] intValue]!=layer))continue;
  CGRect b;CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)info[(id)kCGWindowBounds],&b);
  return {NSRectFromCGRect(b),[info[(id)kCGWindowLayer] intValue],true};
 }
 return {NSZeroRect,0,false};
}
static id attribute(AXUIElementRef element,CFStringRef name){CFTypeRef value=nullptr;AXUIElementCopyAttributeValue(element,name,&value);return CFBridgingRelease(value);}
static void walk(AXUIElementRef element,int depth,void (^visit)(AXUIElementRef)){
 visit(element);if(depth>8)return;
 for(id child in attribute(element,kAXChildrenAttribute) ?: @[])walk((__bridge AXUIElementRef)child,depth+1,visit);
}
static NSArray *windows(pid_t pid){AXUIElementRef app=AXUIElementCreateApplication(pid);NSArray *result=attribute(app,kAXWindowsAttribute) ?: @[];CFRelease(app);return result;}
// Leftmost task button of the host, in AX (top-left) screen coordinates.
static double firstTaskX(pid_t host){
 __block double x=INFINITY;
 for(id window in windows(host))walk((__bridge AXUIElementRef)window,0,^(AXUIElementRef e){
  if(![attribute(e,kAXRoleAttribute) isEqual:(id)kAXButtonRole])return;
  AXValueRef position=(__bridge AXValueRef)attribute(e,kAXPositionAttribute);CGPoint p;
  if(position && AXValueGetValue(position,(AXValueType)kAXValueCGPointType,&p))x=std::min(x,(double)p.x);
 });
 return x;
}
static AXUIElementRef menuTitle(pid_t pid,NSString *title){
 __block AXUIElementRef found=nullptr;
 for(id window in windows(pid))walk((__bridge AXUIElementRef)window,0,^(AXUIElementRef e){
  if(!found && [attribute(e,kAXRoleAttribute) isEqual:(id)kAXMenuBarItemRole] && [attribute(e,kAXTitleAttribute) isEqual:title])found=(AXUIElementRef)CFRetain(e);
 });
 return found;
}
// Right edge of the app's native AX menu bar items (Apple menu excluded), screen x.
static double nativeMenuEnd(pid_t pid){
 AXUIElementRef app=AXUIElementCreateApplication(pid);id bar=attribute(app,kAXMenuBarAttribute);CFRelease(app);double end=0;
 for(id item in attribute((__bridge AXUIElementRef)bar,kAXChildrenAttribute) ?: @[]){
  if([attribute((__bridge AXUIElementRef)item,kAXTitleAttribute) isEqual:@"Apple"])continue;
  CGPoint p;CGSize z;AXValueRef position=(__bridge AXValueRef)attribute((__bridge AXUIElementRef)item,kAXPositionAttribute),size=(__bridge AXValueRef)attribute((__bridge AXUIElementRef)item,kAXSizeAttribute);
  if(position && size && AXValueGetValue(position,(AXValueType)kAXValueCGPointType,&p) && AXValueGetValue(size,(AXValueType)kAXValueCGSizeType,&z))end=std::max(end,(double)(p.x+z.width));
 }
 return end;
}
static double menuEndOf(const std::string &reply){
 auto at=reply.find("menuEnd=");return at==std::string::npos?-1:atof(reply.c_str()+at+8);
}
struct Restore {
 __strong NSRunningApplication *original,*fixture;
 __strong NSTask *host;
 __strong NSString *controller,*root;
 pid_t injected=0;
 ~Restore(){
  if(injected)run(controller,@[root,@"off",@"--pid",[NSString stringWithFormat:@"%d",injected]],@{});
  if(fixture && [fixture.bundleIdentifier isEqual:@"org.mak4.test.panel-reopen"])[fixture terminate];
  if(host.running){[host terminate];[host waitUntilExit];}
  [original activateWithOptions:0];
 }
};
int main(int argc,char **argv){@autoreleasepool{
 if(argc!=4){fputs("usage: panel-integrated-live ROOT FIXTURE.app OUTPUT_DIR\n",stderr);return 2;}
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
 NSString *root=[NSString stringWithUTF8String:argv[1]],*output=[NSString stringWithUTF8String:argv[3]];
 NSURL *url=[NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[2]] isDirectory:YES];
 require([[NSBundle bundleWithURL:url].bundleIdentifier isEqual:@"org.mak4.test.panel-reopen"],"Expected the dedicated mak4 fixture bundle");
 Restore restore;restore.original=NSWorkspace.sharedWorkspace.frontmostApplication;
 restore.controller=[root stringByAppendingPathComponent:@"build/menubar-bar"];restore.root=root;
 id before=fullscreen(restore.original.processIdentifier);
 NSMutableDictionary *evidence=[NSMutableDictionary new];
 try {
  CFMessagePortRef existing=CFMessagePortCreateRemote(nullptr,CFSTR("org.mak4.panel.host"));
  if(existing){CFRelease(existing);throw std::runtime_error("Stop the installed panel before running the isolated integrated fixture");}
  // This fixture exercises the attached 24 pt configuration. Keep its contract
  // independent of the user's saved thickness and the production 48 pt default.
  NSString *panelConfig=[output stringByAppendingPathComponent:@"integrated-panel.json"];
  NSMutableDictionary *settings=[[NSJSONSerialization JSONObjectWithData:[NSData dataWithContentsOfFile:[root stringByAppendingPathComponent:@"config/panel.json"]] options:0 error:nil] mutableCopy];
  require(settings!=nil,"Cannot read fixture panel configuration");
  settings[@"thickness"]=@24;settings[@"floating"]=@NO;
  require([[NSJSONSerialization dataWithJSONObject:settings options:0 error:nil] writeToFile:panelConfig atomically:YES],"Cannot write fixture panel configuration");
  NSWorkspaceOpenConfiguration *configuration=NSWorkspaceOpenConfiguration.configuration;configuration.activates=NO;
  configuration.arguments=@[[output stringByAppendingPathComponent:@"integrated-fixture.json"],@"--menus"];configuration.allowsRunningApplicationSubstitution=NO;configuration.createsNewApplicationInstance=YES;
  __block NSRunningApplication *fixture=nil;__block BOOL launched=NO;
  [NSWorkspace.sharedWorkspace openApplicationAtURL:url configuration:configuration completionHandler:^(NSRunningApplication *app,NSError *){fixture=app;launched=YES;}];
  NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:10];while(!launched && deadline.timeIntervalSinceNow>0)pump();
  restore.fixture=fixture;require(fixture!=nil,"Cannot launch dedicated fixture");
  while(!fixture.finishedLaunching && deadline.timeIntervalSinceNow>0)pump();
  NSWorkspaceOpenConfiguration *reopen=NSWorkspaceOpenConfiguration.configuration;reopen.activates=YES;
  __block BOOL reopened=NO;
  [NSWorkspace.sharedWorkspace openApplicationAtURL:url configuration:reopen completionHandler:^(NSRunningApplication *,NSError *){reopened=YES;}];
  deadline=[NSDate dateWithTimeIntervalSinceNow:10];
  while((!reopened || !windowOf(fixture.processIdentifier,0).found) && deadline.timeIntervalSinceNow>0)pump();
  require(windowOf(fixture.processIdentifier,0).found,"Dedicated fixture did not open its ordinary desktop window");
  restore.host=[NSTask new];restore.host.executableURL=[NSURL fileURLWithPath:[root stringByAppendingPathComponent:@"build/panel-items"]];
  NSMutableDictionary *hostEnvironment=[NSProcessInfo.processInfo.environment mutableCopy];hostEnvironment[@"MAK4_MENU_CONFIG"]=panelConfig;restore.host.environment=hostEnvironment;
  restore.host.arguments=@[@"panel",root,@"60"];NSError *error=nil;require([restore.host launchAndReturnError:&error],"Cannot start integrated host");
  pid_t host=restore.host.processIdentifier;
  while(!windowOf(host,kCGStatusWindowLevel+1).found && deadline.timeIntervalSinceNow>0)pump(.05);
  Window hostWindow=windowOf(host,kCGStatusWindowLevel+1);
  check(hostWindow.found && NSMinY(hostWindow.bounds)==0 && NSMinX(hostWindow.bounds)==0,"Host occupies the native bar position at the status level");
  check(std::isfinite(firstTaskX(host)),"Host exposes task buttons to accessibility");
  // Both fallback and injected menus follow the leftmost task applet.
  [fixture activateWithOptions:NSApplicationActivateIgnoringOtherApps];
  deadline=[NSDate dateWithTimeIntervalSinceNow:5];
  while(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier!=fixture.processIdentifier && deadline.timeIntervalSinceNow>0)pump();
  pump(.8);
  double native=nativeMenuEnd(fixture.processIdentifier),baseline=firstTaskX(host);
  check(native>0 && std::isfinite(baseline) && baseline>=0 && baseline<24,"Tasks occupy the left panel edge while the uninjected app retains its native menu");
  std::string reply=run(restore.controller,@[root,@"on",@"--pid",[NSString stringWithFormat:@"%d",fixture.processIdentifier]],@{@"MAK4_MENU_CONFIG":panelConfig});
  restore.injected=fixture.processIdentifier;
  check(reply.find("PASS:")!=std::string::npos && reply.find("integrated=1")!=std::string::npos,"Global Menu runtime loads in integrated mode: "+reply.substr(0,reply.find('\n')));
  check(reply.find("nativeTitlesRetired=1")!=std::string::npos && reply.find("nativeTitleWindows=0")!=std::string::npos,"Native title windows are retired at the producer without hiding views");
  [fixture activateWithOptions:NSApplicationActivateIgnoringOtherApps];
  deadline=[NSDate dateWithTimeIntervalSinceNow:5];
  while(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier!=fixture.processIdentifier && deadline.timeIntervalSinceNow>0)pump();
  pump(.5);
  reply=run(restore.controller,@[root,@"status",@"--pid",[NSString stringWithFormat:@"%d",fixture.processIdentifier]],@{});
  double end=menuEndOf(reply);
  std::string composed=run([root stringByAppendingPathComponent:@"build/panel-items"],@[@"status"],@{});
  Window menu=windowOf(fixture.processIdentifier,NSStatusWindowLevel+2);
  check(end>0 && composed.find("menuLayers=1")!=std::string::npos && (!menu.found || !NSIntersectsRect(menu.bounds,hostWindow.bounds)),"Global Menu is hosted in the composition; its source stays outside the visible panel");
  double shifted=firstTaskX(host);
  check(fabs(shifted-baseline)<0.5,"Switching to the injected Global Menu preserves leftmost task placement (task x "+std::to_string(shifted)+")");
  hostWindow=windowOf(host,kCGStatusWindowLevel+1);
  AXUIElementRef file=menuTitle(fixture.processIdentifier,@"File");
  check(file!=nullptr,"Global Menu exposes File as an AX menu bar item");
  if(file){
   CGPoint position;AXValueRef value=(__bridge AXValueRef)attribute(file,kAXPositionAttribute);AXValueGetValue(value,(AXValueType)kAXValueCGPointType,&position);
   AXUIElementPerformAction(file,kAXPressAction);
   Window popup{};deadline=[NSDate dateWithTimeIntervalSinceNow:3];
   while(!(popup=windowOf(fixture.processIdentifier,kCGPopUpMenuWindowLevel)).found && deadline.timeIntervalSinceNow>0)pump(.05);
   check(popup.found && fabs(NSMinY(popup.bounds)-24)<=1 && fabs(NSMinX(popup.bounds)-position.x)<=12,"AX press opens the native File menu under its KDE title");
   AXUIElementPerformAction(file,kAXCancelAction);
   deadline=[NSDate dateWithTimeIntervalSinceNow:3];
   while(windowOf(fixture.processIdentifier,kCGPopUpMenuWindowLevel).found && deadline.timeIntervalSinceNow>0)pump(.05);
   check(!windowOf(fixture.processIdentifier,kCGPopUpMenuWindowLevel).found,"AX cancel closes the native menu");
   CFRelease(file);
  }
  reply=run(restore.controller,@[root,@"off",@"--pid",[NSString stringWithFormat:@"%d",fixture.processIdentifier]],@{});restore.injected=0;
  check(reply.find("native title lifecycle restored")!=std::string::npos && reply.find("nativeTitleWindows=0")==std::string::npos,"Native title windows are rebuilt when the runtime retires: "+reply.substr(0,reply.find('\n')));
  pump(.5);
  check(!windowOf(fixture.processIdentifier,NSStatusWindowLevel+2).found && fabs(firstTaskX(host)-baseline)<0.5,"Retiring the runtime removes its source window and preserves task placement");
  auto number=[](double v)->id{return std::isfinite(v)?(id)@(v):(id)NSNull.null;};
  evidence[@"menuEnd"]=number(end);evidence[@"nativeMenuEnd"]=number(native);evidence[@"taskX"]=@{@"fallback":number(baseline),@"withMenu":number(shifted)};
 }catch(const std::exception &error){check(false,error.what());}
 [restore.original activateWithOptions:0];NSDate *settle=[NSDate dateWithTimeIntervalSinceNow:2];
 while(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier!=restore.original.processIdentifier && settle.timeIntervalSinceNow>0)pump();
 id restored=fullscreen(restore.original.processIdentifier);
 check(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier==restore.original.processIdentifier && (before==NSNull.null || [before isEqual:restored]),"Original foreground app and fullscreen state restored");
 evidence[@"originalFullscreen"]=before;evidence[@"restoredFullscreen"]=restored ?: NSNull.null;evidence[@"failures"]=@(failures);
 [[NSJSONSerialization dataWithJSONObject:evidence options:NSJSONWritingPrettyPrinted error:nil] writeToFile:[output stringByAppendingPathComponent:@"integrated-result.json"] atomically:YES];
 puts(failures?"Integrated panel: FAILED":"Integrated panel: passed");return failures?1:0;
}}
