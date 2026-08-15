// Presses the first AX element of PID whose label/title/description equals TEXT
// (searching windows), for live tests of our own panel. Prints what it pressed.
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#include <initializer_list>
static id attr(AXUIElementRef e,CFStringRef n){CFTypeRef v=nullptr;AXUIElementCopyAttributeValue(e,n,&v);return CFBridgingRelease(v);}
static AXUIElementRef find(AXUIElementRef e,NSString *text,int depth){
 for(CFStringRef n:{kAXTitleAttribute,kAXDescriptionAttribute,CFSTR("AXLabel")})if([attr(e,n) isEqual:text])return e;
 if(depth>8)return nullptr;
 for(id child in attr(e,kAXChildrenAttribute) ?: @[])if(AXUIElementRef f=find((__bridge AXUIElementRef)child,text,depth+1))return f;
 return nullptr;
}
int main(int argc,char **argv){@autoreleasepool{
 if(argc!=3)return 2;
 AXUIElementRef app=AXUIElementCreateApplication(atoi(argv[1]));
 for(id window in attr(app,kAXWindowsAttribute) ?: @[])if(AXUIElementRef f=find((__bridge AXUIElementRef)window,@(argv[2]),0)){
  CFArrayRef actions=nullptr;AXUIElementCopyActionNames(f,&actions);
  printf("found role=%s actions=%s\n",[[attr(f,kAXRoleAttribute) description] UTF8String],[[(__bridge NSArray *)actions description] UTF8String]);
  if(actions)CFRelease(actions);
  printf("press %s -> %d\n",argv[2],AXUIElementPerformAction(f,kAXPressAction));return 0;}
 puts("not found");return 1;
}}
