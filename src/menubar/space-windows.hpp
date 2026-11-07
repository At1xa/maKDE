#pragma once
#include "native-presentation.hpp"
#include <string>
#include <vector>
#include <stdexcept>

namespace menuSpaces {
// Native rebuild_one_menu_bar -> managed_space_add_window: ordinary desktop
// output belongs to its desktop; fullscreen output belongs to the WallSpace.
// These are owned client windows, never WindowServer's own CGXWindow objects.
struct Target {
    __strong NSScreen *screen=nil;
    uint32_t display=0;
    uint64_t parent=0,space=0;
    bool fullscreen=false;
    std::string key() const {return std::to_string(display)+":"+std::to_string(space);}
};
inline std::vector<Target> targets(NSArray *topology=nil) {
    if(!topology)topology=nativePresentation::managedDisplays();
    size_t n=mak4_space_targets(topology,nullptr,0);
    std::vector<mak4_space_target> found(n);
    n=mak4_space_targets(topology,found.data(),n);
    std::vector<Target> result;
    for(size_t i=0;i<n && i<found.size();++i)
        result.push_back({found[i].screen,found[i].display,found[i].parent,found[i].space,found[i].fullscreen!=0});
    return result;
}
inline Target target(NSWindow *window){
    mak4_space_target t{};
    mak4_space_binding(window,&t);
    return {t.screen,t.display,t.parent,t.space,t.fullscreen!=0};
}
inline bool current(const Target &target,NSArray *topology=nil){
    mak4_space_target t{target.screen,NSZeroRect,target.display,target.parent,target.space,target.fullscreen};
    return mak4_space_current(&t,topology);
}
inline void bind(NSWindow *window,const Target &target){
    mak4_space_target t{target.screen,NSZeroRect,target.display,target.parent,target.space,target.fullscreen};
    if(!mak4_space_bind(window,&t))
        throw std::runtime_error("Native menu-Space assignment unavailable");
}
inline std::string signature(const std::vector<Target> &targets){
    std::string result;for(const auto &target:targets)result+=target.key()+";";return result;
}
}
