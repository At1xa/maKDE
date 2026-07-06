#pragma once
// KWin's dual Kawase blur for the panel's backdrop inside QuartzCore's renderer
// (server-kawase.mm). Runs inside WindowServer (runtime.cpp) on its main queue.
#include <cstddef>
#include <cstdint>
#include <ostream>

namespace serverKawase {
// Passive hooks only count the marked filters they see; Active blurs them.
enum Mode {Off,Passive,Active};
using Patch=void (*)(uint32_t *,const uint32_t *,size_t);
// KWin's Effect-blur settings (kwinrc), applied to every blurred backdrop.
struct Settings {int strength=15,saturation=150,noise=5;};
void install(Patch patch,Mode mode,Settings settings,std::ostream &out);
void remove(Patch patch,std::ostream &out);
void report(std::ostream &out);
// The last marked backdrops: rects, scales and whether KWin's passes ran.
void trace(std::ostream &out);
}
