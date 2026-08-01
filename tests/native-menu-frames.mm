// Real WindowServer subscription/cleanup, using only an offscreen own window.
#include "../src/menubar/native-menu-frames.hpp"
#include <cstdio>
@interface FrameEventFixture : NSPanel
@end
@implementation FrameEventFixture
- (NSRect)constrainFrameRect:(NSRect)rect toScreen:(NSScreen *)screen{(void)screen;return rect;}
@end
static void pump(double seconds){
 NSDate *until=[NSDate dateWithTimeIntervalSinceNow:seconds];
 while(until.timeIntervalSinceNow>0){
  NSEvent *event=[NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate dateWithTimeIntervalSinceNow:.01] inMode:NSDefaultRunLoopMode dequeue:YES];
  if(event)[NSApp sendEvent:event];[NSApp updateWindows];
 }
}
int main(){@autoreleasepool{
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];[NSApp finishLaunching];
 FrameEventFixture *window=[[FrameEventFixture alloc] initWithContentRect:NSMakeRect(-2000,-2000,1,1) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
 window.releasedWhenClosed=NO;window.title=@"Menubar";window.level=24;
 [window orderFrontRegardless];pump(.1);
 uint32_t identifier=window.windowNumber;
 FrameEventFixture *additional=nil;
 NSMutableSet *announced=[NSMutableSet new];
 nativePresentation::MenuFrames frames;__block unsigned moves=0,createdMoves=0;
 __block uint32_t createdID=0;
 bool pass=false;
 @try{
  if(!frames.start(^(uint32_t type,uint32_t window){if(type==0x32b)[announced addObject:@(window)];if(type==0x326 && window==identifier)++moves;if(type==0x326 && window==createdID)++createdMoves;}))return 2;
  [window setFrameOrigin:NSMakePoint(-2010,-2000)];pump(.2);
  bool moved=moves>0,hidden=!frames.visibleWindow(identifier);
  additional=[[FrameEventFixture alloc] initWithContentRect:NSMakeRect(-2100,-2000,1,1) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
  additional.releasedWhenClosed=NO;additional.title=@"Menubar";additional.level=24;
  createdID=additional.windowNumber;[additional orderFrontRegardless];pump(.1);
  frames.refresh();
  [additional setFrameOrigin:NSMakePoint(-2110,-2000)];pump(.2);
  bool discovered=createdMoves>0 && !frames.visibleWindow(createdID) && [announced containsObject:@(createdID)];
  [additional close];additional=nil;frames.refresh();
  frames.stop();pump(.1);unsigned stopped=moves;
  [window setFrameOrigin:NSMakePoint(-2020,-2000)];pump(.2);
  bool removed=moves==stopped;
  bool restarted=frames.start(^(uint32_t type,uint32_t window){if(type==0x326 && window==identifier)++moves;});
  [window setFrameOrigin:NSMakePoint(-2030,-2000)];pump(.2);
  pass=moved && hidden && discovered && removed && restarted && moves>stopped;
  printf("%s: native movement, new-window discovery, offscreen filtering, unregister and restart\n",pass?"PASS":"FAIL");
 }@finally{frames.stop();if(additional)[additional close];[window close];}
 return pass?0:1;
}}
