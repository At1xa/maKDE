#pragma once
// WindowServer's own menu-bar height, set to the panel's thickness. Runs inside
// WindowServer (runtime.cpp) on its main queue.
//
// REA (SkyLight UUID 995bcbdd-5656-3d16-bfa1-0ab357c2a13e):
// WS::Displays::Display::evaluate_sarlacc_paths (0x185e9632c) is the only
// writer of Display+0xd8: notch height +4/+5, else 24 (store 0x185e96a80). When
// the value changed it calls CAManager()->invalidate_state_seed(true) (vtable
// +280, 0x185e96a8c..0x185e96abc), which bumps the display-state seed and
// posts notification 0x7c. That one value is what notch Macs use for their
// taller bar, and WindowServer derives everything else from it:
//  - PKGDisplay::PKGDisplay copies it (+0x28, 0x185ced0e4), giving
//    menu_bar_bounds_for_space (0x185cf8e94), which the title-bar drag clamps
//    against: dragWindowMoveToProposedOrigin (0x185dc9294) ejects the window
//    from windowDragCreateAllowedAndMenuBarRegions' menu-bar region
//    (block 0x185dca2e0). Windows cannot be moved under the bar; none is
//    moved back afterwards.
//  - get_current_display_system_state (0x185ea7f28) publishes it to clients
//    (SLSGetDisplayMenubarHeight), which AppKit uses for the work area,
//    full-screen title-bar reveal and notification placement.
// PKGDisplay sets are rebuilt only by PKGDisplay_display_config_changed
// (0x185cf1508; registered for notifications 121 and 1802 in WSInitialize,
// 0x185e6a364..0x185e6a390). It ignores its arguments, pairs old and new
// displays by UUID and applies every pair, so it is called after the seed.
// A real display reconfiguration re-runs evaluate_sarlacc_paths, which puts
// Apple's value back until the next "height" request. No CG display call is made
// here: inside WindowServer SLSGetActiveDisplayList asserts !CGSRunningInServer
// (CGSDisplay.cc:0x3f6, crash 2026-10-29), and registering a reconfiguration
// callback may run the same client display initialisation (_initDisplays).
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <ptrauth.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace serverHeight {
// Unslid SkyLight addresses for the admitted image, each checked by its first
// four instructions before use.
struct Routine {uint64_t address;uint32_t words[4];};
constexpr uint64_t anchor=0x185eac5bc; // SLSGetDisplayMenubarHeight, exported
constexpr Routine anchorRoutine{anchor,{0xd503237f,0xa9bd57f6,0xa9014ff4,0xa9027bfd}};
constexpr Routine caManager{0x185d83434,{0xd503237f,0xa9be4ff4,0xa9017bfd,0x910043fd}};
constexpr Routine displayById{0x185e8dfbc,{0xd503237f,0xa9bc5ff8,0xa90157f6,0xa9024ff4}};
constexpr Routine displayByNumber{0x185e8ecb8,{0xd503237f,0xa9bc5ff8,0xa90157f6,0xa9024ff4}};
constexpr Routine releaseShared{0x185c211b0,{0xd503237f,0xa9be4ff4,0xa9017bfd,0x910043fd}};
constexpr Routine invalidateSeed{0x185dafde8,{0xd503237f,0xa9be4ff4,0xa9017bfd,0x910043fd}};
constexpr Routine displayConfigChanged{0x185cf1508,{0xd503237f,0xa9ba6ffc,0xa90167fa,0xa9025ff8}};
constexpr Routine postNotification{0x185d51cdc,{0xd503237f,0xd104c3ff,0x6d0b2beb,0x6d0c23e9}};
constexpr uint64_t caWSManagerVtable=0x1ed574ad0+16; // address point
constexpr uint64_t displayVtable=0x1ed573bc0+16; // WS::Displays::SLCADisplay
constexpr size_t invalidateSlot=280,heightOffset=0xd8;
constexpr size_t apertureOffset=0x700; // SLCADisplay safe-aperture double (set_safe_aperture_mode_direct)

struct Shared {void *object=nullptr,*control=nullptr;};
struct Override {int original=0,applied=0;};
inline std::map<CGDirectDisplayID,Override> displays;
inline int target=0;

constexpr uint8_t skylight[16]={0x99,0x5b,0xcb,0xdd,0x56,0x56,0x3d,0x16,0xbf,0xa1,0x0a,0xb3,0x57,0xc2,0xa1,0x3e};
// Whether the image holding symbol has the expected LC_UUID.
inline bool admittedImage(const void *symbol,const uint8_t (&expected)[16]=skylight){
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
 auto s=slide();if(!s)throw std::runtime_error("SkyLight is not the reverse-engineered build; menu-bar height left to WindowServer");
 auto code=reinterpret_cast<const uint32_t *>(routine.address+s);
 if(memcmp(code,routine.words,sizeof routine.words))throw std::runtime_error("SkyLight routine does not match its recovered instructions");
 return ptrauth_sign_unauthenticated((void *)code,ptrauth_key_function_pointer,0);
}
// Mirrors WSDisplayGetMenubarHeight (0x185e97a7c): display_by_id, then
// display_by_number, each filling a shared_ptr<Display> in x0 from (x1 manager, x2 id).
struct Display {
 Shared shared;
 explicit Display(CGDirectDisplayID id){
  using Manager=void *(*)();using Find=void (*)(Shared *,void *,uint32_t);
  void *manager=((Manager)resolve(caManager))();if(!manager)return;
  ((Find)resolve(displayById))(&shared,manager,id);
  if(!shared.object){release();((Find)resolve(displayByNumber))(&shared,manager,id);}
 }
 ~Display(){release();}
 void release(){if(shared.control)((void (*)(void *))resolve(releaseShared))(shared.control);shared={};}
 // Only WS::Displays::SLCADisplay objects (vtable 0x1ed573bc0) are written.
 int *height()const{
  if(!shared.object)return nullptr;
  auto vtable=ptrauth_strip(*static_cast<void *const *>(shared.object),ptrauth_key_asda);
  if(uint64_t(vtable)!=displayVtable+slide())return nullptr;
  return reinterpret_cast<int *>(static_cast<char *>(shared.object)+heightOffset);
 }
};
// What evaluate_sarlacc_paths does after a changed store, then the PKG rebuild.
inline std::vector<CGDirectDisplayID> ids; // the displays of the current request, from the client
inline void publish(){
 void *manager=((void *(*)())resolve(caManager))();
 if(!manager)throw std::runtime_error("WindowServer has no display manager");
 auto s=slide();
 auto vtable=static_cast<char *>(ptrauth_strip(*reinterpret_cast<void **>(manager),ptrauth_key_asda));
 if(uint64_t(vtable)!=caWSManagerVtable+s)throw std::runtime_error("Display manager is not WS::Displays::CAWSManager");
 auto slot=ptrauth_strip(*reinterpret_cast<void **>(vtable+invalidateSlot),ptrauth_key_asia);
 if(uint64_t(slot)!=invalidateSeed.address+s)throw std::runtime_error("Unexpected invalidate_state_seed slot");
 ((void (*)(void *,bool))resolve(invalidateSeed))(manager,true);
 ((void (*)(int,void *,uint32_t,void *))resolve(displayConfigChanged))(121,nullptr,0,nullptr);
 // Apps re-read their menu-bar heights on notification 127, which WindowServer posts from
 // SLCADisplay::set_safe_aperture_mode_direct (0x185d83258..0x185d83270) with {display id,
 // has-aperture}; AppKit's handler (_NSMenuBarDisplayManagerSafeApertureChanged) invalidates
 // and re-lays out the menu bar. Without it, apps kept the previous height's layout.
 using Post=void (*)(int,void *,unsigned long,bool,double,int,const unsigned *,int);
 for(auto id:ids){
  Display display(id);if(!display.height())continue;
  struct {uint32_t display;uint8_t aperture;uint8_t pad[3];} payload{id,uint8_t(*reinterpret_cast<double *>(static_cast<char *>(display.shared.object)+apertureOffset)>0),{}};
  ((Post)resolve(postNotification))(127,&payload,sizeof payload,false,0,0,nullptr,0);
 }
}
// Display IDs come from the client (panel-items): CGGetActiveDisplayList is a
// client call; inside WindowServer SLSGetActiveDisplayList asserts and aborts.
// (ids is declared before publish(), which posts to each of them.)
// Applies target to every active display; returns whether any value changed.
inline bool apply(){
 bool changed=false;size_t admitted=0;
 for(auto id:ids){
  Display display(id);auto height=display.height();if(!height)continue;
  ++admitted;
  int current=*height;
  auto found=displays.find(id);
  Override entry=found!=displays.end()&&found->second.applied==current?found->second:Override{current,0};
  if(entry.original<20||entry.original>64)throw std::runtime_error("Unexpected native menu-bar height "+std::to_string(entry.original));
  entry.applied=std::max(target,entry.original); // a notch bar is never made shorter
  displays[id]=entry;
  if(current!=entry.applied){*height=entry.applied;changed=true;}
 }
 if(!admitted)throw std::runtime_error("No admitted WS::Displays::SLCADisplay for the given display IDs; nothing written");
 return changed;
}
inline void set(int height,std::vector<CGDirectDisplayID> displayIds,std::ostream &out){
 if(height<20||height>256)throw std::runtime_error("menu-bar height must be 20..256");
 if(displayIds.empty())throw std::runtime_error("menu-bar height needs display IDs");
 resolve(anchorRoutine);
 target=height;ids=std::move(displayIds);
 if(apply())publish();
 out<<"PASS: WindowServer menu-bar height";
 for(auto &[id,entry]:displays)out<<" display "<<id<<": "<<entry.original<<" -> "<<entry.applied;
 out<<".\n";
}
inline void restore(std::ostream &out){
 target=0;bool changed=false;
 ids.clear();for(const auto &[id,entry]:displays)ids.push_back(id);
 for(auto &[id,entry]:displays){
  Display display(id);auto height=display.height();
  if(height&&*height==entry.applied&&entry.applied!=entry.original){*height=entry.original;changed=true;}
 }
 if(changed)publish(); // still knows the displays, so apps get 127
 displays.clear();ids.clear();
 out<<"PASS: WindowServer menu-bar height is Apple's own.\n";
}
}
