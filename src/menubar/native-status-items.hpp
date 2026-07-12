#pragma once
#include "native-presentation.hpp"
namespace nativePresentation {
// WindowServer posts connection notification 0x335, without data, when a status item
// registers with or leaves the system status bar; ordinary windows do not post it.
// Measured on this SkyLight UUID with own status-item and window fixtures.
class StatusRegistrations {
 using Callback=void(*)(uint32_t,void *,uint32_t,void *);
 using Register=int(*)(uint32_t,Callback,uint32_t,void *);
 Register remove=nullptr;
 uint32_t connection=0;
 bool watching=false,queued=false;
 __strong void (^changed)(void)=nil;
 // One main-queue turn per burst: a single item posts several notifications.
 static void receive(uint32_t,void *,uint32_t,void *context){
  auto owner=static_cast<StatusRegistrations *>(context);
  dispatch_async(dispatch_get_main_queue(),^{
   if(owner->queued || !owner->changed)return;
   owner->queued=true;
   dispatch_async(dispatch_get_main_queue(),^{owner->queued=false;if(void (^callback)(void)=owner->changed)callback();});
  });
 }
 public:
 bool start(void (^callback)(void)){
  stop();
  void *addSymbol=dlsym(RTLD_DEFAULT,"SLSRegisterConnectionNotifyProc");
  void *removeSymbol=dlsym(RTLD_DEFAULT,"SLSRemoveConnectionNotifyProc");
  void *mainSymbol=dlsym(RTLD_DEFAULT,"SLSMainConnectionID");
  if(!matchingSkyLight(addSymbol) || !matchingSkyLight(removeSymbol) || !matchingSkyLight(mainSymbol))return false;
  auto add=reinterpret_cast<Register>(addSymbol);remove=reinterpret_cast<Register>(removeSymbol);
  connection=reinterpret_cast<uint32_t(*)()>(mainSymbol)();changed=callback;
  if(add(connection,receive,0x335,this)){changed=nil;return false;}
  watching=true;return true;
 }
 void stop(){
  if(watching){remove(connection,receive,0x335,this);watching=false;}
  changed=nil;
 }
 ~StatusRegistrations(){stop();}
};
}
