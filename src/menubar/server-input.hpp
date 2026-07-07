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
#include "server-height.hpp"
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>

namespace serverInput {
using serverHeight::Routine;
constexpr Routine hitTest{0x185dde828,{0xd503237f,0xd10243ff,0x6d0233ed,0x6d032beb}};
constexpr uint64_t hostedTag=1ull<<61;
constexpr uint32_t jump[]={0x58000050,0xd61f0200}; // ldr x16,#8; br x16
inline unsigned hits=0;
// The last calls on tagged windows: mode, the original result, the answer, the caller.
struct Call {uint32_t mode;int result,answer;uint64_t caller;};
inline Call calls[16];inline unsigned callCount=0;
inline bool (*contains)(void *,CGPoint)=nullptr;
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
  if(uint32_t(regs[1])-1<5&&((tags>>9&1)||through))answer=result;
  else if(shape&&!contains(shape,*reinterpret_cast<const CGPoint *>(regs[2])))answer=7;
 }
 calls[callCount++%16]={uint32_t(regs[1]),result,answer,uint64_t(ptrauth_strip(reinterpret_cast<void *>(regs[3]),ptrauth_key_return_address))-serverHeight::slide()};
 if(answer==0xf)++hits;
 return answer;
}
extern "C" void *mak4_input_resume;
__attribute__((used,visibility("hidden"))) void *mak4_input_resume;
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
)");
extern "C" void mak4_input_entry();

namespace serverInput {
inline uint32_t *at(uint64_t address){return reinterpret_cast<uint32_t *>(address+serverHeight::slide());}
inline void stub(uint32_t words[4]){
 auto entry=uint64_t(ptrauth_strip((void *)&mak4_input_entry,ptrauth_key_function_pointer));
 words[0]=jump[0];words[1]=jump[1];words[2]=uint32_t(entry);words[3]=uint32_t(entry>>32);
}
inline bool installed(){uint32_t words[4];stub(words);return serverHeight::slide()&&!memcmp(at(hitTest.address),words,sizeof words);}
// The four original instructions, then a branch to the fifth; kept for the life of the
// image, as a thread may still be inside it after removal.
inline void continuation(){
 if(mak4_input_resume)return;
 void *page=mmap(nullptr,vm_page_size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
 if(page==MAP_FAILED)throw std::runtime_error("Cannot allocate a SkyLight continuation");
 auto words=static_cast<uint32_t *>(page);uint64_t next=uint64_t(at(hitTest.address))+16;
 memcpy(words,hitTest.words,16);words[4]=jump[0];words[5]=jump[1];memcpy(words+6,&next,8);
 if(mprotect(page,vm_page_size,PROT_READ|PROT_EXEC)){munmap(page,vm_page_size);throw std::runtime_error("SkyLight continuation cannot be executable");}
 sys_icache_invalidate(page,vm_page_size);
 mak4_input_resume=page;
}
inline void report(std::ostream &out){
 out<<"PASS: hosted input "<<(installed()?"on":"off")<<"; "<<hits<<" hit(s) on hosted windows (tag bit 61) since install.\n";
 for(unsigned i=callCount>16?callCount-16:0;i<callCount;i++){auto &c=calls[i%16];out<<"  mode "<<c.mode<<": "<<c.result<<" -> "<<c.answer<<" from 0x"<<std::hex<<c.caller<<std::dec<<"\n";}
}
inline void install(void (*patch)(uint32_t *,const uint32_t *,size_t),std::ostream &out){
 if(!serverHeight::slide())throw std::runtime_error("SkyLight is not the reverse-engineered build; hosted input left to WindowServer");
 if(!installed()){
  if(memcmp(at(hitTest.address),hitTest.words,sizeof hitTest.words))throw std::runtime_error("WSWindowHitTest does not match its recovered instructions");
  contains=reinterpret_cast<bool (*)(void *,CGPoint)>(dlsym(RTLD_DEFAULT,"CGRegionContainsPoint"));
  if(!contains)throw std::runtime_error("CGRegionContainsPoint is missing");
  continuation();hits=0;
  uint32_t words[4];stub(words);patch(at(hitTest.address),words,4);
 }
 report(out);
}
inline void remove(void (*patch)(uint32_t *,const uint32_t *,size_t),std::ostream &out){
 if(installed())patch(at(hitTest.address),hitTest.words,4);
 report(out);
}
}
