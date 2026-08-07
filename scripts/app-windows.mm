// Read-only: all WindowServer windows of one bundle id (any Space): layer, bounds, on-screen.
#import <AppKit/AppKit.h>
int main(int argc,char **argv){@autoreleasepool{
 if(argc!=2)return 2;
 NSRunningApplication *app=[NSRunningApplication runningApplicationsWithBundleIdentifier:@(argv[1])].firstObject;if(!app)return 1;
 NSArray *list=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionAll,kCGNullWindowID));
 for(NSDictionary *w in list){if([w[(id)kCGWindowOwnerPID] intValue]!=app.processIdentifier)continue;
  CGRect b;CGRectMakeWithDictionaryRepresentation((CFDictionaryRef)w[(id)kCGWindowBounds],&b);
  if(b.size.width<200)continue;
  printf("layer=%d %.0f,%.0f %.0fx%.0f onscreen=%d '%s'\n",[w[(id)kCGWindowLayer] intValue],b.origin.x,b.origin.y,b.size.width,b.size.height,[w[(id)kCGWindowIsOnscreen] boolValue],[w[(id)kCGWindowName] ?: @"" UTF8String]);}
}}
