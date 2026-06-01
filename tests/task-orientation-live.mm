// Real-window orientation check for the task applet. A nonactivating window is
// shown briefly; only that window's own backing is captured (no screen content).
// The reference icon is asymmetric in both axes and carries readable "TOP" text;
// frame rows are compared with the source Oxygen artwork, not a previous render.
#import "../src/panel/task-applet.hpp"
#include "../src/panel/task-image.hpp"
#include <ApplicationServices/ApplicationServices.h>
#include <cstdio>
// MAK4TaskButton is private to the applet; this is its declared geometry property.
@interface NSButton (TaskIconRect)
- (NSRect)iconRect;
@end
static unsigned failures;
static void check(bool pass,const char *message){printf("%s: %s\n",pass?"PASS":"FAIL",message);if(!pass)++failures;}
// Physical input arrives through AppKit's event queue, not the bare run loop.
static void pump(double seconds){
 NSDate *until=[NSDate dateWithTimeIntervalSinceNow:seconds];
 while(NSEvent *event=[NSApp nextEventMatchingMask:NSEventMaskAny untilDate:until inMode:NSDefaultRunLoopMode dequeue:YES])[NSApp sendEvent:event];
}
static NSImage *referenceIcon(){
 return [NSImage imageWithSize:NSMakeSize(64,64) flipped:NO drawingHandler:^BOOL(NSRect){
  [NSColor.blueColor setFill];NSRectFill(NSMakeRect(0,0,64,32));
  [NSColor.redColor setFill];NSRectFill(NSMakeRect(0,32,64,32));
  [NSColor.greenColor setFill];NSRectFill(NSMakeRect(0,52,12,12)); // top-left marker
  NSDictionary *a=@{NSFontAttributeName:[NSFont boldSystemFontOfSize:18],NSForegroundColorAttributeName:NSColor.whiteColor};
  [@"TOP" drawAtPoint:NSMakePoint(16,36) withAttributes:a];
  return YES;
 }];
}
struct Pixels{std::vector<uint8_t> data;size_t width=0,height=0;
 const uint8_t *at(size_t x,size_t y)const{return &data[(y*width+x)*4];}};
static Pixels pixels(CGImageRef image){
 Pixels p;p.width=CGImageGetWidth(image);p.height=CGImageGetHeight(image);p.data.resize(p.width*p.height*4);
 auto cs=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
 auto c=CGBitmapContextCreate(p.data.data(),p.width,p.height,8,p.width*4,cs,kCGImageAlphaPremultipliedLast);
 CGContextDrawImage(c,CGRectMake(0,0,p.width,p.height),image); // memory row 0 = image top
 CGContextRelease(c);CGColorSpaceRelease(cs);return p;
}
enum Hue{Red,Green,Blue,Other};
static Hue hue(const uint8_t *p){
 if(p[0]>180 && p[1]<90 && p[2]<90)return Red;
 if(p[1]>150 && p[0]<110 && p[2]<110)return Green;
 if(p[2]>180 && p[0]<90 && p[1]<90)return Blue;
 return Other;
}
// Frame alpha outside the icon, compared with source artwork and with its
// vertical reverse. Orientation is correct only if direct is clearly closer.
static void frameRows(const Pixels &window,size_t x0,const Pixels &source,CGRect icon,double &direct,double &reversed){
 direct=reversed=0;size_t h=source.height,count=0;
 for(size_t y=0;y<h;++y)for(size_t x=0;x<source.width;++x){
  if(CGRectContainsPoint(icon,CGPointMake(x+.5,y+.5)))continue;
  double got=window.at(x0+x,y)[3],want=source.at(x,y)[3],flip=source.at(x,h-1-y)[3];
  direct+=fabs(got-want);reversed+=fabs(got-flip);++count;
 }
 direct/=count;reversed/=count;
}
int main(int argc,char **argv){@autoreleasepool{try{
 // --input adds physical hover/first click; it moves the real cursor briefly.
 bool input=argc==4 && !strcmp(argv[3],"--input");
 if(argc!=3 && !input){fputs("usage: task-orientation-live TASK_ASSETS OUTPUT_DIR [--input]\n",stderr);return 2;}
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
 NSString *assets=[NSString stringWithUTF8String:argv[1]],*output=[NSString stringWithUTF8String:argv[2]];
 NSRunningApplication *original=NSWorkspace.sharedWorkspace.frontmostApplication;
 CGEventRef cursor=CGEventCreate(nullptr);CGPoint savedCursor=CGEventGetLocation(cursor);CFRelease(cursor);
 for(int height:{24,48}){
  MAK4DockItems *model=[MAK4DockItems new];
  MAK4TaskApplet *view=[[MAK4TaskApplet alloc] initWithAssets:assets model:model];
  view.finderIcon=referenceIcon();
  view.items=@[@{@"id":@"focus",@"url":@"file:///System/Library/CoreServices/Finder.app",@"bundleIdentifier":@"com.apple.finder",@"label":@"Focus",@"role":@"application",@"running":@YES,@"active":@YES},
               @{@"id":@"normal",@"url":@"file:///System/Library/CoreServices/Finder.app",@"bundleIdentifier":@"com.apple.finder",@"label":@"Normal",@"role":@"application",@"running":@YES,@"active":@NO}];
  __block NSString *activated=nil;view.activateItem=^(NSString *identity){activated=identity;};
  NSScreen *screen=NSScreen.mainScreen;NSRect visible=screen.visibleFrame;
  double width=view.intrinsicContentSize.width;view.frame=NSMakeRect(0,0,width,height);
  width=[view intrinsicContentSize].width;view.frame=NSMakeRect(0,0,width,height);
  NSRect frame=NSMakeRect(round(NSMidX(visible)-width/2),round(NSMidY(visible)-height/2),width,height);
  NSPanel *window=[[NSPanel alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
  window.releasedWhenClosed=NO;window.opaque=NO;window.backgroundColor=NSColor.clearColor;window.hasShadow=NO;window.level=NSStatusWindowLevel+1;window.ignoresMouseEvents=YES; // the user's cursor cannot hover captures
  // Join the active Space, including an existing fullscreen app's Space.
  window.collectionBehavior=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorFullScreenAuxiliary|NSWindowCollectionBehaviorIgnoresCycle;
  window.contentView=view;[view layoutSubtreeIfNeeded];[window orderFrontRegardless];pump(.3);
  MAK4TaskApplet *applet=view;NSButton *focus=applet.taskButtons[0],*normal=applet.taskButtons[1];
  check(focus.isFlipped && [focus respondsToSelector:@selector(iconRect)],"Task button uses one explicit top-left coordinate convention");
  CGWindowID number=(CGWindowID)window.windowNumber;CGFloat scale=window.backingScaleFactor;
  auto capture=[&](const char *name){
   CGImageRef image=CGWindowListCreateImage(CGRectNull,kCGWindowListOptionIncludingWindow,number,kCGWindowImageBoundsIgnoreFraming|kCGWindowImageBestResolution);
   need(image,"Cannot capture the test window");
   NSString *path=[output stringByAppendingPathComponent:[NSString stringWithFormat:@"orientation-%d-%s.png",height,name]];
   NSBitmapImageRep *rep=[[NSBitmapImageRep alloc] initWithCGImage:image];[[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:path atomically:YES];
   Pixels p=pixels(image);CGImageRelease(image);return p;
  };
  Pixels shot=capture("normal");
  check(shot.width==size_t(lround(width*scale)) && shot.height==size_t(lround(height*scale)),"Window capture contains only the test window at backing scale");
  // Icon: sample in window pixel space (row 0 = top). iconRect is button-local, y down.
  NSRect icon=[focus convertRect:focus.iconRect toView:nil]; // window coords, y up
  auto sample=[&](double fx,double fy){ // fractions within the icon, fy from the top
   size_t x=(size_t)((NSMinX(icon)+fx*NSWidth(icon))*scale),y=(size_t)((height-NSMaxY(icon)+fy*NSHeight(icon))*scale);
   return hue(shot.at(x,y));
  };
  check(sample(.5,.85)==Blue && sample(.95,.4)==Red && sample(.05,.05)==Green && sample(.95,.05)==Red,"Reference icon is upright and unmirrored in the real window");
  // Frame: compare left border columns (outside the icon) with source artwork.
  oxygenTask::Theme theme(argv[1]);
  auto frameCheck=[&](const Pixels &image,NSButton *button,oxygenTask::State state,bool hover,const char *label){
   CGImageRef sourceImage=theme.image(true,state,hover,NSWidth(button.frame),height,scale);need(sourceImage,"Missing source task frame");
   Pixels source=pixels(sourceImage);CGImageRelease(sourceImage);
   size_t x0=(size_t)lround(NSMinX(button.frame)*scale);double direct=0,reversed=0;
   NSRect r=button.iconRect;CGRect icon=CGRectMake(NSMinX(r)*scale,NSMinY(r)*scale,NSWidth(r)*scale,NSHeight(r)*scale); // button is flipped: y down
   frameRows(image,x0,source,icon,direct,reversed);double worst=direct,bestReversed=reversed;
   char message[160];snprintf(message,sizeof message,"%s frame rows match source Oxygen artwork (mean alpha error %.2f, reversed %.2f)",label,worst,bestReversed);
   check(worst<1 && bestReversed>std::max(1.0,10*worst),message);
  };
  frameCheck(shot,focus,oxygenTask::State::Focus,false,"north-focus");
  frameCheck(shot,normal,oxygenTask::State::Normal,false,"north-normal");
  // Physical hover and first click through WindowServer, then cursor restore.
  if(input){
  window.ignoresMouseEvents=NO;
  NSRect screenRect=[window convertRectToScreen:[focus convertRect:focus.bounds toView:nil]];
  double primaryHeight=NSMaxY(NSScreen.screens[0].frame);
  CGPoint point=CGPointMake(NSMidX(screenRect),primaryHeight-NSMidY(screenRect));
  CGEventRef move=CGEventCreateMouseEvent(nullptr,kCGEventMouseMoved,point,kCGMouseButtonLeft);CGEventPost(kCGHIDEventTap,move);CFRelease(move);
  pump(.3);
  Pixels hovered=capture("hover");
  frameCheck(hovered,focus,oxygenTask::State::Focus,true,"north-hover");
  check(memcmp(hovered.data.data(),shot.data.data(),shot.data.size())!=0,"Physical hover changes the task frame");
  CGEventRef down=CGEventCreateMouseEvent(nullptr,kCGEventLeftMouseDown,point,kCGMouseButtonLeft),up=CGEventCreateMouseEvent(nullptr,kCGEventLeftMouseUp,point,kCGMouseButtonLeft);
  CGEventSetFlags(down,0);CGEventSetFlags(up,0);CGEventPost(kCGHIDEventTap,down);CGEventPost(kCGHIDEventTap,up);CFRelease(down);CFRelease(up);
  for(int i=0;i<40 && !activated;++i)pump(.05);
  check([activated isEqual:@"focus"],"Physical first click activates the task in a nonactivating window");
  CGEventRef restore=CGEventCreateMouseEvent(nullptr,kCGEventMouseMoved,savedCursor,kCGMouseButtonLeft);CGEventPost(kCGHIDEventTap,restore);CFRelease(restore);
  }
  activated=nil;check([normal accessibilityPerformPress] && [activated isEqual:@"normal"],"AX press activates the expected task after the coordinate change");
  pump(.2);
  [window orderOut:nil];[window close];
 }
 pump(.2);NSRunningApplication *final=NSWorkspace.sharedWorkspace.frontmostApplication;
 char focusMessage[200];snprintf(focusMessage,sizeof focusMessage,"Foreground application is unchanged (%s -> %s)",original.localizedName.UTF8String,final.localizedName.UTF8String);
 check(final.processIdentifier==original.processIdentifier,focusMessage);
 puts(failures?"Task orientation: FAILED":"Task orientation: passed");return failures?1:0;
}catch(const std::exception &error){fprintf(stderr,"%s\n",error.what());return 1;}}}
