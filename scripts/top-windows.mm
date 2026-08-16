// Read-only: lists on-screen windows at menu/status levels touching the top edge
// (owner, name, layer, bounds, number). No capture, no injection, no input.
#import <AppKit/AppKit.h>
int main(int argc,char **argv){@autoreleasepool{
 // --all: include windows that are off screen (other Spaces, hidden fullscreen bars).
 bool all=argc==2 && !strcmp(argv[1],"--all");
 NSArray *list=CFBridgingRelease(CGWindowListCopyWindowInfo(all?kCGWindowListOptionAll:kCGWindowListOptionOnScreenOnly,kCGNullWindowID));
 for(NSDictionary *w in list){
  CGRect b;CGRectMakeWithDictionaryRepresentation((CFDictionaryRef)w[(id)kCGWindowBounds],&b);int layer=[w[(id)kCGWindowLayer] intValue];
  if(b.origin.y<60 && b.origin.y>-60 && b.size.height<=60 && layer>=20)
   printf("%d %s pid=%d '%s' x=%.0f y=%.0f w=%.0f h=%.0f alpha=%.2f #%d\n",layer,[w[(id)kCGWindowOwnerName] UTF8String],[w[(id)kCGWindowOwnerPID] intValue],[w[(id)kCGWindowName] ?: @"" UTF8String],b.origin.x,b.origin.y,b.size.width,b.size.height,[w[(id)kCGWindowAlpha] doubleValue],[w[(id)kCGWindowNumber] intValue]);
 }
}}
