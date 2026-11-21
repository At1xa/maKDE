#pragma once
#include "../objc.h"
#include "spaces.h"
#include <string>
#include <vector>
#include <stdexcept>

namespace menuSpaces {
using Target=mak4_space_target;
inline std::vector<Target> targets(NSArray *topology=nil) {
    if(!topology)topology=mak4_native_managed_displays();
    size_t n=mak4_space_targets(topology,nullptr,0);
    std::vector<Target> result(n);
    n=mak4_space_targets(topology,result.data(),n);
    if(n<result.size())result.resize(n);
    return result;
}
inline Target target(NSWindow *window){
    mak4_space_target t{};
    mak4_space_binding(window,&t);
    return t;
}
inline bool current(const Target &target,NSArray *topology=nil){
    return mak4_space_current(&target,topology);
}
inline void bind(NSWindow *window,const Target &target){
    if(!mak4_space_bind(window,&target))
        throw std::runtime_error("Native menu-Space assignment unavailable");
}
inline std::string key(const Target &target){
    char value[48];mak4_space_key(&target,value);return value;
}
}
