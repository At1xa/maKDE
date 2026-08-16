// Presses one AX menu-bar extra of PID by identifier (e.g. com.apple.menuextra.clock).
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
int main(int argc,char **argv){@autoreleasepool{
 if(argc!=3)return 2;
 AXUIElementRef app=AXUIElementCreateApplication(atoi(argv[1]));CFTypeRef bar=nullptr,children=nullptr;
 AXUIElementCopyAttributeValue(app,CFSTR("AXExtrasMenuBar"),&bar);
 if(bar)AXUIElementCopyAttributeValue((AXUIElementRef)bar,kAXChildrenAttribute,&children);
 for(id item in (__bridge NSArray *)children ?: @[]){
  CFTypeRef value=nullptr;AXUIElementCopyAttributeValue((__bridge AXUIElementRef)item,kAXIdentifierAttribute,&value);
  if(value && [(__bridge NSString *)value isEqual:@(argv[2])]){printf("press -> %d\n",AXUIElementPerformAction((__bridge AXUIElementRef)item,kAXPressAction));return 0;}
 }
 puts("not found");return 1;
}}
