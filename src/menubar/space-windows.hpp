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
inline const void *key(){return (const void *)sel_registerName("mak4OwnedMenuSpace");}
inline Target target(NSWindow *window){
    NSDictionary *value=objc_getAssociatedObject(window,key());
    return {value[@"screen"],[value[@"display"] unsignedIntValue],
        [value[@"parent"] unsignedLongLongValue],[value[@"space"] unsignedLongLongValue],
        [value[@"fullscreen"] boolValue]};
}
inline bool current(const Target &target,NSArray *topology=nil){
    mak4_space_target t{target.screen,NSZeroRect,target.display,target.parent,target.space,target.fullscreen};
    return mak4_space_current(&t,topology);
}
inline void bind(NSWindow *window,const Target &target){
    using Connection=uint32_t(*)();
    using Assign=void(*)(uint32_t,CFArrayRef,CFArrayRef);
    static auto connection=[](){void *p=dlsym(RTLD_DEFAULT,"SLSMainConnectionID");return nativePresentation::matchingSkyLight(p)?(Connection)p:nullptr;}();
    static auto add=[](){void *p=dlsym(RTLD_DEFAULT,"SLSAddWindowsToSpaces");return nativePresentation::matchingSkyLight(p)?(Assign)p:nullptr;}();
    static auto remove=[](){void *p=dlsym(RTLD_DEFAULT,"SLSRemoveWindowsFromSpaces");return nativePresentation::matchingSkyLight(p)?(Assign)p:nullptr;}();
    if(!connection || !add || !remove || !target.space)throw std::runtime_error("Native menu-Space assignment unavailable");
    Target previous=menuSpaces::target(window);
    if(previous.space==target.space && previous.display==target.display && previous.screen==target.screen)return;
    if(previous.space!=target.space || previous.display!=target.display){
        [window orderOut:nil];
        // AppKit _setWindowTag checks Managed before Stationary. Combining them
        // selects the managed-window tags and allows Mission Control to shrink it.
        window.collectionBehavior=NSWindowCollectionBehaviorStationary|NSWindowCollectionBehaviorIgnoresCycle;
        NSArray *windows=@[@(window.windowNumber)];
        uint32_t cid=connection();
        add(cid,(__bridge CFArrayRef)windows,(__bridge CFArrayRef)@[ @(target.space) ]);
        if(previous.space)remove(cid,(__bridge CFArrayRef)windows,(__bridge CFArrayRef)@[ @(previous.space) ]);
    }
    objc_setAssociatedObject(window,key(),@{@"screen":target.screen,@"display":@(target.display),
        @"parent":@(target.parent),@"space":@(target.space),@"fullscreen":@(target.fullscreen)},OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}
inline std::string signature(const std::vector<Target> &targets){
    std::string result;for(const auto &target:targets)result+=target.key()+";";return result;
}
}
