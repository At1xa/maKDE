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
#include "server-skylight.hpp"
#include "menu-status.h"
#include "menu-status-code.h"
#include <simd/simd.h>

namespace serverMenuStatus {
using skylight::Routine;
constexpr Routine rebuild{0x185cf6a30,{0xd503237f,0x6db63bef,0x6d0133ed,0x6d022beb}};
constexpr Routine frontConnection{0x185cf8e14,{0xd503237f,0xa9bd57f6,0xa9014ff4,0xa9027bfd}};
constexpr Routine appBarInfo{0x185cf5e5c,{0xd503237f,0xd10543ff,0xa9134ff4,0xa9147bfd}};
constexpr Routine updateStatus{0x185cf9b94,{0xd503237f,0xd10143ff,0x6d0123e9,0xa90257f6}};
constexpr Routine assignSpaces{0x185e9ce40,{0xd503237f,0xd10143ff,0xa9034ff4,0xa9047bfd}};
constexpr Routine colorIsDark{0x185c5cbd8,{0xd503237f,0xd10183ff,0x6d012beb,0x6d0223e9}};
constexpr Routine contextDestructor{0x185cfdd70,{0xd503237f,0xa9be4ff4,0xa9017bfd,0x910043fd}};
constexpr uint64_t sessionControlRef=0x1e7090338;
inline struct mak4_menu_status state{};
inline auto &appearance=state.appearance;
inline auto &updates=state.updates;
inline uint32_t (*frontConnectionCall)(void *,bool);
inline uint32_t front(void *space){return frontConnectionCall(space,true);}

inline uint32_t *at(uint64_t address){return reinterpret_cast<uint32_t *>(address+skylight::slide());}
inline bool installed(){return mak4_menu_status_hooked(at(rebuild.address));}
// background: the panel's sRGB colour.
inline void install(void (*patch)(uint32_t *,const uint32_t *,size_t),const float background[3]){
 auto dark=(bool (*)(simd_float4))skylight::resolve(colorIsDark);
 appearance=dark(simd_make_float4(background[0],background[1],background[2],1))?1:0;
 if(mak4_menu_status_hook_owns(at(rebuild.address)))return;
 if(!installed())skylight::resolve(rebuild);
 frontConnectionCall=(uint32_t (*)(void *,bool))skylight::resolve(frontConnection);
 state.front=front;
 state.info=(void *(*)(uint32_t,void *))skylight::resolve(appBarInfo);
 state.update=(void (*)(uint32_t,void *,void *,double))skylight::resolve(updateStatus);
 state.assign=(void (*)(void *))skylight::resolve(assignSpaces);
 state.destroy_context=(void (*)(void *))skylight::resolve(contextDestructor);
 state.session=reinterpret_cast<void **>(sessionControlRef+skylight::slide());
 updates=0;state.contexts=0;
 if(const char *error=mak4_menu_status_hook(at(rebuild.address),rebuild.words,&state,patch))
  throw std::runtime_error(error);
}
inline void remove(void (*patch)(uint32_t *,const uint32_t *,size_t)){if(installed())patch(at(rebuild.address),rebuild.words,4);}
}
