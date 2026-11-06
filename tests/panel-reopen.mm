#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#include <cstdio>
#include <stdexcept>
static void require(bool condition,const char *message){if(!condition)throw std::runtime_error(message);}
static void pump(){[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.02]];}
static NSDictionary *read(NSString *path){NSData *data=[NSData dataWithContentsOfFile:path];return data?[NSJSONSerialization JSONObjectWithData:data options:0 error:nil]:nil;}
static id attribute(AXUIElementRef element,CFStringRef key){CFTypeRef value=nullptr;AXUIElementCopyAttributeValue(element,key,&value);return CFBridgingRelease(value);}
static AXUIElementRef taskButton(AXUIElementRef element,NSString *label,unsigned depth=0){
 if([attribute(element,kAXRoleAttribute) isEqual:(id)kAXButtonRole] &&
    ([attribute(element,kAXTitleAttribute) isEqual:label] ||
     [attribute(element,kAXDescriptionAttribute) isEqual:label]))return (AXUIElementRef)CFRetain(element);
 if(depth>=10)return nullptr;
 for(id child in attribute(element,kAXChildrenAttribute) ?: @[])
  if(AXUIElementRef found=taskButton((__bridge AXUIElementRef)child,label,depth+1))return found;
 return nullptr;
}
static pid_t panelPID(){
 CFMessagePortRef host=CFMessagePortCreateRemote(nullptr,CFSTR("org.mak4.panel.host"));
 require(host,"Installed panel is required");CFDataRef reply=nullptr;
 SInt32 result=CFMessagePortSendRequest(host,1,nullptr,.5,.5,kCFRunLoopDefaultMode,&reply);CFRelease(host);
 require(result==kCFMessagePortSuccess && reply,"Installed panel did not respond");
 NSString *text=[[NSString alloc] initWithData:(__bridge NSData *)reply encoding:NSUTF8StringEncoding];CFRelease(reply);
 int pid=0;require(sscanf(text.UTF8String,"PASS: panel host replies; pid=%d",&pid)==1 && pid>0,"Invalid installed panel identity");return pid;
}
static id fullscreen(pid_t pid){
 AXUIElementRef app=AXUIElementCreateApplication(pid);CFTypeRef window=nullptr,value=nullptr;
 AXError error=AXUIElementCopyAttributeValue(app,kAXFocusedWindowAttribute,&window);
 if(error==kAXErrorSuccess && window)error=AXUIElementCopyAttributeValue((AXUIElementRef)window,CFSTR("AXFullScreen"),&value);
 id result=error==kAXErrorSuccess && value && CFGetTypeID(value)==CFBooleanGetTypeID()?(__bridge id)value:NSNull.null;
 if(window)CFRelease(window);CFRelease(app);
 if(value)CFRelease(value);return result;
}
struct Restore {
 __strong NSRunningApplication *original;
 __strong NSRunningApplication *fixture;
 __strong NSURL *url;
 ~Restore(){if(fixture && [fixture.bundleIdentifier isEqual:@"org.mak4.test.panel-reopen"] && [fixture.bundleURL.URLByStandardizingPath isEqual:url.URLByStandardizingPath])[fixture terminate];[original activateWithOptions:0];}
};
int main(int argc,char **argv){@autoreleasepool{
 if(argc!=3)return 2;
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
 if([NSWorkspace.sharedWorkspace.frontmostApplication.bundleIdentifier isEqual:@"com.apple.loginwindow"]){fputs("Unlock the macOS desktop before running menu checks.\n",stderr);return 2;}
 NSString *directory=[NSString stringWithUTF8String:argv[2]],*report=[directory stringByAppendingPathComponent:@"fixture.json"];
 [NSFileManager.defaultManager removeItemAtPath:report error:nil];
 Restore restore;restore.original=NSWorkspace.sharedWorkspace.frontmostApplication;restore.url=[NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[1]] isDirectory:YES];
 if(![[NSBundle bundleWithURL:restore.url].bundleIdentifier isEqual:@"org.mak4.test.panel-reopen"]){fputs("Expected the dedicated mak4 fixture bundle\n",stderr);return 2;}
 id before=fullscreen(restore.original.processIdentifier);
 try {
  pid_t host=panelPID();
  // A normal windowless app, never a fullscreen fixture. Save and reuse the
  // existing foreground app/Space for restoration, without toggling fullscreen.
  NSWorkspaceOpenConfiguration *configuration=NSWorkspaceOpenConfiguration.configuration;configuration.activates=NO;configuration.hides=YES;configuration.arguments=@[report];configuration.allowsRunningApplicationSubstitution=NO;
  __block NSRunningApplication *fixture=nil;__block NSError *launchError=nil;__block BOOL launched=NO;
  [NSWorkspace.sharedWorkspace openApplicationAtURL:restore.url configuration:configuration completionHandler:^(NSRunningApplication *app,NSError *error){fixture=app;launchError=error;launched=YES;}];
  NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:10];while(!launched && deadline.timeIntervalSinceNow>0)pump();
  restore.fixture=fixture;require(launched && !launchError && fixture,"Cannot launch dedicated fixture");
  while(!read(report) && deadline.timeIntervalSinceNow>0)pump();
  NSDictionary *initial=read(report);require(initial && ![initial[@"visibleWindow"] boolValue],"Fixture did not start windowless");
  AXUIElementRef application=AXUIElementCreateApplication(host),button=nullptr;
  while(!button && deadline.timeIntervalSinceNow>0){
   button=taskButton(application,fixture.localizedName);
   if(!button)pump();
  }
  CFRelease(application);
  require(button!=nullptr,"Fixture task missing from installed panel accessibility");
  AXError pressed=AXUIElementPerformAction(button,kAXPressAction);CFRelease(button);
  require(pressed==kAXErrorSuccess,"Installed panel task press failed");
  while([read(report)[@"reopens"] unsignedIntegerValue]<[initial[@"reopens"] unsignedIntegerValue]+1 && deadline.timeIntervalSinceNow>0)pump();
  NSDictionary *after=read(report);
  require([after[@"pid"] isEqual:initial[@"pid"]],"Panel launched another instance");
  require([after[@"reopens"] unsignedIntegerValue]>[initial[@"reopens"] unsignedIntegerValue] && [after[@"visibleWindow"] boolValue],"Panel did not deliver reopen to the windowless application");
  [restore.original activateWithOptions:0];NSDate *settle=[NSDate dateWithTimeIntervalSinceNow:2];
  while(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier!=restore.original.processIdentifier && settle.timeIntervalSinceNow>0)pump();
  id restored=fullscreen(restore.original.processIdentifier);
  require(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier==restore.original.processIdentifier,"Original foreground application was not restored");
  require(before==NSNull.null || [before isEqual:restored],"Original fullscreen state changed");
  puts("PASS: installed panel task reopened the windowless app with the same PID; original foreground/fullscreen restored");return 0;
 }catch(const std::exception &error){fprintf(stderr,"%s\n",error.what());return 1;}
}}
