#pragma once
#include "native-presentation.hpp"
#include "menu-window-set.h"
#include <initializer_list>
namespace nativePresentation {
// REA: SLSRequestNotificationsForWindows 0x185cc2830 takes a connection,
// uint32 window-id array and count. CGXPostWindowNotification 0x185e191a4
// sends a four-byte window id. Live native Menubar movement reports 0x326;
// 0x32b announces new windows, and 0x32f orders a watched window.
// A watched window leaving the screen reports 0x330, and 0x324 when destroyed
// (scripts/window-notice-probe.m). The same connection also watches the
// windows the host's panel coverage found touching a panel.
// Own connection only; no timer, event tap, or injection into the foreground app.
class MenuFrames {
 using Callback=void(*)(uint32_t,void *,uint32_t,void *);
 using Register=int(*)(uint32_t,Callback,uint32_t,void *);
 using Request=int(*)(uint32_t,const uint32_t *,uint32_t);
 Register remove=nullptr;
 Request request=nullptr;
 uint32_t connection=0;
 bool watching=false;
 mak4_menu_window_set windows{};
 __strong void (^changed)(uint32_t,uint32_t)=nil;
 static void receive(uint32_t type,void *bytes,uint32_t size,void *context){
  if(!bytes || size!=sizeof(uint32_t))return;
  uint32_t window;memcpy(&window,bytes,sizeof window);
  auto owner=static_cast<MenuFrames *>(context);
  void (^callback)(uint32_t,uint32_t)=owner->changed;if(!callback)return;
  if(NSThread.isMainThread)callback(type,window);
  else dispatch_async(dispatch_get_main_queue(),^{callback(type,window);});
 }
 public:
 MenuFrames()=default;
 MenuFrames(const MenuFrames&)=delete;
 MenuFrames&operator=(const MenuFrames&)=delete;
 bool start(void (^callback)(uint32_t,uint32_t)){
  stop();
  void *addSymbol=dlsym(RTLD_DEFAULT,"SLSRegisterConnectionNotifyProc");
  void *removeSymbol=dlsym(RTLD_DEFAULT,"SLSRemoveConnectionNotifyProc");
  void *requestSymbol=dlsym(RTLD_DEFAULT,"SLSRequestNotificationsForWindows");
  void *mainSymbol=dlsym(RTLD_DEFAULT,"SLSMainConnectionID");
  if(!matchingSkyLight(addSymbol) || !matchingSkyLight(removeSymbol) || !matchingSkyLight(requestSymbol) || !matchingSkyLight(mainSymbol))return false;
  auto add=reinterpret_cast<Register>(addSymbol);remove=reinterpret_cast<Register>(removeSymbol);request=reinterpret_cast<Request>(requestSymbol);
  connection=reinterpret_cast<uint32_t(*)()>(mainSymbol)();changed=callback;
  watching=true;
  for(uint32_t type:{0x324u,0x326u,0x32bu,0x32fu,0x330u})if(add(connection,receive,type,this)){stop();return false;}
  refresh();return true;
 }
 void refresh(){
  if(!watching)return;
  NSArray *all=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionAll,kCGNullWindowID));
  mak4_menu_windows_refresh(&windows,(__bridge CFArrayRef)all,connection,request);
 }
 // Replaces the coverage windows; the native Menubar windows stay watched.
 void watchCoverage(const uint32_t *ids,size_t count){
  if(watching)mak4_menu_windows_extra(&windows,ids,count,connection,request);
 }
 bool coverageWindow(uint32_t window)const{return mak4_menu_windows_extra_contains(&windows,window);}
 NSDictionary *visibleWindow(uint32_t window)const{
  if(!mak4_menu_windows_contains(&windows,window))return nil;
  NSArray *list=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionIncludingWindow,window));
  return (__bridge NSDictionary *)mak4_menu_window_visible((__bridge CFArrayRef)list,window);
 }
 void stop(){
  changed=nil;
  if(watching){for(uint32_t type:{0x324u,0x326u,0x32bu,0x32fu,0x330u})remove(connection,receive,type,this);watching=false;}
  mak4_menu_windows_stop(&windows,connection,request);
 }
 ~MenuFrames(){stop();}
};
}
