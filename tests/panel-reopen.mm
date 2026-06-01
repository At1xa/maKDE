#import "../src/panel/dock-items.hpp"
#import <ApplicationServices/ApplicationServices.h>
#include <cstdio>
#include <stdexcept>
static void require(bool condition,const char *message){if(!condition)throw std::runtime_error(message);}
static void pump(){[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.02]];}
static NSDictionary *read(NSString *path){NSData *data=[NSData dataWithContentsOfFile:path];return data?[NSJSONSerialization JSONObjectWithData:data options:0 error:nil]:nil;}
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
 if(argc!=3 && argc!=5)return 2;
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
 if([NSWorkspace.sharedWorkspace.frontmostApplication.bundleIdentifier isEqual:@"com.apple.loginwindow"]){fputs("Unlock the macOS desktop before running menu checks.\n",stderr);return 2;}
 NSString *directory=[NSString stringWithUTF8String:argv[2]],*report=[directory stringByAppendingPathComponent:@"fixture.json"];
 [NSFileManager.defaultManager removeItemAtPath:report error:nil];
 Restore restore;restore.original=NSWorkspace.sharedWorkspace.frontmostApplication;restore.url=[NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[1]] isDirectory:YES];
 if(![[NSBundle bundleWithURL:restore.url].bundleIdentifier isEqual:@"org.mak4.test.panel-reopen"]){fputs("Expected the dedicated mak4 fixture bundle\n",stderr);return 2;}
 id before=fullscreen(restore.original.processIdentifier);
 try {
  // A normal windowless app, never a fullscreen fixture. Save and reuse the
  // existing foreground app/Space for restoration, without toggling fullscreen.
  NSWorkspaceOpenConfiguration *configuration=NSWorkspaceOpenConfiguration.configuration;configuration.activates=NO;configuration.hides=YES;configuration.arguments=@[report];configuration.allowsRunningApplicationSubstitution=NO;
  __block NSRunningApplication *fixture=nil;__block NSError *launchError=nil;__block BOOL launched=NO;
  [NSWorkspace.sharedWorkspace openApplicationAtURL:restore.url configuration:configuration completionHandler:^(NSRunningApplication *app,NSError *error){fixture=app;launchError=error;launched=YES;}];
  NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:10];while(!launched && deadline.timeIntervalSinceNow>0)pump();
  restore.fixture=fixture;require(launched && !launchError && fixture,"Cannot launch dedicated fixture");
  while(!read(report) && deadline.timeIntervalSinceNow>0)pump();
  NSDictionary *initial=read(report);require(initial && ![initial[@"visibleWindow"] boolValue],"Fixture did not start windowless");
  MAK4DockItems *model=[MAK4DockItems new];NSString *identity=nil;
  while(!identity && deadline.timeIntervalSinceNow>0){
   [model refresh];for(NSDictionary *item in model.items)if([item[@"pids"] containsObject:@(fixture.processIdentifier)])identity=item[@"id"];
   if(!identity)pump();
  }
  require(identity!=nil,"Fixture missing from independent model");
  __block BOOL opened=NO;__block NSError *openError=nil;
  [model openItem:identity completion:^(NSError *error){openError=error;opened=YES;}];
  while((!opened || [read(report)[@"reopens"] unsignedIntegerValue]<[initial[@"reopens"] unsignedIntegerValue]+1) && deadline.timeIntervalSinceNow>0)pump();
  NSDictionary *after=read(report);
  require(opened && !openError,"Panel primary activation failed");
  require([after[@"pid"] isEqual:initial[@"pid"]],"Panel launched another instance");
  require([after[@"reopens"] unsignedIntegerValue]>[initial[@"reopens"] unsignedIntegerValue] && [after[@"visibleWindow"] boolValue],"Panel did not deliver reopen to the windowless application");
  if(argc==5){
   NSDate *focusDeadline=[NSDate dateWithTimeIntervalSinceNow:3];
   while(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier!=fixture.processIdentifier && focusDeadline.timeIntervalSinceNow>0)pump();
   require(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier==fixture.processIdentifier,"Popup fixture is not foreground");
   // Native popup discovery requires a normal foreground Space. This ordinary
   // fixture is never fullscreen; the user's existing fullscreen app is preserved.
   NSTask *test=[NSTask new];test.executableURL=[NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[3]]];test.arguments=@[[NSString stringWithUTF8String:argv[4]]];
   NSError *error=nil;require([test launchAndReturnError:&error],"Cannot start menu regression suite");
   NSDate *testDeadline=[NSDate dateWithTimeIntervalSinceNow:45];while(test.running && testDeadline.timeIntervalSinceNow>0)pump();
   if(test.running)[test terminate];require(!test.running && test.terminationStatus==0,"Menu regression suite failed");
  }
  [restore.original activateWithOptions:0];NSDate *settle=[NSDate dateWithTimeIntervalSinceNow:2];
  while(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier!=restore.original.processIdentifier && settle.timeIntervalSinceNow>0)pump();
  id restored=fullscreen(restore.original.processIdentifier);
  require(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier==restore.original.processIdentifier,"Original foreground application was not restored");
  require(before==NSNull.null || [before isEqual:restored],"Original fullscreen state changed");
  NSDictionary *evidence=@{@"initial":initial,@"after":after,@"foregroundRestored":@YES,@"originalFullscreen":before,@"restoredFullscreen":restored,@"newFullscreenFixture":@NO,@"menuSuite":@(argc==5)};
  [[NSJSONSerialization dataWithJSONObject:evidence options:NSJSONWritingPrettyPrinted error:nil] writeToFile:[directory stringByAppendingPathComponent:@"result.json"] atomically:YES];
  puts("PASS: running windowless app received reopen, same PID, visible window; original foreground/fullscreen restored");return 0;
 }catch(const std::exception &error){fprintf(stderr,"%s\n",error.what());return 1;}
}}
