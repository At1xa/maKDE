#pragma once
#include "native-presentation.hpp"
namespace nativePresentation {
// SkyLight update_menu_status_on_space (REA 0x185cf9b94) broadcasts 0x515
// when the native menu becomes hidden and 0x516 when it becomes visible.
// Unlike NSCGSSpace's coordinated observer these reach non-owning processes.
// Callback/registration ABI verified in our own transition probe on this UUID.
class MenuVisibility {
 using Callback=void(*)(uint32_t,void *,uint32_t,void *);
 using Register=int(*)(uint32_t,Callback,uint32_t,void *);
 Register remove=nullptr;
 uint32_t connection=0;
 bool watching=false;
 __strong void (^changed)(bool)=nil;
 static void receive(uint32_t type,void *,uint32_t,void *context){
  auto owner=static_cast<MenuVisibility *>(context);
  void (^callback)(bool)=owner->changed;if(!callback)return;
  if(NSThread.isMainThread)callback(type==0x516);
  else dispatch_async(dispatch_get_main_queue(),^{callback(type==0x516);});
 }
 public:
 bool start(void (^callback)(bool)){
  stop();
  void *addSymbol=dlsym(RTLD_DEFAULT,"SLSRegisterConnectionNotifyProc");
  void *removeSymbol=dlsym(RTLD_DEFAULT,"SLSRemoveConnectionNotifyProc");
  void *mainSymbol=dlsym(RTLD_DEFAULT,"SLSMainConnectionID");
  if(!matchingSkyLight(addSymbol) || !matchingSkyLight(removeSymbol) || !matchingSkyLight(mainSymbol))return false;
  auto add=reinterpret_cast<Register>(addSymbol);remove=reinterpret_cast<Register>(removeSymbol);
  connection=reinterpret_cast<uint32_t(*)()>(mainSymbol)();changed=callback;
  int hidden=add(connection,receive,0x515,this),visible=add(connection,receive,0x516,this);
  if(hidden || visible){remove(connection,receive,0x515,this);remove(connection,receive,0x516,this);changed=nil;return false;}
  watching=true;return true;
 }
 void stop(){
  if(watching){remove(connection,receive,0x515,this);remove(connection,receive,0x516,this);watching=false;}
  changed=nil;
 }
 ~MenuVisibility(){stop();}
};
}
