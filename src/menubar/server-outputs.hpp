#pragma once
// WindowServer's native menu-bar outputs, retired through the null-output branch
// of its own rebuild. Runs inside WindowServer (runtime.cpp) on its main queue.
//
// REA (SkyLight UUID 995bcbdd-5656-3d16-bfa1-0ab357c2a13e):
// rebuild_one_menu_bar (0x185cf6a30) is the only creator of "Menubar" outputs:
// WSWindowCreate(0,5,region,0x1814) at 0x185cf6ba0. The other 0x1814 creator
// (0x185c7b498) is the privacy indicator. Creation is decided at 0x185cf6b60,
// reached when the bar bounds changed or Space+0xb2 is set (the recreate flag
// Apple sets on appearance changes, 0x185c5c424):
//   ldr x8,[session]; ldr x8,[x8,#0x20]; ldr x8,[x8,#0x90]; ldrb w8,[x8,#0x150]
//   cbz w8,create; mov x28,#0; b 0x185cf7318
// That byte is written only by session_will_destroy (0x185dd905c) and is left
// alone here. Its branch stores a null output at Space+0x60, releases the old
// output (CGXWindow::release_window), invalidates menu capture and clears +0xb2,
// then runs reveal (Space+0x80/+0x88, notifications 0x524/0x525) and status
// visibility (0x515/0x516); later output uses in the function are null-checked.
// The gate makes 0x185cf6b6c "mov w8,#1" in a private copy of its code page, so
// every rebuild takes that branch. WindowServer is not a hardened-runtime
// process (code-signing flags 0x2000), so the copy may be executable.
// Rebuilding every Space follows CGXSetProcessListWantsToHideMenuBar
// (0x185cff7ec): rebuild_menu_bars_passing_test(0, test) (0x185cf6614) walks
// PKGForEachManagedMenuSpace (0x185df9bf4), skips collapsing Spaces (+0x2b) and
// flushes the window list.
#include "server-menu-status.hpp"
#include "server-visibility.hpp"
#include <ostream>
#include <string>
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <sys/mman.h>

namespace serverOutputs {
using skylight::Routine;
constexpr uint64_t decision=0x185cf6b60,gate=0x185cf6b6c;
constexpr uint32_t decisionWords[]={0xf9419ea8,0xf9401108,0xf9404908,0x39454108,0x34000068,0xd280001c,0x140001e8};
constexpr uint32_t sessionByte=0x39454108,retired=0x52800028; // ldrb w8,[x8,#0x150] / mov w8,#1
constexpr Routine rebuildPassing{0x185cf6614,{0xd503237f,0xa9bc6ffc,0xa90157f6,0xa9024ff4}};
constexpr Routine forEachMenuSpace{0x185df9bf4,{0xd503237f,0xd10303ff,0x6d0823e9,0xa90957f6}};
constexpr size_t outputOffset=0x60,recreateOffset=0xb2;

inline uint32_t *site(){
 auto s=skylight::slide();if(!s)throw std::runtime_error("SkyLight is not the reverse-engineered build; menu-bar outputs left to WindowServer");
 auto words=reinterpret_cast<uint32_t *>(decision+s);
 uint32_t expected[sizeof decisionWords/sizeof *decisionWords];memcpy(expected,decisionWords,sizeof expected);
 expected[(gate-decision)/4]=words[(gate-decision)/4]==retired?retired:sessionByte;
 if(memcmp(words,expected,sizeof expected))throw std::runtime_error("SkyLight output decision does not match its recovered instructions");
 return words+(gate-decision)/4;
}
inline bool gated(){return *site()==retired;}
// Replaces the page holding target with a copy differing in those words.
// The remap swaps the mapping under the VM map lock; the main thread, which runs
// menu-bar rebuilds, is executing this function meanwhile.
inline void patch(uint32_t *target,const uint32_t *words,size_t count){
 size_t size=count*sizeof *words;if(!memcmp(target,words,size))return;
 auto page=uintptr_t(target)&~uintptr_t(vm_page_size-1),offset=uintptr_t(target)-page;
 if(offset+size>vm_page_size)throw std::runtime_error("SkyLight patch crosses a page");
 void *copy=mmap(nullptr,vm_page_size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
 if(copy==MAP_FAILED)throw std::runtime_error("Cannot allocate a SkyLight page copy");
 memcpy(copy,reinterpret_cast<void *>(page),vm_page_size);memcpy(static_cast<char *>(copy)+offset,words,size);
 if(mprotect(copy,vm_page_size,PROT_READ|PROT_EXEC)){munmap(copy,vm_page_size);throw std::runtime_error("SkyLight page copy cannot be executable");}
 sys_icache_invalidate(copy,vm_page_size);
 mach_vm_address_t address=page;vm_prot_t current=0,maximum=0;
 kern_return_t result=mach_vm_remap(mach_task_self(),&address,vm_page_size,0,VM_FLAGS_FIXED|VM_FLAGS_OVERWRITE,
  mach_task_self(),mach_vm_address_t(copy),false,&current,&maximum,VM_INHERIT_NONE);
 munmap(copy,vm_page_size);
 if(result!=KERN_SUCCESS)throw std::runtime_error("SkyLight page remap failed: "+std::to_string(result));
 sys_icache_invalidate(reinterpret_cast<void *>(page),vm_page_size);
 if(memcmp(target,words,size))throw std::runtime_error("SkyLight code page did not change");
}
inline void write(uint32_t word){patch(site(),&word,1);}
inline void forEach(void (^body)(uint8_t *)){
 ((void (*)(void (^)(void *)))skylight::resolve(forEachMenuSpace))(^(void *space){if(space)body(static_cast<uint8_t *>(space));});
}
inline unsigned outputs(){
 __block unsigned count=0;
 forEach(^(uint8_t *space){void *output;memcpy(&output,space+outputOffset,sizeof output);if(output)++count;});
 return count;
}
// Every menu Space recreates its output: with the gate, that is no output.
inline void rebuild(){
 auto passing=(void (*)(int,bool (^)(void *)))skylight::resolve(rebuildPassing);
 forEach(^(uint8_t *space){space[recreateOffset]=1;});
 passing(0,^bool(void *){return true;});
}
inline void report(std::ostream &out){
 out<<"PASS: native menu-bar outputs "<<(gated()?"retired":"produced")<<"; "<<outputs()<<" output(s) on menu Spaces; companions placed by "<<(serverCompanions::installed()?"mak4 ("+std::to_string(serverCompanions::entries)+" entries, "+std::to_string(serverCompanions::nullSpaces)+" without a Space, "+std::to_string(serverCompanions::placements)+" placements, "+std::to_string(serverCompanions::moves)+" windows, bar "+std::to_string(int(serverCompanions::barHeight))+" pt, "+std::to_string(serverCompanions::reveals.posts)+" reveal wake-ups, "+std::to_string(serverCompanions::reveals.failures)+" refused)":"Apple")
  <<"; status state of "<<serverMenuStatus::updates<<" retired Space rebuild(s) updated ("<<(serverMenuStatus::appearance?"dark":"light")<<")"<<"; visibility answered by "<<(serverVisibility::installed()?"mak4 ("+std::to_string(serverVisibility::answers)+" answers, "+std::to_string(serverVisibility::visible)+" visible)":"Apple")<<".\n";
}
// Companion placement, the visibility answer and the status state are installed before
// any Space loses its output and removed after every output is back.
// background: the panel's sRGB colour, which decides its status items' appearance.
// bar: the panel's top strip in points, under which fullscreen companions reveal.
inline void retire(const float background[3],double bar,std::ostream &out){
 serverCompanions::install(patch,bar);serverVisibility::install(patch);serverMenuStatus::install(patch,background);write(retired);rebuild();
 if(unsigned left=outputs()){write(sessionByte);rebuild();serverMenuStatus::remove(patch);serverVisibility::remove(patch);serverCompanions::remove(patch);throw std::runtime_error(std::to_string(left)+" native menu-bar output(s) remained; production restored");}
 report(out);
}
// Without the gate the outputs are already Apple's; a rebuild would only recreate them.
inline void restore(std::ostream &out){if(gated()){write(sessionByte);rebuild();}serverMenuStatus::remove(patch);serverVisibility::remove(patch);serverCompanions::remove(patch);report(out);}
// Per-placement companion trace since install: inputs and each window's move.
inline void trace(std::ostream &out){
 report(out);
 forEach(^(uint8_t *space){void *context,*output;memcpy(&context,space+0xc8,sizeof context);memcpy(&output,space+outputOffset,sizeof output);
  out<<"space "<<(void *)space<<" type "<<*reinterpret_cast<uint32_t *>(space+8)<<" appearance "<<*reinterpret_cast<uint32_t *>(space+0xa4)<<" context "<<(context?"yes":"no")<<" output "<<(output?"yes":"no")<<"\n";});
 auto &trace=serverCompanions::trace;
 for(unsigned i=0;i<trace.count;++i)out<<trace.lines[i]<<"\n";
 out<<"("<<trace.count<<" trace lines; drained)\n";
 mak4_companion_trace_clear(&trace);
}
}
