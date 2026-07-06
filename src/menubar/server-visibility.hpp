#pragma once
// WindowServer's answer to "is the menu bar visible on this Space" while its
// menu-bar outputs are retired (server-outputs.hpp). Runs inside WindowServer.
//
// REA (SkyLight UUID 995bcbdd-5656-3d16-bfa1-0ab357c2a13e):
// _XIsMenuBarVisibleOnSpace (0x185fdc740) serves SLSIsMenuBarVisibleOnSpace
// (MIG 0x7334), which AppKit's +[NSMenuBarPresentationInstance
// _isFrontMenuBarVisible] asks for the active Space. +[NSMenu
// _requestMenuBarVisibility:alreadyInState:completionBlock:] runs its block only
// once the bar is visible; Control Center presents status-item modules from that
// block (0x1001fa3c8), so a bar that never becomes visible opens no popup.
// The handler loads the Space's output at 0x185fdc7a4 ("ldr x8,[x20,#0x60]") and
// branches to the reply store 0x185fdc824 with w8 = 0 when it is null. With an
// output it answers, for a stationary bar, the output window's flag (+0x87c bit 9
// via x22 bit 41) and min(reveal Space+0x80, session +0x20 -> +0xe0 -> +0x290 ->
// +0xe0) > 0; otherwise the flag alone, which follows the reveal.
// The four words at 0x185fdc7a4 become "ldr x16,#8; br x16; .quad stub". The stub
// repeats them for a Space with an output and resumes at 0x185fdc7b4; without one
// it answers from the reveal, the flag being the replacement panel's, and resumes
// at the reply store with w8.
#include "server-companions.hpp"

namespace serverVisibility {
constexpr uint64_t block=0x185fdc7a4,resumeOutput=0x185fdc7b4,reply=0x185fdc824;
constexpr uint32_t blockWords[]={0xf9403288,0xb40003e8,0x3961f917,0x7950f915};
constexpr uint32_t afterWords[]={0xb9487916,0xaa1403e0,0x97f8b026};
constexpr uint32_t replyWords[]={0x39009268,0xb900227f};
constexpr uint32_t sessionWords[]={0x903085a9,0xf9419d29,0xf9401129,0xf9407129,0xf9414929,0xfd404280,0xfd407121,0x1e612000,0x1e614c00};
constexpr uint64_t session=0x185fdc7d0;
constexpr uint32_t jump[]={0x58000050,0xd61f0200}; // ldr x16,#8; br x16
inline unsigned answers=0,visible=0; // output-less answers since install, for outputs-status

inline uint32_t *at(uint64_t address){return reinterpret_cast<uint32_t *>(address+serverHeight::slide());}
inline bool installed(){return !memcmp(at(block),jump,sizeof jump);}
inline uint32_t *site(){
 if(!serverHeight::slide())throw std::runtime_error("SkyLight is not the reverse-engineered build; menu-bar visibility left to WindowServer");
 auto same=[](uint64_t address,const uint32_t *words,size_t size){return !memcmp(at(address),words,size);};
 if((!installed()&&!same(block,blockWords,sizeof blockWords))||!same(resumeOutput,afterWords,sizeof afterWords)||
    !same(reply,replyWords,sizeof replyWords)||!same(session,sessionWords,sizeof sessionWords))
  throw std::runtime_error("SkyLight menu-bar visibility does not match its recovered instructions");
 return at(block);
}
}

// The native answer without the output window: the reveal, limited for a stationary
// bar by the session value the native comparison uses.
extern "C" __attribute__((used,visibility("hidden"))) bool mak4_visibility_answer(uint8_t *space) noexcept {
 using namespace serverVisibility;
 ++answers;
 double reveal=*reinterpret_cast<double *>(space+0x80);
 if(serverCompanions::native.stationary(space)){
  auto chain=*reinterpret_cast<uint8_t **>(serverCompanions::sessionControlRef+serverHeight::slide());
  for(size_t off:{size_t(0x20),size_t(0xe0),size_t(0x290)})if(chain)chain=*reinterpret_cast<uint8_t **>(chain+off);
  if(!chain)return false;
  double limit=*reinterpret_cast<double *>(chain+0xe0);
  if(limit<reveal)reveal=limit;
 }
 bool shown=reveal>0;
 if(shown)++visible;
 return shown;
}
extern "C" uintptr_t mak4_visibility_output,mak4_visibility_reply;
__attribute__((used,visibility("hidden"))) uintptr_t mak4_visibility_output,mak4_visibility_reply;
// Entered by branch inside _XIsMenuBarVisibleOnSpace: x20 the managed menu Space,
// x19 the reply. Apple's frame already holds its lr; only w8 and x19 are live at
// the reply store, and x19-x28 survive the call.
asm(R"(
 .text
 .p2align 2
 .private_extern _mak4_visibility_stub
_mak4_visibility_stub:
 ldr x8,[x20,#0x60]
 cbz x8,1f
 ldrb w23,[x8,#0x87e]
 ldrh w21,[x8,#0x87c]
 adrp x16,_mak4_visibility_output@PAGE
 ldr x16,[x16,_mak4_visibility_output@PAGEOFF]
 br x16
1:
 mov x0,x20
 bl _mak4_visibility_answer
 mov w8,w0
 adrp x16,_mak4_visibility_reply@PAGE
 ldr x16,[x16,_mak4_visibility_reply@PAGEOFF]
 br x16
)");
extern "C" void mak4_visibility_stub();

namespace serverVisibility {
// Needs serverCompanions::install first (it resolves the stationary routine).
inline void install(void (*patch)(uint32_t *,const uint32_t *,size_t)){
 auto target=site();
 if(!serverCompanions::native.stationary)throw std::runtime_error("Menu-bar visibility needs companion placement installed");
 mak4_visibility_output=uintptr_t(resumeOutput+serverHeight::slide());mak4_visibility_reply=uintptr_t(reply+serverHeight::slide());
 if(!installed())answers=visible=0;
 auto stub=uint64_t(ptrauth_strip((void *)&mak4_visibility_stub,ptrauth_key_function_pointer));
 uint32_t words[4]={jump[0],jump[1],uint32_t(stub),uint32_t(stub>>32)};
 patch(target,words,4);
}
inline void remove(void (*patch)(uint32_t *,const uint32_t *,size_t)){if(installed())patch(site(),blockWords,4);}
}
