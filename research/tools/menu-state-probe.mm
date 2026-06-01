// Read-only AppKit presentation query; method ABIs from saved REA/AppKit exports.
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "../../src/menubar/native-presentation.hpp"
int main(int argc,char **argv){@autoreleasepool{
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
 NSRunningApplication *original=NSWorkspace.sharedWorkspace.frontmostApplication;
 if(argc==2){
  NSRunningApplication *target=[NSRunningApplication runningApplicationsWithBundleIdentifier:@(argv[1])].firstObject;
  if(!target)return 2;
  [target activateWithOptions:0];[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:1]];
 }
 Class c=objc_getClass("NSMenuBarPresentationInstance");
 for(const char *name:{"_isFrontMenuBarVisible","_getReveal:fullScreenRevealPtr:"}){
  SEL s=sel_registerName(name);Method m=c?class_getClassMethod(c,s):nullptr;
  printf("%s encoding=%s",name,m?method_getTypeEncoding(m):"missing");
  if(m && !strcmp(method_getTypeEncoding(m),"B16@0:8"))printf(" value=%d",((BOOL(*)(id,SEL))objc_msgSend)(c,s));
  if(m && !strcmp(method_getTypeEncoding(m),"v32@0:8^d16^d24")){
   double user=-1,full=-1;((void(*)(id,SEL,double *,double *))objc_msgSend)(c,s,&user,&full);printf(" user=%g full=%g",user,full);
  }
  puts("");
 }
 printf("front=%s screens=%lu\n",NSWorkspace.sharedWorkspace.frontmostApplication.bundleIdentifier.UTF8String,(unsigned long)NSScreen.screens.count);
 Class utils=objc_getClass("NSMenuUtils");SEL active=sel_registerName("activeSpaceOnDisplay:");Method method=utils?class_getClassMethod(utils,active):nullptr;
 printf("activeSpaceOnDisplay: encoding=%s\n",method?method_getTypeEncoding(method):"missing");
 printf("nativeSpace=%llu visible=%d\n",(unsigned long long)nativePresentation::space(),nativePresentation::visible());
 SEL activeBar=sel_registerName("activeOrUserMenuBar");Method barMethod=class_getClassMethod(c,activeBar);
 if(barMethod && !strcmp(method_getTypeEncoding(barMethod),"@16@0:8")){
  id bar=((id(*)(id,SEL))objc_msgSend)(c,activeBar);
  Ivar field=bar?class_getInstanceVariable(object_getClass(bar),"_currentSpaceID"):nullptr;
  if(field && !strcmp(ivar_getTypeEncoding(field),"Q")){
   uint64_t space=0;memcpy(&space,(const char *)(__bridge void *)bar+ivar_getOffset(field),sizeof space);
   printf("nativeMenuBarSpace=%llu\n",(unsigned long long)space);
  }
 }
 Class full=objc_getClass("_NSFullScreenSpace");SEL visible=sel_registerName("visibleFullScreenSpaceOnScreen:");
 Method vm=full?class_getClassMethod(full,visible):nullptr;
 if(vm && !strcmp(method_getTypeEncoding(vm),"@24@0:8@16")){
  id instance=((id(*)(id,SEL,id))objc_msgSend)(full,visible,NSScreen.mainScreen);
  for(const char *name:{"tileSpaceID","parentSpaceID"}){
   SEL getter=sel_registerName(name);Method gm=instance?class_getInstanceMethod(object_getClass(instance),getter):nullptr;
   if(gm && !strcmp(method_getTypeEncoding(gm),"Q16@0:8"))printf("visibleFullScreen.%s=%llu\n",name,(unsigned long long)((uint64_t(*)(id,SEL))objc_msgSend)(instance,getter));
  }
 }
 NSArray *windows=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionAll,kCGNullWindowID));
 for(NSDictionary *w in windows)if([w[(id)kCGWindowName] isEqual:@"Menubar"])
  printf("native bounds=%s onscreen=%d\n",[w[(id)kCGWindowBounds] description].UTF8String,[w[(id)kCGWindowIsOnscreen] boolValue]);
 if(argc==2)[original activateWithOptions:0];
}}
