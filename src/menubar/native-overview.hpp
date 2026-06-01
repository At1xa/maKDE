#pragma once
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#include <initializer_list>

namespace nativePresentation {
// Dock's native AXExpose notifications, observed in the live mc-probe logs.
// One event source for the whole replacement, without desktop/window polling.
class Overview {
 AXObserverRef observer=nullptr;
 AXUIElementRef application=nullptr;
 pid_t pid=0;
 bool showing=false;
 __strong void (^changed)(bool)=nil;
 void update(bool active){if(active==showing)return;showing=active;if(changed)changed(active);}
 static void receive(AXObserverRef,AXUIElementRef,CFStringRef name,void *context){
  auto owner=static_cast<Overview *>(context);
  owner->update(!CFEqual(name,CFSTR("AXExposeExit")));
 }
 public:
 bool active()const{return showing;}
 void start(void (^callback)(bool)){
  changed=callback;refresh();
 }
 void refresh(){
  pid_t current=[NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.dock"].firstObject.processIdentifier;
  if(observer && current==pid)return;
  stopSource();update(false);pid=current;if(!pid)return;
  if(AXObserverCreate(pid,receive,&observer)!=kAXErrorSuccess)return;
  application=AXUIElementCreateApplication(pid);AXUIElementSetMessagingTimeout(application,.2);
  for(CFStringRef name:{CFSTR("AXExposeShowAllWindows"),CFSTR("AXExposeShowFrontWindows"),CFSTR("AXExposeShowDesktop"),CFSTR("AXExposeExit")})
   AXObserverAddNotification(observer,application,name,this);
  CFRunLoopAddSource(CFRunLoopGetMain(),AXObserverGetRunLoopSource(observer),kCFRunLoopCommonModes);
  // Also seed when enabled while the overview is already open.
  CFTypeRef children=nullptr;
  if(AXUIElementCopyAttributeValue(application,kAXChildrenAttribute,&children)==kAXErrorSuccess && children && CFGetTypeID(children)==CFArrayGetTypeID()){
   for(id object in (__bridge NSArray *)children){
    CFTypeRef subrole=nullptr;
    AXUIElementCopyAttributeValue((__bridge AXUIElementRef)object,kAXSubroleAttribute,&subrole);
    if(subrole){if(CFEqual(subrole,CFSTR("AXMissionControlGroup")) || CFEqual(subrole,CFSTR("AXExposeWindowGroup")))update(true);CFRelease(subrole);}
   }
  }
  if(children)CFRelease(children);
 }
 void stopSource(){
  if(observer){CFRunLoopRemoveSource(CFRunLoopGetMain(),AXObserverGetRunLoopSource(observer),kCFRunLoopCommonModes);CFRelease(observer);observer=nullptr;}
  if(application){CFRelease(application);application=nullptr;}pid=0;
 }
 void stop(){stopSource();changed=nil;showing=false;}
 ~Overview(){stop();}
};
}
