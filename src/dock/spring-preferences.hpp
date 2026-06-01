#pragma once
#include <CoreFoundation/CoreFoundation.h>

namespace dockCompatibility {
// Dock 0x100008d14 reads the shared global spring-loading preferences, not the
// com.apple.dock domain. Bool getter 6 reads +0x3d3600; float getter 2 reads
// +0x3d3604. The native setters for these entries deliberately do nothing.
struct SpringPreferences {
 SpringPreferences()=default;
 SpringPreferences(const SpringPreferences &)=delete;
 SpringPreferences &operator=(const SpringPreferences &)=delete;
 ~SpringPreferences(){stop();}
 bool enabled=true; // native data initializer at 0x1003d3600
 float delay=0.668f; // initializer function's fallback, literal at 0x100308c20
 bool available=false;
 void update(CFTypeRef enabledValue,CFTypeRef delayValue){
  // An absent/invalid boolean leaves the previous state, just as native refresh.
  if(enabledValue && CFGetTypeID(enabledValue)==CFBooleanGetTypeID())enabled=CFBooleanGetValue((CFBooleanRef)enabledValue);
  delay=0.668f;
  if(delayValue && CFGetTypeID(delayValue)==CFNumberGetTypeID()){
   float value=0;
   (void)CFNumberGetValue((CFNumberRef)delayValue,kCFNumberFloat32Type,&value);
   delay=value+value; // native fadd s8, s0, s0, before comparison as double
   if((double)delay<0.2)delay=0.2f;
  }
 }
 bool refresh(){
  // Native startup and the recovered distributed notification refresh this
  // state. Getters read these fields without preference I/O or polling timers.
  if(!CFPreferencesSynchronize(kCFPreferencesAnyApplication,kCFPreferencesCurrentUser,kCFPreferencesAnyHost)){available=false;return false;}
  auto enabledValue=CFPreferencesCopyValue(CFSTR("com.apple.springing.enabled"),kCFPreferencesAnyApplication,kCFPreferencesCurrentUser,kCFPreferencesAnyHost);
  auto delayValue=CFPreferencesCopyValue(CFSTR("com.apple.springing.delay"),kCFPreferencesAnyApplication,kCFPreferencesCurrentUser,kCFPreferencesAnyHost);
  update(enabledValue,delayValue);
  if(enabledValue)CFRelease(enabledValue);if(delayValue)CFRelease(delayValue);
  available=true;return true;
 }
 bool start(CFStringRef notificationName=CFSTR("com.apple.springing.prefchanged")){
  stop();center=CFNotificationCenterGetDistributedCenter();if(!center)return false;
  notification=CFStringCreateCopy(nullptr,notificationName);
  // Dock 0x1000120e0 registers callback 0x1000703bc -> 0x100008d14,
  // object=NULL and suspension behavior 4 (DeliverImmediately).
  CFNotificationCenterAddObserver(center,this,changed,notification,nullptr,CFNotificationSuspensionBehaviorDeliverImmediately);
  return refresh();
 }
 void stop(){
  if(center && notification)CFNotificationCenterRemoveObserver(center,this,notification,nullptr);
  if(notification)CFRelease(notification);
  notification=nullptr;center=nullptr;available=false;
 }
 private:
 CFNotificationCenterRef center=nullptr;
 CFStringRef notification=nullptr;
 static void changed(CFNotificationCenterRef,void *observer,CFStringRef,const void *,CFDictionaryRef){((SpringPreferences *)observer)->refresh();}
};
}
