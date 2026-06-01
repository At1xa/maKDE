// Mission Control transition probe: two transparent strips (default vs Stationary)
// plus the native Menubar/status windows, sampled from WindowServer every 50 ms.
// Opens Mission Control once and closes it again. No capture, no input events.
#import <AppKit/AppKit.h>
static void pump(double s){[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:s]];}
int main(){@autoreleasepool{
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
 NSRect s=NSScreen.screens[0].frame;NSMutableArray *panels=[NSMutableArray new];
 NSWindowCollectionBehavior behaviors[2]={NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorIgnoresCycle,
  NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorStationary|NSWindowCollectionBehaviorIgnoresCycle};
 for(int i=0;i<2;i++){
  NSPanel *p=[[NSPanel alloc] initWithContentRect:NSMakeRect(400+i*120,NSMaxY(s)-24,100,24) styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
  p.opaque=NO;p.backgroundColor=[NSColor colorWithWhite:0 alpha:0.01];p.hasShadow=NO;p.level=NSStatusWindowLevel;p.collectionBehavior=behaviors[i];p.title=i?@"stationary":@"default";
  [p orderFrontRegardless];[panels addObject:p];
 }
 pump(.3);
 auto sample=[&](double t){
  NSArray *list=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly,kCGNullWindowID));
  printf("t=%.2f",t);
  for(NSDictionary *w in list){
   NSString *name=w[(id)kCGWindowName] ?: @"";int pid=[w[(id)kCGWindowOwnerPID] intValue];
   bool mine=pid==getpid(),menubar=[name isEqual:@"Menubar"],clock=[name isEqual:@"Clock"];
   if(!mine && !menubar && !clock)continue;
   CGRect b;CGRectMakeWithDictionaryRepresentation((CFDictionaryRef)w[(id)kCGWindowBounds],&b);
   printf(" | %s a=%.2f %.0f,%.0f %.0fx%.0f",mine?([w[(id)kCGWindowNumber] integerValue]==[panels[0] windowNumber]?"default":"stationary"):name.UTF8String,[w[(id)kCGWindowAlpha] doubleValue],b.origin.x,b.origin.y,b.size.width,b.size.height);
  }
  printf("\n");
 };
 sample(0);
 [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:@"/System/Applications/Mission Control.app"]];
 for(int i=1;i<=30;i++){pump(.05);sample(i*.05);}
 [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:@"/System/Applications/Mission Control.app"]];
 for(int i=31;i<=50;i++){pump(.05);sample(i*.05);}
 for(NSPanel *p in panels)[p close];
}}
