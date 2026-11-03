#pragma once
// SkyLight admission for code that runs inside WindowServer: the admitted image
// (UUID 995bcbdd-5656-3d16-bfa1-0ab357c2a13e), its slide, and recovered
// routines checked by their first four instructions before use.
//
// WindowServer's menu-bar height (WS::Displays::Display+0xd8, written only by
// evaluate_sarlacc_paths 0x185e9632c) stays Apple's. The panel draws its own
// menu bar, and AppKit caches a published height in every app's
// NSMenuBarPresentationInstance, where a changed one outlived its restore.
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <ptrauth.h>
#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace skylight {
struct Routine {uint64_t address;uint32_t words[4];};
constexpr uint64_t anchor=0x185eac5bc; // SLSGetDisplayMenubarHeight, exported

constexpr uint8_t image[16]={0x99,0x5b,0xcb,0xdd,0x56,0x56,0x3d,0x16,0xbf,0xa1,0x0a,0xb3,0x57,0xc2,0xa1,0x3e};
// Whether the image holding symbol has the expected LC_UUID.
inline bool admittedImage(const void *symbol,const uint8_t (&expected)[16]=image){
 Dl_info info{};if(!symbol||!dladdr(symbol,&info))return false;
 auto header=static_cast<const mach_header_64 *>(info.dli_fbase);if(!header||header->magic!=MH_MAGIC_64)return false;
 auto cursor=reinterpret_cast<const char *>(header+1),end=cursor+header->sizeofcmds;
 for(uint32_t i=0;i<header->ncmds&&cursor+sizeof(load_command)<=end;++i){
  auto command=reinterpret_cast<const load_command *>(cursor);
  if(command->cmdsize<sizeof(load_command)||command->cmdsize>size_t(end-cursor))return false;
  if(command->cmd==LC_UUID&&command->cmdsize>=sizeof(uuid_command))return !memcmp(reinterpret_cast<const uuid_command *>(command)->uuid,expected,sizeof expected);
  cursor+=command->cmdsize;
 }
 return false;
}
inline intptr_t slide(){
 static intptr_t value=[]()->intptr_t{
  void *symbol=dlsym(RTLD_DEFAULT,"SLSGetDisplayMenubarHeight");
  if(!symbol||!admittedImage(symbol))return 0;
  return intptr_t(ptrauth_strip(symbol,ptrauth_key_function_pointer))-intptr_t(anchor);
 }();
 return value;
}
inline void *resolve(const Routine &routine){
 auto s=slide();if(!s)throw std::runtime_error("SkyLight is not the reverse-engineered build; left to WindowServer");
 auto code=reinterpret_cast<const uint32_t *>(routine.address+s);
 if(memcmp(code,routine.words,sizeof routine.words))throw std::runtime_error("SkyLight routine does not match its recovered instructions");
 return ptrauth_sign_unauthenticated((void *)code,ptrauth_key_function_pointer,0);
}
}
