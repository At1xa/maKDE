// Read-only: lists a process's AX menu-bar extras (status items): role, title,
// description, identifier, position, size. No actions are performed.
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#include <initializer_list>
static id attr(AXUIElementRef e,CFStringRef n){CFTypeRef v=nullptr;AXUIElementCopyAttributeValue(e,n,&v);return CFBridgingRelease(v);}
int main(int argc,char **argv){@autoreleasepool{
 if(argc!=2)return 2;
 AXUIElementRef app=AXUIElementCreateApplication(atoi(argv[1]));
 for(CFStringRef bar:{CFSTR("AXExtrasMenuBar"),kAXMenuBarAttribute}){
  id root=attr(app,bar);if(!root)continue;
  for(id child in attr((__bridge AXUIElementRef)root,kAXChildrenAttribute) ?: @[]){
   AXUIElementRef e=(__bridge AXUIElementRef)child;
   printf("%s role=%s title=%s desc=%s id=%s pos=%s size=%s\n",[(__bridge NSString *)bar UTF8String],[[attr(e,kAXRoleAttribute) description] UTF8String],[[attr(e,kAXTitleAttribute) description] UTF8String],[[attr(e,kAXDescriptionAttribute) description] UTF8String],[[attr(e,kAXIdentifierAttribute) description] UTF8String],[[attr(e,kAXPositionAttribute) description] UTF8String],[[attr(e,kAXSizeAttribute) description] UTF8String]);
  }
 }
 CFRelease(app);
}}
