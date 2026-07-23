#pragma once
// Status-item state of menu Spaces whose native output is retired (server-outputs.hpp).
// Runs inside WindowServer (runtime.cpp) on its main queue.
//
// REA (SkyLight UUID 995bcbdd-5656-3d16-bfa1-0ab357c2a13e):
// rebuild_one_menu_bar (0x185cf6a30; x0 the managed menu Space) takes the front connection
// (get_front_connection_on_space 0x185cf8e14, Space and true) and its AppMenuBarInfo
// (get_app_bar_info 0x185cf5e5c). With an output it then calls update_menu_status_on_space
// (0x185cf9b94; w0 connection, x1 Space, x2 info, d0 bar height) at 0x185cf7afc, which stores
// the app's appearance (Space+0xc8 -> +0x71) at Space+0xa4, the RTL flag at +0xb0 and the
// status-item Space assignment. The null-output branch skips that call, so a retired Space
// keeps appearance 0: PKGCopySystemStatusBarMetrics then reports a second replicantConfig and
// AppKit keeps a replicant of every status item, re-laid out on each item update.
// The appearance itself is the bar's: color_is_dark (0x185c5cbd8; sRGB RGBA in v0) of the
// wallpaper under the bar (DesktopEffectsGetAverageColor) or a forced setting, stored in that
// context (+0x71) by the output path only. The panel is the bar on every Space, so every
// retired Space takes color_is_dark of the panel's background.
// After each rebuild that leaves a Space without an output, the same update runs, then the
// panel's appearance is stored and PKGSystemStatusBarUpdateSpaceAssignmentAndPositioning
// (0x185e9ce40) republishes the metrics. The update's d0 only selects the status visibility
// notification (0x515 for 0, 0x516 above 0), posted when it differs from session +0x20 ->
// +0xd8 -> +8 -> [0] +0x34; passing the current state posts none.
#include "server-height.hpp"
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <simd/simd.h>
#include <sys/mman.h>

namespace serverMenuStatus {
using serverHeight::Routine;
constexpr Routine rebuild{0x185cf6a30,{0xd503237f,0x6db63bef,0x6d0133ed,0x6d022beb}};
constexpr Routine frontConnection{0x185cf8e14,{0xd503237f,0xa9bd57f6,0xa9014ff4,0xa9027bfd}};
constexpr Routine appBarInfo{0x185cf5e5c,{0xd503237f,0xd10543ff,0xa9134ff4,0xa9147bfd}};
constexpr Routine updateStatus{0x185cf9b94,{0xd503237f,0xd10143ff,0x6d0123e9,0xa90257f6}};
constexpr Routine assignSpaces{0x185e9ce40,{0xd503237f,0xd10143ff,0xa9034ff4,0xa9047bfd}};
constexpr Routine colorIsDark{0x185c5cbd8,{0xd503237f,0xd10183ff,0x6d012beb,0x6d0223e9}};
constexpr uint64_t sessionControlRef=0x1e7090338;
constexpr size_t outputOffset=0x60,appearanceOffset=0xa4,busyOffset=0xb3;
constexpr uint32_t jump[]={0x58000050,0xd61f0200}; // ldr x16,#8; br x16
inline uint32_t (*front)(void *,bool)=nullptr;
inline void *(*info)(uint32_t,void *)=nullptr;
inline void (*update)(uint32_t,void *,void *,double)=nullptr;
inline void (*assign)(void *)=nullptr;
inline uint32_t appearance=0; // the panel's: 1 dark, 0 light
inline unsigned updates=0; // retired Spaces updated since install, for outputs-status

inline uint32_t *at(uint64_t address){return reinterpret_cast<uint32_t *>(address+serverHeight::slide());}
inline bool statusShown(){
 auto chain=*reinterpret_cast<uint8_t **>(sessionControlRef+serverHeight::slide());
 for(size_t off:{size_t(0x20),size_t(0xd8),size_t(8),size_t(0)})if(chain)chain=*reinterpret_cast<uint8_t **>(chain+off);
 return chain && chain[0x34];
}
}

extern "C" __attribute__((used,visibility("hidden"))) void mak4_menu_status_rebuilt(uint8_t *space) noexcept {
 using namespace serverMenuStatus;
 void *output;
 if(!space || space[busyOffset] || !update)return;
 memcpy(&output,space+outputOffset,sizeof output);
 if(output)return;
 uint32_t connection=front(space,true);
 update(connection,space,info(connection,space),statusShown()?1:0);
 memcpy(space+appearanceOffset,&appearance,sizeof appearance);
 assign(space);
 ++updates;
}
extern "C" uintptr_t mak4_menu_status_resume;
__attribute__((used,visibility("hidden"))) uintptr_t mak4_menu_status_resume;
// Calls the original through a private copy of its first four instructions, keeping the
// Space in x19 (callee-saved); the copy's pacibsp signs this stub's return.
asm(R"(
 .text
 .p2align 2
 .private_extern _mak4_menu_status_entry
_mak4_menu_status_entry:
 stp x29,x30,[sp,#-32]!
 mov x29,sp
 str x19,[sp,#16]
 mov x19,x0
 adrp x16,_mak4_menu_status_resume@PAGE
 ldr x16,[x16,_mak4_menu_status_resume@PAGEOFF]
 blr x16
 mov x0,x19
 bl _mak4_menu_status_rebuilt
 ldr x19,[sp,#16]
 ldp x29,x30,[sp],#32
 ret
)");
extern "C" void mak4_menu_status_entry();

namespace serverMenuStatus {
inline bool installed(){return !memcmp(at(rebuild.address),jump,sizeof jump);}
// The four original instructions, then "ldr x16,#8; br x16; .quad" the fifth; kept for the
// life of the image, as a rebuild may still be running in it after removal.
inline void continuation(){
 if(mak4_menu_status_resume)return;
 void *page=mmap(nullptr,vm_page_size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
 if(page==MAP_FAILED)throw std::runtime_error("Cannot allocate a SkyLight continuation");
 auto words=static_cast<uint32_t *>(page);uint64_t next=uint64_t(at(rebuild.address))+16;
 memcpy(words,rebuild.words,16);words[4]=jump[0];words[5]=jump[1];memcpy(words+6,&next,8);
 if(mprotect(page,vm_page_size,PROT_READ|PROT_EXEC)){munmap(page,vm_page_size);throw std::runtime_error("SkyLight continuation cannot be executable");}
 sys_icache_invalidate(page,vm_page_size);
 mak4_menu_status_resume=uintptr_t(page);
}
// background: the panel's sRGB colour.
inline void install(void (*patch)(uint32_t *,const uint32_t *,size_t),const float background[3]){
 auto dark=(bool (*)(simd_float4))serverHeight::resolve(colorIsDark);
 appearance=dark(simd_make_float4(background[0],background[1],background[2],1))?1:0;
 auto entry=uint64_t(ptrauth_strip((void *)&mak4_menu_status_entry,ptrauth_key_function_pointer));
 if(installed() && !memcmp(at(rebuild.address)+2,&entry,sizeof entry))return;
 if(!installed())serverHeight::resolve(rebuild);
 front=(uint32_t (*)(void *,bool))serverHeight::resolve(frontConnection);
 info=(void *(*)(uint32_t,void *))serverHeight::resolve(appBarInfo);
 update=(void (*)(uint32_t,void *,void *,double))serverHeight::resolve(updateStatus);
 assign=(void (*)(void *))serverHeight::resolve(assignSpaces);
 continuation();updates=0;
 uint32_t words[4]={jump[0],jump[1],uint32_t(entry),uint32_t(entry>>32)};
 patch(at(rebuild.address),words,4);
}
inline void remove(void (*patch)(uint32_t *,const uint32_t *,size_t)){if(installed())patch(at(rebuild.address),rebuild.words,4);}
}
