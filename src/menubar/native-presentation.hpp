// Native presentation state (spaces.c) for Objective-C++ callers.
#pragma once
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include "skylight-build.h"
#include "../objc.h"
#include "spaces.h"

namespace nativePresentation {
inline bool matchingSkyLight(void *symbol){return mak4_skylight_build(symbol);}
inline int menuBarHeight(uint32_t display){return mak4_native_menubar_height(display);}
inline NSArray *managedDisplays(){return mak4_native_managed_displays();}
inline NSDictionary *displaySpace(NSArray *displays,uint32_t display){return mak4_native_display_space(displays,display);}
inline uint64_t wallSpace(NSArray *displays,uint32_t display){return mak4_native_wall_space(displays,display);}
inline bool fullscreen(uint32_t display){return mak4_native_fullscreen(display);}
inline uint64_t space(){return mak4_native_space();}
inline uint64_t fullscreenSpaceID(NSScreen *screen,const char *name){return mak4_native_fullscreen_space(screen,name);}
inline uint64_t fullscreenTileSpace(NSScreen *screen){return fullscreenSpaceID(screen,"tileSpaceID");}
inline uint64_t fullscreenWallSpace(NSScreen *screen){return fullscreenSpaceID(screen,"wallSpaceID");}
}
