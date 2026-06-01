#pragma once
#include "registration-protocol.hpp"
#include <CoreGraphics/CoreGraphics.h>
#include <mach-o/loader.h>
#include <dlfcn.h>
#include <cmath>
#include <climits>
namespace dockCompatibility {
// Admit only the SkyLight image whose C ABI was recovered with REA.
inline bool geometryImage(void *symbol){
 Dl_info info{};if(!symbol || !dladdr(symbol,&info))return false;
 auto header=(const mach_header_64 *)info.dli_fbase;
 if(!header || header->magic!=MH_MAGIC_64)return false;
 const uint8_t expected[]={0x99,0x5b,0xcb,0xdd,0x56,0x56,0x3d,0x16,0xbf,0xa1,0x0a,0xb3,0x57,0xc2,0xa1,0x3e};
 const char *cursor=(const char *)(header+1),*end=cursor+header->sizeofcmds;
 for(uint32_t i=0;i<header->ncmds && cursor+sizeof(load_command)<=end;++i){
  auto command=(const load_command *)cursor;
  if(command->cmdsize<sizeof(load_command) || command->cmdsize>size_t(end-cursor))return false;
  if(command->cmd==LC_UUID && command->cmdsize>=sizeof(uuid_command))return !memcmp(((const uuid_command *)command)->uuid,expected,sizeof expected);
  cursor+=command->cmdsize;
 }
 return false;
}
// SLSGetDockRectWithOrientation (0x185d56548): void(cid, CGRect *, int *, int *).
// It copies WindowServer's published geometry, reason and orientation, not Dock
// preferences. Those values will belong to the replacement after role handoff
// and reservation publication; until then they still describe Apple's Dock.
inline bool readDockGeometry(ClientGeometry &out){
 using Read=void(*)(uint32_t,CGRect *,int32_t *,int32_t *);
 using Connection=uint32_t(*)();
 static Read read=[]()->Read{void *p=dlsym(RTLD_DEFAULT,"SLSGetDockRectWithOrientation");return geometryImage(p)?reinterpret_cast<Read>(p):nullptr;}();
 static Connection connection=[]()->Connection{void *p=dlsym(RTLD_DEFAULT,"SLSMainConnectionID");return geometryImage(p)?reinterpret_cast<Connection>(p):nullptr;}();
 if(!read || !connection)return false;
 (void)CGMainDisplayID(); // establish this process's native connection
 uint32_t cid=connection();if(!cid)return false;
 CGRect rect=CGRectNull;int32_t reason=INT32_MIN,orientation=INT32_MIN;
 read(cid,&rect,&reason,&orientation);
 if(CGRectIsNull(rect) || !std::isfinite(rect.origin.x) || !std::isfinite(rect.origin.y) || !std::isfinite(rect.size.width) || !std::isfinite(rect.size.height) || rect.size.width<0 || rect.size.height<0 || reason==INT32_MIN || orientation==INT32_MIN)return false;
 out={};out.ndr=NDR_record;out.x=rect.origin.x;out.y=rect.origin.y;
 out.width=rect.size.width;out.height=rect.size.height;
 out.reason=reason;out.orientation=orientation;
 return true;
}
}
