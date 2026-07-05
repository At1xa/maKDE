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
void install(Patch patch,Mode mode,std::ostream &out);
void remove(Patch patch,std::ostream &out);
void report(std::ostream &out);
}
