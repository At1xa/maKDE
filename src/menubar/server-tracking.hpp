#pragma once
// WindowServer's menu-bar cursor-tracking rect: the region the pointer hook reads
// to decide a fullscreen reveal. Runs inside WindowServer.
//
// REA (SkyLight UUID 995bcbdd-5656-3d16-bfa1-0ab357c2a13e):
// A CGRect global at 0x1e708e318 (origin.x), +8 (origin.y), +0x10 (width),
// +0x18 (height); a one-byte init guard at 0x1e708e338. menubar_tracking_display_rect
// (0x185d1e554) lazily zero-initialises it from CGRectZero; update_menubar_tracking_display_rect
// (0x185d1e280) takes a CGRect in d0..d3, locks (0x185d1e4d0) and stores it. The
// pointer hook 0x185fb1ac0 tests the cursor against it every move and is not gated
// by a menu-bar output; set_menu_bars (0x185cff9a0) arms it through the tracking
// handler 0x185d1d9d4. With the output retired the handler leaves it zero, so the
// hook never sees the pointer at the top and no reveal begins.
#include "server-skylight.hpp"
#include <CoreGraphics/CoreGraphics.h>
#include <ostream>

namespace serverTracking {
using skylight::Routine;
constexpr uint64_t rectAddr=0x1e708e318,guardAddr=0x1e708e338;
constexpr Routine writer{0x185d1e280,{0xd503237f,0x6dbc2beb,0x6d0123e9,0xa9024ff4}};

inline CGRect *rect(){
 auto s=skylight::slide();if(!s)throw std::runtime_error("SkyLight is not the reverse-engineered build; tracking rect unavailable");
 skylight::resolve(writer); // admit the known writer before touching its global
 return reinterpret_cast<CGRect *>(rectAddr+s);
}
inline uint8_t guard(){return *reinterpret_cast<uint8_t *>(guardAddr+skylight::slide());}

// The managed-display object, *(*(ctrl+0x20)+0xe0). rebuild_one_menu_bar forces the
// fullscreen reveal target to 0 unless both +0x190 and +0x198 are clear
// (0x185cf76b0..); +0x1a8 is the override reveal it otherwise applies.
constexpr uint64_t sessionControlRef=0x1e7090338;
inline uint8_t *managedDisplay(){
 auto s=skylight::slide();auto ctrl=*reinterpret_cast<uint8_t **>(sessionControlRef+s);
 if(!ctrl)return nullptr;auto a=*reinterpret_cast<uint8_t **>(ctrl+0x20);if(!a)return nullptr;
 return *reinterpret_cast<uint8_t **>(a+0xe0);
}
inline void report(std::ostream &out){
 CGRect r=*rect();
 out<<"PASS: menu-bar tracking rect guard="<<int(guard())<<" rect={"<<r.origin.x<<","<<r.origin.y<<","<<r.size.width<<","<<r.size.height<<"}";
 if(auto d=managedDisplay())
  out<<"; managedDisplay+0x190="<<*reinterpret_cast<void **>(d+0x190)<<" +0x198="<<int(d[0x198])<<" +0x1a8="<<*reinterpret_cast<double *>(d+0x1a8);
 out<<".\n";
}
}
