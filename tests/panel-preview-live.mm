#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#include <csignal>
#include <stdexcept>
#include <string>
static void require(bool value,const char *message){if(!value)throw std::runtime_error(message);}
static void pump(){[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.02]];}
static id fullscreen(pid_t pid){
 AXUIElementRef app=AXUIElementCreateApplication(pid);CFTypeRef window=nullptr,value=nullptr;
 AXError error=AXUIElementCopyAttributeValue(app,kAXFocusedWindowAttribute,&window);
 if(error==kAXErrorSuccess && window)error=AXUIElementCopyAttributeValue((AXUIElementRef)window,CFSTR("AXFullScreen"),&value);
 id result=error==kAXErrorSuccess && value && CFGetTypeID(value)==CFBooleanGetTypeID()?(__bridge id)value:NSNull.null;
 if(window)CFRelease(window);CFRelease(app);if(value)CFRelease(value);return result;
}
static NSArray *windows(pid_t pid){
 NSArray *all=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly,kCGNullWindowID));
 NSMutableArray *owned=[NSMutableArray new];for(NSDictionary *entry in all)if([entry[(id)kCGWindowOwnerPID] intValue]==pid)[owned addObject:entry];return owned;
}
static NSDictionary *read(NSString *path){NSData *data=[NSData dataWithContentsOfFile:path];return data?[NSJSONSerialization JSONObjectWithData:data options:0 error:nil]:nil;}
static id attribute(AXUIElementRef element,CFStringRef name){CFTypeRef value=nullptr;return AXUIElementCopyAttributeValue(element,name,&value)==kAXErrorSuccess?CFBridgingRelease(value):nil;}
static AXUIElementRef findButton(AXUIElementRef element,NSString *label,unsigned depth=0){
 if(depth>10)return nullptr;
 if([attribute(element,kAXRoleAttribute) isEqual:(id)kAXButtonRole] && ([attribute(element,kAXDescriptionAttribute) isEqual:label] || [attribute(element,kAXTitleAttribute) isEqual:label]))return (AXUIElementRef)CFRetain(element);
 NSArray *children=attribute(element,kAXChildrenAttribute);if(![children isKindOfClass:NSArray.class] || children.count>200)return nullptr;
 for(id child in children){AXUIElementRef found=findButton((__bridge AXUIElementRef)child,label,depth+1);if(found)return found;}return nullptr;
}
int main(int argc,char **argv){@autoreleasepool{
 if(argc!=5)return 2;
 NSURL *fixtureURL=[NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[3]] isDirectory:YES];
 if(![[NSBundle bundleWithURL:fixtureURL].bundleIdentifier isEqual:@"org.mak4.test.panel-reopen"]){fputs("Expected the dedicated mak4 fixture bundle\n",stderr);return 2;}
 NSRunningApplication *original=NSWorkspace.sharedWorkspace.frontmostApplication;
 id before=fullscreen(original.processIdentifier); // Inspect existing fullscreen before any test surface.
 NSTask *task=nil;__block NSRunningApplication *fixture=nil;
 try{
  NSMutableArray *checks=[NSMutableArray new];
  for(NSString *mode in @[@"expiry",@"SIGTERM",@"SIGINT",@"SIGHUP",@"AXPress",@"MouseClick"]){
   NSString *report=nil;NSDictionary *initial=nil;
   if([mode isEqual:@"AXPress"] || [mode isEqual:@"MouseClick"]){
    require([NSRunningApplication runningApplicationsWithBundleIdentifier:@"org.mak4.test.panel-reopen"].count==0,"A reopen fixture is already running; run live suites serially");
    report=[[NSString stringWithUTF8String:argv[4]] stringByAppendingPathComponent:@"preview-fixture.json"];[NSFileManager.defaultManager removeItemAtPath:report error:nil];
    NSWorkspaceOpenConfiguration *configuration=NSWorkspaceOpenConfiguration.configuration;configuration.activates=NO;configuration.hides=YES;configuration.allowsRunningApplicationSubstitution=NO;configuration.arguments=@[report];
    __block BOOL launched=NO;__block NSError *launchError=nil;
    [NSWorkspace.sharedWorkspace openApplicationAtURL:fixtureURL configuration:configuration completionHandler:^(NSRunningApplication *app,NSError *error){fixture=app;launchError=error;launched=YES;}];
    NSDate *launchDeadline=[NSDate dateWithTimeIntervalSinceNow:8];while((!launched || !read(report)) && launchDeadline.timeIntervalSinceNow>0)pump();
    initial=read(report);require(launched && !launchError && fixture && initial && ![initial[@"visibleWindow"] boolValue],"Cannot start a windowless reopen fixture");
   }
   task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[1]]];
   task.arguments=[mode isEqual:@"expiry"]?@[@"component-preview",[NSString stringWithUTF8String:argv[2]],@"48",@"2"]:@[@"component-preview",[NSString stringWithUTF8String:argv[2]],@"24"];
   NSError *error=nil;require([task launchAndReturnError:&error],"Cannot launch interactive preview");
   NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:8];
   while(windows(task.processIdentifier).count==0 && task.running && deadline.timeIntervalSinceNow>0)pump();
   NSArray *shown=windows(task.processIdentifier);require(shown.count==1,"Preview did not display exactly one window");
   if(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier!=original.processIdentifier)
    throw std::runtime_error(std::string("Preview stole application focus (")+original.localizedName.UTF8String+" -> "+(NSWorkspace.sharedWorkspace.frontmostApplication.localizedName.UTF8String ?: "?")+", mode "+mode.UTF8String+")");
   id during=fullscreen(original.processIdentifier);require(before==NSNull.null || [during isEqual:before],"Preview changed the original fullscreen state");
   BOOL reopened=NO;
   if([mode isEqual:@"AXPress"] || [mode isEqual:@"MouseClick"]){
    AXUIElementRef app=AXUIElementCreateApplication(task.processIdentifier),button=nullptr;
    while(!button && task.running && deadline.timeIntervalSinceNow>0){button=findButton(app,fixture.localizedName);if(!button)pump();}
    CFRelease(app);require(button!=nullptr,"Live preview task button is absent from accessibility");
    if([mode isEqual:@"AXPress"]){
     AXError pressed=AXUIElementPerformAction(button,kAXPressAction);CFRelease(button);require(pressed==kAXErrorSuccess,"Live preview rejected accessibility press");
    }else{
     id position=attribute(button,kAXPositionAttribute),size=attribute(button,kAXSizeAttribute);CFRelease(button);
     CGPoint point={};CGSize extent={};
     require(position && size && AXValueGetValue((__bridge AXValueRef)position,kAXValueTypeCGPoint,&point) && AXValueGetValue((__bridge AXValueRef)size,kAXValueTypeCGSize,&extent),"Cannot locate physical task button");
     point.x+=extent.width/2;point.y+=extent.height/2;
     CGEventRef cursor=CGEventCreate(nullptr);CGPoint saved=CGEventGetLocation(cursor);CFRelease(cursor);
     CGEventRef down=CGEventCreateMouseEvent(nullptr,kCGEventLeftMouseDown,point,kCGMouseButtonLeft),up=CGEventCreateMouseEvent(nullptr,kCGEventLeftMouseUp,point,kCGMouseButtonLeft);
     CGEventSetFlags(down,0);CGEventSetFlags(up,0);CGEventPost(kCGHIDEventTap,down);CGEventPost(kCGHIDEventTap,up);CFRelease(down);CFRelease(up);
     NSDate *clickWait=[NSDate dateWithTimeIntervalSinceNow:.1];while(clickWait.timeIntervalSinceNow>0)pump();
     CGEventRef restore=CGEventCreateMouseEvent(nullptr,kCGEventMouseMoved,saved,kCGMouseButtonLeft);CGEventPost(kCGHIDEventTap,restore);CFRelease(restore);
    }
    while([read(report)[@"reopens"] unsignedIntegerValue]<[initial[@"reopens"] unsignedIntegerValue]+1 && deadline.timeIntervalSinceNow>0)pump();
    NSDictionary *after=read(report);reopened=[after[@"pid"] isEqual:initial[@"pid"]] && [after[@"visibleWindow"] boolValue] && [after[@"reopens"] unsignedIntegerValue]>[initial[@"reopens"] unsignedIntegerValue];
    require(reopened,"Live preview press did not reopen the existing fixture PID");
    [fixture terminate];NSDate *settle=[NSDate dateWithTimeIntervalSinceNow:3];while(!fixture.terminated && settle.timeIntervalSinceNow>0)pump();require(fixture.terminated,"Reopen fixture did not exit");fixture=nil;
    [original activateWithOptions:0];while(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier!=original.processIdentifier && settle.timeIntervalSinceNow>0)pump();
   }
   if(![mode isEqual:@"expiry"])kill(task.processIdentifier,[mode isEqual:@"SIGTERM"]?SIGTERM:[mode isEqual:@"SIGHUP"]?SIGHUP:SIGINT);
   while(task.running && deadline.timeIntervalSinceNow>0)pump();
   require(!task.running,"Preview did not stop by its deadline");
   require(task.terminationReason==NSTaskTerminationReasonExit && task.terminationStatus==0,"Preview did not exit cleanly");
   require(windows(task.processIdentifier).count==0,"Preview left a visible window after exit");
   require(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier==original.processIdentifier,"Preview exit changed application focus");
   [checks addObject:@{@"mode":mode,@"visibleWindows":@(shown.count),@"cleanExit":@YES,@"focusPreserved":@YES,@"samePIDReopen":@(reopened)}];task=nil;
  }
  id after=fullscreen(original.processIdentifier);require(before==NSNull.null || [after isEqual:before],"Fullscreen state was not preserved");
  NSDictionary *evidence=@{@"checks":checks,@"originalPID":@(original.processIdentifier),@"originalFullscreen":before,@"restoredFullscreen":after,@"newFullscreenFixture":@NO};
  NSData *json=[NSJSONSerialization dataWithJSONObject:evidence options:NSJSONWritingPrettyPrinted error:nil];fwrite(json.bytes,1,json.length,stdout);puts("");return 0;
 }catch(const std::exception &error){if(fixture && [fixture.bundleIdentifier isEqual:@"org.mak4.test.panel-reopen"] && [fixture.bundleURL isEqual:fixtureURL])[fixture terminate];[original activateWithOptions:0];if(task.running){kill(task.processIdentifier,SIGKILL);[task waitUntilExit];}fprintf(stderr,"%s\n",error.what());return 1;}
}}
