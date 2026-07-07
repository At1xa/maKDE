#pragma once
// Input for windows that WindowServer does not draw. A client window tagged with bit 61
// (hostedTag) takes clicks at alpha 0: its owner places it over the panel slot that shows
// it through a hosted context, so AppKit gets native events in its own coordinates and
// the window itself adds nothing to the screen. Runs inside WindowServer (runtime.cpp).
//
// REA (SkyLight UUID 995bcbdd-5656-3d16-bfa1-0ab357c2a13e):
// WSWindowHitTest (0x185dde828; d0/d1 screen point, x0 window, w1 mode, x2 window-local
// point out or null) answers WSFindWindow and the event router; 0xb-0xf are hits. After
// CGXTransformPointToWindow and the window's +0xf8 region it compares the window's alpha
// (+0x194 float) with 0.05 (0x186000860) and returns 9 below it, before the shape (+0xd8
// region, local point; 7 outside) and click-through (tag bit 9 or +0xf0 region, modes 1-5)
// checks. A Core Animation window (+4 == 5) then answers 8 outside its drawn content shape
// (+0x100 region, local point), which an undrawn window leaves empty, and 10 where
// CGXWindow::alpha_at_point is below 0.05. AppKit's alphaValue 0 leaves +0x194 at 1, so a
// click on it ends at 8. For a tagged window, 8 and 10 become hits, and 9 does once the
// skipped shape and click-through checks pass. Tags are +0x78; SLSSetWindowTags stores
// bit 61 there, and no SkyLight code tests it (no tbz/tbnz on bit 61, no 1 << 61 immediate).
// The entry's first four instructions become "ldr x16,#8; br x16; .quad entry"; the entry
// calls the original through a private copy of them, then mak4_input_result.
// WSWindowSetROTags (0x185dd7098) also enforces system alpha zero for bit 61, and
// CGXWindow::set_window_list_system_alpha (0x185dd7a54; x0 connection, x1 ids, x2 alphas,
// w3 count) keeps it there: Space and full-screen transitions (PKGTransactionSetWindowSystemAlpha),
// update_menu_bar_alpha_on_space and the status-item list set system alpha on windows they
// manage, which drew the source over its mirror for those frames. After the original, a
// tagged window left above zero is set back to zero before WindowServer composes again.
// The native setter at 0x185dd7a54 bypasses the client API's connection-rights gate.
#include "server-height.hpp"
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>

namespace serverInput {
using serverHeight::Routine;
constexpr Routine hitTest{0x185dde828,{0xd503237f,0xd10243ff,0x6d0233ed,0x6d032beb}};
constexpr Routine storeTags{0x185dd7098,{0xd503237f,0xd10103ff,0xa9024ff4,0xa9037bfd}};
constexpr Routine systemAlpha{0x185dd7a54,{0xd503237f,0xd10283ff,0x6d0323e9,0xa9046ffc}};
constexpr Routine windowById{0x185dcf2b8,{0x34000160,0xb0309608,0xf9419d08,0xb4000108}};
constexpr Routine effectiveAlpha{0x185de68f0,{0xd503237f,0xd10103ff,0xa9024ff4,0xa9037bfd}};
constexpr uint64_t hostedTag=1ull<<61;
// WSFindWindow's window list: *sessionControlRef +0x20 -> +0x90, windows at +0x38, count +0x40.
constexpr uint64_t sessionControlRef=0x1e7090338;
constexpr uint32_t jump[]={0x58000050,0xd61f0200}; // ldr x16,#8; br x16
inline unsigned hits=0,held=0; // held: system alphas set back to zero after a native set
// The last calls on tagged windows: mode, the original result, the answer, the caller.
struct Call {uint32_t mode;int result,answer;uint64_t caller;};
inline Call calls[16];inline unsigned callCount=0;
inline bool (*contains)(void *,CGPoint)=nullptr;
inline void (*setAlpha)(void *,const uint32_t *,const float *,unsigned)=nullptr;
inline void *(*findWindow)(uint32_t)=nullptr;
inline float (*alpha)(void *)=nullptr;
struct Original {void *window,*owner;float system;};
inline std::map<uint32_t,Original> suppressed;
inline void restoreAlpha(uint32_t id,const Original &saved){
 void *window=findWindow(id);
 if(window!=saved.window)return;
 void *owner;memcpy(&owner,static_cast<uint8_t *>(window)+0x28,sizeof owner);
 if(owner==saved.owner)setAlpha(owner,&id,&saved.system,1);
}
inline void suppress(void *pointer){
 if(!pointer)return;
 auto window=static_cast<uint8_t *>(pointer);
 uint32_t id;uint64_t tags;void *owner;float system;
 memcpy(&id,window,4);memcpy(&tags,window+0x78,8);
 auto saved=suppressed.find(id);
 if(!(tags&hostedTag)){
  if(saved!=suppressed.end()){restoreAlpha(id,saved->second);suppressed.erase(saved);}
  return;
 }
 memcpy(&owner,window+0x28,sizeof owner);memcpy(&system,window+0x194,4);
 if(saved==suppressed.end() || saved->second.window!=pointer || saved->second.owner!=owner)suppressed[id]={pointer,owner,system};
 if(system!=0){float zero=0;setAlpha(owner,&id,&zero,1);}
}
}

// After set_window_list_system_alpha: ids and count as passed.
extern "C" __attribute__((used,visibility("hidden"))) void mak4_input_alpha(const uint32_t *ids,uint32_t count) noexcept {
 using namespace serverInput;
 for(uint32_t i=0;ids&&i<count;i++){
  auto window=static_cast<uint8_t *>(findWindow(ids[i]));if(!window)continue;
  uint64_t tags;float system;memcpy(&tags,window+0x78,8);memcpy(&system,window+0x194,4);
  if(!(tags&hostedTag)||system==0)continue;
  void *owner;memcpy(&owner,window+0x28,sizeof owner);
  float zero=0;uint32_t id=ids[i];setAlpha(owner,&id,&zero,1);++held;
 }
}
namespace serverInput {
// Windows tagged before this image installed, as when it replaces another image whose
// input-off gave their system alpha back.
inline void suppressTagged(){
 auto session=*reinterpret_cast<uint8_t **>(sessionControlRef+serverHeight::slide());
 auto control=session?*reinterpret_cast<uint8_t **>(session+0x20):nullptr;
 auto list=control?*reinterpret_cast<uint8_t **>(control+0x90):nullptr;
 if(!list)return;
 uint32_t count;memcpy(&count,list+0x40,4);
 auto windows=*reinterpret_cast<void ***>(list+0x38);
 for(uint32_t i=0;windows&&i<count;i++)if(windows[i])suppress(windows[i]);
}
}
extern "C" __attribute__((used,visibility("hidden"))) void mak4_input_suppress(void *window) noexcept {
 serverInput::suppress(window);
}

// After the original: regs holds x0 (window), x1 (mode), x2 (the local point, never
// null here) and the caller's lr. Returns the hit result.
extern "C" __attribute__((used,visibility("hidden"))) int mak4_input_result(int result,const uint64_t *regs) noexcept {
 using namespace serverInput;
 auto window=reinterpret_cast<const uint8_t *>(regs[0]);
 if(!window)return result;
 uint64_t tags;memcpy(&tags,window+0x78,8);
 if(!(tags&hostedTag))return result;
 if(result<8||result>10){calls[callCount++%16]={uint32_t(regs[1]),result,result,uint64_t(ptrauth_strip(reinterpret_cast<void *>(regs[3]),ptrauth_key_return_address))-serverHeight::slide()};return result;}
 int answer=0xf;
 if(result==9){
  void *through;memcpy(&through,window+0xf0,8);
  void *shape;memcpy(&shape,window+0xd8,8);
  if(uint32_t(regs[1])-1<5&&(tags>>9&1))answer=1;
  else if(uint32_t(regs[1])-1<5&&through)answer=contains(through,*reinterpret_cast<const CGPoint *>(regs[2]))?0xb:4;
  else if(shape&&!contains(shape,*reinterpret_cast<const CGPoint *>(regs[2])))answer=7;
 }
 calls[callCount++%16]={uint32_t(regs[1]),result,answer,uint64_t(ptrauth_strip(reinterpret_cast<void *>(regs[3]),ptrauth_key_return_address))-serverHeight::slide()};
 if(answer>=0xb && answer<=0xf)++hits;
 return answer;
}
extern "C" void *mak4_input_resume;
__attribute__((used,visibility("hidden"))) void *mak4_input_resume;
extern "C" void *mak4_input_tags_resume,*mak4_input_alpha_resume;
__attribute__((used,visibility("hidden"))) void *mak4_input_tags_resume,*mak4_input_alpha_resume;
// d0/d1 pass through untouched; a null x2 becomes a point on this frame.
asm(R"(
 .text
 .p2align 2
 .private_extern _mak4_input_entry
_mak4_input_entry:
 stp x29,x30,[sp,#-16]!
 mov x29,sp
 sub sp,sp,#48
 cbnz x2,1f
 add x2,sp,#32
1:
 stp x0,x1,[sp]
 ldr x16,[x29,#8]
 stp x2,x16,[sp,#16]
 adrp x16,_mak4_input_resume@PAGE
 ldr x16,[x16,_mak4_input_resume@PAGEOFF]
 blr x16
 mov x1,sp
 bl _mak4_input_result
 add sp,sp,#48
 ldp x29,x30,[sp],#16
 ret
 .p2align 2
 .private_extern _mak4_input_tags_entry
_mak4_input_tags_entry:
 stp x29,x30,[sp,#-16]!
 mov x29,sp
 sub sp,sp,#32
 str x0,[sp]
 adrp x16,_mak4_input_tags_resume@PAGE
 ldr x16,[x16,_mak4_input_tags_resume@PAGEOFF]
 blr x16
 stp x0,x1,[sp,#16]
 ldr x0,[sp]
 bl _mak4_input_suppress
 ldp x0,x1,[sp,#16]
 add sp,sp,#32
 ldp x29,x30,[sp],#16
 ret
 .p2align 2
 .private_extern _mak4_input_alpha_entry
_mak4_input_alpha_entry:
 stp x29,x30,[sp,#-16]!
 mov x29,sp
 sub sp,sp,#16
 stp x1,x3,[sp]
 adrp x16,_mak4_input_alpha_resume@PAGE
 ldr x16,[x16,_mak4_input_alpha_resume@PAGEOFF]
 blr x16
 ldp x0,x1,[sp]
 bl _mak4_input_alpha
 add sp,sp,#16
 ldp x29,x30,[sp],#16
 ret
)");
extern "C" void mak4_input_entry();
extern "C" void mak4_input_tags_entry(),mak4_input_alpha_entry();

namespace serverInput {
inline uint32_t *at(uint64_t address){return reinterpret_cast<uint32_t *>(address+serverHeight::slide());}
inline void stub(uint32_t words[4],void *function=(void *)&mak4_input_entry){
 auto entry=uint64_t(ptrauth_strip(function,ptrauth_key_function_pointer));
 words[0]=jump[0];words[1]=jump[1];words[2]=uint32_t(entry);words[3]=uint32_t(entry>>32);
}
inline bool hitInstalled(){uint32_t words[4];stub(words);return serverHeight::slide()&&!memcmp(at(hitTest.address),words,sizeof words);}
inline bool tagsInstalled(){uint32_t words[4];stub(words,(void *)&mak4_input_tags_entry);return serverHeight::slide()&&!memcmp(at(storeTags.address),words,sizeof words);}
inline bool alphaInstalled(){uint32_t words[4];stub(words,(void *)&mak4_input_alpha_entry);return serverHeight::slide()&&!memcmp(at(systemAlpha.address),words,sizeof words);}
inline bool installed(){return hitInstalled() && tagsInstalled() && alphaInstalled();}
// The four original instructions, then a branch to the fifth; kept for the life of the
// image, as a thread may still be inside it after removal.
inline void continuation(void *&resume,const Routine &routine){
 if(resume)return;
 void *page=mmap(nullptr,vm_page_size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
 if(page==MAP_FAILED)throw std::runtime_error("Cannot allocate a SkyLight continuation");
 auto words=static_cast<uint32_t *>(page);uint64_t next=uint64_t(at(routine.address))+16;
 memcpy(words,routine.words,16);words[4]=jump[0];words[5]=jump[1];memcpy(words+6,&next,8);
 if(mprotect(page,vm_page_size,PROT_READ|PROT_EXEC)){munmap(page,vm_page_size);throw std::runtime_error("SkyLight continuation cannot be executable");}
 sys_icache_invalidate(page,vm_page_size);
 resume=page;
}
inline void report(std::ostream &out){
 out<<"PASS: hosted input "<<(installed()?"on":"off")<<"; "<<hits<<" hit(s) on hosted windows (tag bit 61), "<<held<<" native system-alpha set(s) held at zero since install.\n";
 for(auto &[id,saved]:suppressed)if(findWindow && findWindow(id)==saved.window){
  float system;memcpy(&system,static_cast<uint8_t *>(saved.window)+0x194,4);
  out<<"  source "<<id<<": systemAlpha="<<system<<" effectiveAlpha="<<alpha(saved.window)<<"\n";
 }
 for(unsigned i=callCount>16?callCount-16:0;i<callCount;i++){auto &c=calls[i%16];out<<"  mode "<<c.mode<<": "<<c.result<<" -> "<<c.answer<<" from 0x"<<std::hex<<c.caller<<std::dec<<"\n";}
}
inline void install(void (*patch)(uint32_t *,const uint32_t *,size_t),std::ostream &out){
 if(!serverHeight::slide())throw std::runtime_error("SkyLight is not the reverse-engineered build; hosted input left to WindowServer");
 if(!installed()){
  if(!hitInstalled() && memcmp(at(hitTest.address),hitTest.words,sizeof hitTest.words))throw std::runtime_error("WSWindowHitTest does not match its recovered instructions");
  if(!tagsInstalled() && memcmp(at(storeTags.address),storeTags.words,sizeof storeTags.words))throw std::runtime_error("WSWindowSetROTags does not match its recovered instructions");
  if(!alphaInstalled() && memcmp(at(systemAlpha.address),systemAlpha.words,sizeof systemAlpha.words))throw std::runtime_error("set_window_list_system_alpha does not match its recovered instructions");
  contains=reinterpret_cast<bool (*)(void *,CGPoint)>(dlsym(RTLD_DEFAULT,"CGRegionContainsPoint"));
  if(!contains)throw std::runtime_error("CGRegionContainsPoint is missing");
  setAlpha=reinterpret_cast<decltype(setAlpha)>(serverHeight::resolve(systemAlpha));
  findWindow=reinterpret_cast<decltype(findWindow)>(serverHeight::resolve(windowById));
  alpha=reinterpret_cast<decltype(alpha)>(serverHeight::resolve(effectiveAlpha));
  continuation(mak4_input_resume,hitTest);continuation(mak4_input_tags_resume,storeTags);continuation(mak4_input_alpha_resume,systemAlpha);hits=held=0;
  uint32_t words[4];stub(words);patch(at(hitTest.address),words,4);
  stub(words,(void *)&mak4_input_tags_entry);patch(at(storeTags.address),words,4);
  if(!alphaInstalled()){stub(words,(void *)&mak4_input_alpha_entry);patch(at(systemAlpha.address),words,4);}
  suppressTagged();
 }
 report(out);
}
inline void remove(void (*patch)(uint32_t *,const uint32_t *,size_t),std::ostream &out){
 if(tagsInstalled())patch(at(storeTags.address),storeTags.words,4);
 if(alphaInstalled())patch(at(systemAlpha.address),systemAlpha.words,4);
 for(auto &[id,saved]:suppressed)restoreAlpha(id,saved);
 suppressed.clear();
 if(hitInstalled())patch(at(hitTest.address),hitTest.words,4);
 report(out);
}
}
