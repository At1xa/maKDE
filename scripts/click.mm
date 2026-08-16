// Physical click by global coordinates, or by the current server bounds of an owned window.
#import <AppKit/AppKit.h>
#include <initializer_list>
static bool windowPoint(pid_t owner,CGWindowID number,double fx,double fy,CGPoint &point){
 NSArray *windows=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly,kCGNullWindowID));
 for(NSDictionary *window in windows){
  if([window[(id)kCGWindowNumber] unsignedIntValue]!=number || [window[(id)kCGWindowOwnerPID] intValue]!=owner)continue;
  CGRect bounds{};if(!CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)window[(id)kCGWindowBounds],&bounds))return false;
  point=CGPointMake(bounds.origin.x+bounds.size.width*fx,bounds.origin.y+bounds.size.height*fy);return true;
 }
 return false;
}
static void move(CGPoint point){CGEventRef e=CGEventCreateMouseEvent(nullptr,kCGEventMouseMoved,point,kCGMouseButtonLeft);CGEventPost(kCGHIDEventTap,e);CFRelease(e);}
int main(int argc,char **argv){@autoreleasepool{
 if(argc==4 && !strcmp(argv[1],"--move")){
  if(!CGPreflightPostEventAccess())return 3;
  move(CGPointMake(atof(argv[2]),atof(argv[3])));usleep(700000);
  CGEventRef current=CGEventCreate(nullptr);CGPoint actual=CGEventGetLocation(current);CFRelease(current);
  printf("Cursor at %.1f %.1f\n",actual.x,actual.y);return 0;
 }
 bool owned=argc>=4 && !strcmp(argv[1],"--window");
 if((!owned && argc!=3) || (owned && argc!=4 && argc!=6))return 2;
 if(!CGPreflightPostEventAccess()){fputs("Physical event posting is unavailable for this process\n",stderr);return 3;}
 CGEventRef c=CGEventCreate(nullptr);CGPoint saved=CGEventGetLocation(c);CFRelease(c);
 CGPoint point{};pid_t owner=owned?atoi(argv[2]):0;CGWindowID number=owned?strtoul(argv[3],nullptr,10):0;
 double fx=argc==6?atof(argv[4]):.5,fy=argc==6?atof(argv[5]):.5;
 if(owned){
  if(owner<=0 || !number || fx<=0 || fx>=1 || fy<=0 || fy>=1 || !windowPoint(owner,number,fx,fy,point)){fputs("Target window is not visible and owned by the requested process\n",stderr);return 2;}
 }else point=CGPointMake(atof(argv[1]),atof(argv[2]));
 move(point);usleep(150000);
 if(owned && !windowPoint(owner,number,fx,fy,point)){move(saved);return 2;}
 for(CGEventType type:{kCGEventLeftMouseDown,kCGEventLeftMouseUp}){CGEventRef e=CGEventCreateMouseEvent(nullptr,type,point,kCGMouseButtonLeft);CGEventPost(kCGHIDEventTap,e);CFRelease(e);usleep(30000);}
 usleep(350000);move(saved);
 if(owned)printf("Clicked window %u at server point %.1f %.1f\n",number,point.x,point.y);
}}
