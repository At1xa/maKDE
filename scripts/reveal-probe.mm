// Fullscreen menu-bar reveal probe. Registers through AppKit's validated
// +[NSCGSSpace addMenuBarRevealChangedNotificationHandler:] (v24@0:8@?16, block
// handler takes NSUInteger Space and double reveal; the NSNotification descriptor
// belongs to AppKit's observer, not our handler), reuses an EXISTING fullscreen app,
// moves the cursor to the top edge and back, then restores cursor and foreground.
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#import <objc/message.h>
static void pump(double s){[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:s]];}
static NSString *menubar(){
 NSArray *list=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionAll,kCGNullWindowID));
 NSMutableString *out=[NSMutableString new];
 for(NSDictionary *w in list)if([w[(id)kCGWindowName] isEqual:@"Menubar"]){
  CGRect b;CGRectMakeWithDictionaryRepresentation((CFDictionaryRef)w[(id)kCGWindowBounds],&b);
  [out appendFormat:@"[%.0f,%.0f %.0fx%.0f on=%d]",b.origin.x,b.origin.y,b.size.width,b.size.height,[w[(id)kCGWindowIsOnscreen] boolValue]];
 }
 return out;
}
int main(int argc,char **argv){@autoreleasepool{
 if(argc!=2){fputs("usage: reveal-probe FULLSCREEN_BUNDLE_ID\n",stderr);return 2;}
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
 Class space=objc_getClass("NSCGSSpace");SEL add=sel_registerName("addMenuBarRevealChangedNotificationHandler:");
 Method m=space?class_getClassMethod(space,add):nullptr;
 if(!m || strcmp(method_getTypeEncoding(m),"v24@0:8@?16")){fputs("ABI mismatch; refusing\n",stderr);return 1;}
 NSDate *start=NSDate.date;
 void (^handler)(NSUInteger,double)=^(NSUInteger space,double reveal){
  printf("%.3f space=%lu reveal=%g menubar=%s\n",-start.timeIntervalSinceNow,(unsigned long)space,reveal,menubar().UTF8String);fflush(stdout);
 };
 ((void(*)(id,SEL,id))objc_msgSend)(space,add,handler);
 NSRunningApplication *original=NSWorkspace.sharedWorkspace.frontmostApplication;
 NSRunningApplication *target=[NSRunningApplication runningApplicationsWithBundleIdentifier:@(argv[1])].firstObject;
 if(!target){fputs("fullscreen app not running\n",stderr);return 1;}
 CGEventRef c=CGEventCreate(nullptr);CGPoint saved=CGEventGetLocation(c);CFRelease(c);
 printf("0.000 start menubar=%s\n",menubar().UTF8String);
 [target activateWithOptions:NSApplicationActivateIgnoringOtherApps];pump(1.5);
 printf("%.3f activated menubar=%s\n",-start.timeIntervalSinceNow,menubar().UTF8String);
 CGRect screen=CGDisplayBounds(CGMainDisplayID());
 auto move=[&](CGPoint p){CGEventRef e=CGEventCreateMouseEvent(nullptr,kCGEventMouseMoved,p,kCGMouseButtonLeft);CGEventPost(kCGHIDEventTap,e);CFRelease(e);};
 move(CGPointMake(CGRectGetMidX(screen),200));pump(.3);
 for(int y=40;y>=0;y-=10){move(CGPointMake(CGRectGetMidX(screen),y));pump(.03);}
 for(int i=0;i<30;i++){pump(.05);if(i%5==0)printf("%.3f sample menubar=%s\n",-start.timeIntervalSinceNow,menubar().UTF8String);}
 move(CGPointMake(CGRectGetMidX(screen),400));
 for(int i=0;i<30;i++){pump(.05);if(i%5==0)printf("%.3f sample menubar=%s\n",-start.timeIntervalSinceNow,menubar().UTF8String);}
 move(saved);[original activateWithOptions:0];pump(1.0);
 printf("%.3f restored front=%s menubar=%s\n",-start.timeIntervalSinceNow,NSWorkspace.sharedWorkspace.frontmostApplication.localizedName.UTF8String,menubar().UTF8String);
}}
