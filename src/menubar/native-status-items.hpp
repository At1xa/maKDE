#pragma once
#include "native-presentation.hpp"
#include "../panel/status-notice.h"
namespace nativePresentation {
// WindowServer posts connection notification 0x335, without data, when a status item
// registers with or leaves the system status bar; ordinary windows do not post it.
// Measured on this SkyLight UUID with own status-item and window fixtures.
class StatusRegistrations {
 using Callback=void(*)(uint32_t,void *,uint32_t,void *);
 using Register=int(*)(uint32_t,Callback,uint32_t,void *);
 Register remove=nullptr;
 uint32_t connection=0;
 struct mak4_status_notice *notice=nullptr;
 public:
 bool start(void (^callback)(void)){
  stop();
  void *addSymbol=dlsym(RTLD_DEFAULT,"SLSRegisterConnectionNotifyProc");
  void *removeSymbol=dlsym(RTLD_DEFAULT,"SLSRemoveConnectionNotifyProc");
  void *mainSymbol=dlsym(RTLD_DEFAULT,"SLSMainConnectionID");
  if(!matchingSkyLight(addSymbol) || !matchingSkyLight(removeSymbol) || !matchingSkyLight(mainSymbol))return false;
  auto add=reinterpret_cast<Register>(addSymbol);remove=reinterpret_cast<Register>(removeSymbol);
  connection=reinterpret_cast<uint32_t(*)()>(mainSymbol)();
  notice=mak4_status_notice_create(callback);if(!notice)return false;
  if(add(connection,mak4_status_notice_receive,0x335,notice)){mak4_status_notice_stop(notice);notice=nullptr;return false;}
  return true;
 }
 void stop(){
  if(notice){remove(connection,mak4_status_notice_receive,0x335,notice);mak4_status_notice_stop(notice);notice=nullptr;}
 }
 ~StatusRegistrations(){stop();}
};
}
