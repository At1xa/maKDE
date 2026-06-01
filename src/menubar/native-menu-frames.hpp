#pragma once
#include "native-presentation.hpp"
#include <set>
#include <vector>
#include <initializer_list>
namespace nativePresentation {
// REA: SLSRequestNotificationsForWindows 0x185cc2830 takes a connection,
// uint32 window-id array and count. CGXPostWindowNotification 0x185e191a4
// sends a four-byte window id. Live native Menubar movement reports 0x326;
// 0x32b announces new windows, and 0x32f orders a watched window.
// Own connection only; no timer, event tap, or injection into the foreground app.
class MenuFrames {
 using Callback=void(*)(uint32_t,void *,uint32_t,void *);
 using Register=int(*)(uint32_t,Callback,uint32_t,void *);
 using Request=int(*)(uint32_t,const uint32_t *,uint32_t);
 Register remove=nullptr;
 Request request=nullptr;
 uint32_t connection=0;
 bool watching=false,requested=false;
 std::set<uint32_t> windows;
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
  for(uint32_t type:{0x326u,0x32bu,0x32fu})if(add(connection,receive,type,this)){stop();return false;}
  refresh();return true;
 }
 void refresh(){
  if(!watching)return;
  std::set<uint32_t> next;
  NSArray *all=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionAll,kCGNullWindowID));
  for(NSDictionary *entry in all)if([entry[(id)kCGWindowName] isEqual:@"Menubar"] && [entry[(id)kCGWindowLayer] intValue]==24)
   next.insert([entry[(id)kCGWindowNumber] unsignedIntValue]);
  if(next==windows)return;
  std::vector<uint32_t> ids(next.begin(),next.end());
  if(!request(connection,ids.data(),(uint32_t)ids.size())){windows=std::move(next);requested=true;}
 }
 NSDictionary *visibleWindow(uint32_t window)const{
  if(!windows.count(window))return nil;
  NSArray *list=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionIncludingWindow,window));
  for(NSDictionary *entry in list)if([entry[(id)kCGWindowNumber] unsignedIntValue]==window && [entry[(id)kCGWindowIsOnscreen] boolValue])return entry;
  return nil;
 }
 void stop(){
  changed=nil;
  if(watching){for(uint32_t type:{0x326u,0x32bu,0x32fu})remove(connection,receive,type,this);if(requested)request(connection,nullptr,0);watching=false;requested=false;}
  windows.clear();
 }
 ~MenuFrames(){stop();}
};
}
