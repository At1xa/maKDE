#import <AppKit/AppKit.h>
#include "../src/menubar/server-outputs.hpp"
#include <cstdio>
#include <vector>

// Own-process check of serverOutputs::write: the gate page is remapped, code on it
// still executes (rebuild_one_menu_bar's +0xb3 early return), and restoring gives
// back the original page bytes. Rebuilding Spaces needs WindowServer's session and
// is not exercised here.
int main(){@autoreleasepool{
 try{
  serverOutputs::site();skylight::resolve(serverOutputs::rebuildPassing);skylight::resolve(serverOutputs::forEachMenuSpace);
  const skylight::Routine rebuildOne{0x185cf6a30,{0xd503237f,0x6db63bef,0x6d0133ed,0x6d022beb}};
  auto rebuild=(void (*)(void *,void *,bool,int))skylight::resolve(rebuildOne);
  auto page=uintptr_t(serverOutputs::site())&~uintptr_t(vm_page_size-1);
  if((uintptr_t(ptrauth_strip((void *)rebuild,ptrauth_key_function_pointer))&~uintptr_t(vm_page_size-1))!=page){puts("FAIL: rebuild entry is not on the gate page");return 2;}
  std::vector<uint8_t> original(vm_page_size);memcpy(original.data(),(void *)page,vm_page_size);
  auto guarded=[&]{
   alignas(16) unsigned char space[0x200]{};space[0xb3]=1;uintptr_t marker=0x1234;memcpy(space+0x60,&marker,sizeof marker);
   rebuild(space,nullptr,false,0);uintptr_t after=0;memcpy(&after,space+0x60,sizeof after);return after==marker;
  };
  serverOutputs::write(serverOutputs::retired);
  if(!serverOutputs::gated()){puts("FAIL: gate not applied");return 1;}
  if(!guarded()){puts("FAIL: gated page changed a guarded Space");return 1;}
  puts("PASS: gated SkyLight page executes in own process");
  serverOutputs::write(serverOutputs::sessionByte);
  if(serverOutputs::gated() || memcmp(original.data(),(void *)page,vm_page_size)){puts("FAIL: restored page differs");return 1;}
  if(!guarded()){puts("FAIL: restored page changed a guarded Space");return 1;}
  puts("PASS: restored page matches the original bytes and executes");
  struct mak4_menu_status state{};
  auto entry=static_cast<uint32_t *>(ptrauth_strip((void *)rebuild,ptrauth_key_function_pointer));
  if(const char *error=mak4_menu_status_hook(entry,rebuildOne.words,&state,serverOutputs::patch))throw std::runtime_error(error);
  if(!mak4_menu_status_hook_owns(entry) || !guarded()){puts("FAIL: C rebuild hook changed a guarded Space");return 1;}
  serverOutputs::patch(entry,rebuildOne.words,4);
  if(memcmp(original.data(),(void *)page,vm_page_size) || !guarded()){puts("FAIL: C rebuild hook did not restore");return 1;}
  puts("PASS: C hook executes the admitted native rebuild prologue and restores its page");
 }catch(const std::exception &e){printf("FAIL: %s\n",e.what());return 2;}
 return 0;
}}
