// Opens Mission Control once and samples WindowServer alpha/bounds of the panel
// host and Global Menu windows (by owner pid list), then closes it.
#import <AppKit/AppKit.h>
#include <set>
int main(int argc,char **argv){@autoreleasepool{
 std::set<int> pids;for(int i=1;i<argc;i++)pids.insert(atoi(argv[i]));
 auto sample=[&](double t){
  NSArray *list=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly,kCGNullWindowID));
  printf("t=%.2f",t);
  for(NSDictionary *w in list){if(!pids.count([w[(id)kCGWindowOwnerPID] intValue]))continue;CGRect b;CGRectMakeWithDictionaryRepresentation((CFDictionaryRef)w[(id)kCGWindowBounds],&b);
   printf(" | %s L%d a=%.2f %.0f,%.0f %.0fx%.0f",[w[(id)kCGWindowOwnerName] UTF8String],[w[(id)kCGWindowLayer] intValue],[w[(id)kCGWindowAlpha] doubleValue],b.origin.x,b.origin.y,b.size.width,b.size.height);}
  printf("\n");fflush(stdout);
 };
 auto pump=[](double s){[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:s]];};
 sample(0);
 [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:@"/System/Applications/Mission Control.app"]];
 for(int i=1;i<=12;i++){pump(.1);sample(i*.1);}
 [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:@"/System/Applications/Mission Control.app"]];
 for(int i=13;i<=24;i++){pump(.1);sample(i*.1);}
}}
