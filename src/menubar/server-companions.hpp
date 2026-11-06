#pragma once
// Fullscreen title-bar companions placed by WindowServer while its menu-bar
// outputs are retired (server-outputs.hpp). Runs inside WindowServer.
//
// REA (SkyLight UUID 995bcbdd-5656-3d16-bfa1-0ab357c2a13e):
// reposition_one_menu_bar (0x185cf94cc) places companions after moving the
// output, but both null checks (space 0x185cf9510, output Space+0x60
// 0x185cf951c) branch to 0x185cf95bc, which loads the rect at GOT 0x1ed552a70
// (CGRectZero) into d8/d14/d9/d10 and jumps to the epilogue 0x185cf9b10; travel
// (x2) is not written. Neither check has modified x0 (space) or d0 (reveal).
// That block becomes "ldr x16,#8; br x16; .quad stub"; the stub places
// companions for a non-null space, loads the same rect and continues at the
// epilogue.
// Placement repeats 0x185cf9530..0x185cf95b4 (mak4_reveal_travel) and
// 0x185cf95d4..0x185cf95f8 (mode), then walks companions as 0x185cf97e8..
// 0x185cf9844 does. Its block invoke 0x185cfc1a8 takes (block, PKGSpace,
// CGXWindow) and reads only the captures: mode +0x20, bar bounds +0x28..+0x40,
// travel +0x48, Space +0x50. None of them is the output. It moves the window's
// top to bar.y+bar.height-travel, so a bar of the panel's height keeps a
// revealed companion under the panel; travel spans the same height, so a hidden
// companion stays where Apple's bar leaves it. Display+0xd8, Apple's height,
// is not changed: every app's AppKit caches it.
#include "reveal-state.h"
#include "reveal-notice.h"
#include "server-skylight.hpp"
#include <CoreGraphics/CoreGraphics.h>
#include <notify.h>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include <cstddef>
extern "C" {
#include "companion-policy.h"
}

namespace serverCompanions {
using skylight::Routine;
constexpr uint64_t nullBlock=0x185cf95bc,epilogue=0x185cf9b10,sessionControlRef=0x1e7090338,nullRect=0x1ed552a70;
// Null checks, null block and epilogue head; then the native walk's capture stores.
constexpr uint64_t checks=0x185cf9510;
constexpr uint32_t checkWords[]={0xb4000560,0xaa0003f5,0xf9403013,0xb4000513,0xaa0203f6,0x1e60400b};
constexpr uint32_t nullWords[]={0xb033c2c8,0xf9453908,0x6d403908,0x6d412909,0x14000151};
constexpr uint32_t epilogueWords[]={0xf85683a8,0xb033c2c9,0xf945a929,0xf9400129};
constexpr uint64_t captures=0x185cf9828;
constexpr uint32_t captureWords[]={0xf90027f8,0x6d0533e8,0x6d062be9,0xfd003beb,0xf9003ff5,0x9100a3e1,0xaa1503e0};
constexpr uint64_t modeLoad=0x185cf95d4;
constexpr uint32_t modeWords[]={0xf0309ca8,0xf9419d08,0xb4000148,0xf9401108,0xb4000108,0xf9407108,0xb40000c8,0xf9414908,0xb4000088,0xf9400918};
constexpr uint32_t jump[]={0x58000050,0xd61f0200}; // ldr x16,#8; br x16
constexpr Routine reposition{0x185cf94cc,{0xd503237f,0xd10603ff,0x6d0e3bef,0x6d0f33ed}};
constexpr Routine companionHeight{0x185cfc0c4,{0xd503237f,0xd101c3ff,0x6d0523e9,0xa9067bfd}};
constexpr Routine barBounds{0x185cf8e94,{0xd503237f,0x6dbb2beb,0x6d0123e9,0xa90257f6}};
constexpr Routine maximumOffset{0x185e08af4,{0xd503237f,0xd101c3ff,0x6d0523e9,0xa9067bfd}};
constexpr Routine stationary{0x185e08854,{0xd503237f,0xa9be4ff4,0xa9017bfd,0x910043fd}};
constexpr Routine walk{0x185e081d0,{0xd503237f,0xd10103ff,0xa9037bfd,0x9100c3fd}};
constexpr Routine invoke{0x185cfc1a8,{0xd503237f,0xd10303ff,0x6d0633ed,0x6d072beb}};
constexpr Routine windowBounds{0x185cfaa94,{0xd503237f,0xa9bf7bfd,0x910003fd,0x9033c2c8}};
constexpr Routine canonicalReveal{0x185e078d8,{0xb0309448,0xf9419d08,0xb40000c8,0xf9401108}};
constexpr Routine appBarInfo{0x185cf5e5c,{0xd503237f,0xd10543ff,0xa9134ff4,0xa9147bfd}};

// Only the fields invoke 0x185cfc1a8 reads.
struct Literal {void *header[4];uint64_t mode;CGRect bar;double travel;void *space;};
static_assert(offsetof(Literal,mode)==0x20&&offsetof(Literal,bar)==0x28&&offsetof(Literal,travel)==0x48&&offsetof(Literal,space)==0x50);

struct Native {
 double (*height)(void *);CGRect (*bounds)(void *);float (*offset)(void *);int (*stationary)(void *);
 void (*walk)(void *,void (^)(void *,void *));void (*invoke)(Literal *,void *,void *);CGRect (*windowBounds)(void *);
 void *(*appBarInfo)(unsigned,void *);
 double (*reveal)(void *);
};
inline Native native;
struct Resume {const CGRect *rect;uintptr_t epilogue;};
inline Resume resume{};
inline void (*place)(void *space,unsigned conn,double reveal);
inline double barHeight=0; // the panel's top strip in points; 0 keeps Apple's bar
// Every reveal step of every Space passes through placement, so WindowServer wakes
// the panel host itself (a Darwin notification, which its sandbox's system profile
// allows); the host reads the reveal amount. Only a changed reveal posts.
inline struct mak4_reveal_notices reveals{};
inline int postReveal(){return notify_post("org.mak4.panel.reveal");}
inline unsigned entries=0,nullSpaces=0,placements=0,moves=0; // since install, for outputs-status
// Bounded trace for outputs-trace: one line per placement and per moved window.
inline std::vector<std::string> trace;
constexpr size_t traceLimit=1024;
inline void traceln(std::string line){if(trace.size()<traceLimit)trace.push_back(std::move(line));}
inline std::string rect(CGRect r){char b[96];snprintf(b,sizeof b,"{%.0f,%.0f,%.0f,%.0f}",r.origin.x,r.origin.y,r.size.width,r.size.height);return b;}

inline void walkCompanions(void *space,unsigned conn,double reveal){
 auto &n=native;
 double height=n.height(space);CGRect bar=n.bounds(space);float offset=n.offset(space);int stationary=n.stationary(space);
 if(barHeight>bar.size.height)bar.size.height=barHeight;
 Literal literal{};
 literal.travel=mak4_reveal_travel(reveal,bar.size.height,height,offset,stationary);
 literal.bar=bar;literal.space=space;
 auto chain=*reinterpret_cast<uint8_t **>(sessionControlRef+skylight::slide());
 for(size_t off:{size_t(0x20),size_t(0xe0),size_t(0x290)})if(chain)chain=*reinterpret_cast<uint8_t **>(chain+off);
 if(chain)literal.mode=*reinterpret_cast<uint64_t *>(chain+0x10);
 ++placements;
 if(trace.size()<traceLimit){
  auto s=static_cast<uint8_t *>(space);int type=*reinterpret_cast<int *>(s+8);
  // Reveal fields: cur=current (+0x80), tgt=candidate target (+0x88), the two
  // coordinated-reveal flag bytes (+0x134/+0x135).
  double cur=*reinterpret_cast<double *>(s+0x80),tgt=*reinterpret_cast<double *>(s+0x88);
  void *ctx=*reinterpret_cast<void **>(s+0xc8); // PKGMenuBarContext, created only with the output
  // Front connection's app-bar-info holds the reveal target effective_reveal reads.
  void *info=conn?n.appBarInfo(conn,space):nullptr;
  double icur=info?*reinterpret_cast<double *>(static_cast<uint8_t *>(info)+0x20):-1;
  double itgt=info?*reinterpret_cast<double *>(static_cast<uint8_t *>(info)+0x28):-1;
  char b[400];snprintf(b,sizeof b,"space=%p type=%d ctx=%d conn=%u info=%d icur=%.3f itgt=%.3f reveal=%.3f cur=%.3f tgt=%.3f f134=%d f135=%d compH=%.1f travel=%.1f",
   space,type,ctx!=nullptr,conn,info!=nullptr,icur,itgt,reveal,cur,tgt,int(s[0x134]),int(s[0x135]),height,literal.travel);
  traceln(b);
 }
 Literal *captured=&literal;auto invoke=n.invoke;auto windowBounds=n.windowBounds;
 n.walk(space,^(void *menuSpace,void *window){
  ++moves;
  if(trace.size()<traceLimit){CGRect before=windowBounds(window);invoke(captured,menuSpace,window);CGRect after=windowBounds(window);
   traceln("  win="+std::to_string(uintptr_t(window)&0xffffff)+" "+rect(before)+" -> "+rect(after));}
  else invoke(captured,menuSpace,window);
 });
}

inline uint32_t *at(uint64_t address){return reinterpret_cast<uint32_t *>(address+skylight::slide());}
inline bool installed(){return !memcmp(at(nullBlock),jump,sizeof jump);}
// Admits the image and every recovered instruction; returns the null block.
inline uint32_t *site(){
 if(!skylight::slide())throw std::runtime_error("SkyLight is not the reverse-engineered build; companions left to WindowServer");
 auto same=[](uint64_t address,const uint32_t *words,size_t size){return !memcmp(at(address),words,size);};
 if(!same(checks,checkWords,sizeof checkWords)||!same(epilogue,epilogueWords,sizeof epilogueWords)||
    !same(captures,captureWords,sizeof captureWords)||!same(modeLoad,modeWords,sizeof modeWords)||
    (!installed()&&!same(nullBlock,nullWords,sizeof nullWords))||at(nullBlock)[4]!=nullWords[4])
  throw std::runtime_error("SkyLight companion placement does not match its recovered instructions");
 skylight::resolve(reposition);
 return at(nullBlock);
}
}

extern "C" __attribute__((used,visibility("hidden"))) serverCompanions::Resume mak4_companion_place(void *space,unsigned conn,double reveal) noexcept {
 ++serverCompanions::entries;if(!space)++serverCompanions::nullSpaces;
 if(space&&serverCompanions::place)mak4_reveal_step(&serverCompanions::reveals,space,conn,serverCompanions::native.reveal,serverCompanions::place,serverCompanions::postReveal);
 (void)reveal;
 return serverCompanions::resume;
}
// Entered by branch from the patched null block, inside reposition_one_menu_bar's
// frame: x0 space, w1 front connection, d0 reveal; callee-saved registers and the
// stack are Apple's. x0/x1/d0 pass straight through to mak4_companion_place.
asm(R"(
 .text
 .p2align 2
 .private_extern _mak4_companion_stub
_mak4_companion_stub:
 bl _mak4_companion_place
 ldp d8,d14,[x0]
 ldp d9,d10,[x0,#16]
 br x1
)");
extern "C" void mak4_companion_stub();

namespace serverCompanions {
// The stub branches to this image; a replacement image re-points it to itself.
inline void install(void (*patch)(uint32_t *,const uint32_t *,size_t),double height){
 auto block=site();
 barHeight=height;
 auto &n=native;using skylight::resolve;
 n.height=(double (*)(void *))resolve(companionHeight);n.bounds=(CGRect (*)(void *))resolve(barBounds);
 n.offset=(float (*)(void *))resolve(maximumOffset);n.stationary=(int (*)(void *))resolve(stationary);
 n.walk=(void (*)(void *,void (^)(void *,void *)))resolve(walk);n.invoke=(void (*)(Literal *,void *,void *))resolve(invoke);
 n.windowBounds=(CGRect (*)(void *))resolve(windowBounds);
 n.appBarInfo=(void *(*)(unsigned,void *))resolve(appBarInfo);
 n.reveal=(double (*)(void *))resolve(canonicalReveal);
 if(!mak4_companion_policy(skylight::slide(),1,patch))throw std::runtime_error("SkyLight companion visibility policy does not match its recovered instructions");
 resume={*reinterpret_cast<const CGRect **>(nullRect+skylight::slide()),uintptr_t(epilogue+skylight::slide())};
 if(!place)place=walkCompanions;
 if(!installed()){entries=nullSpaces=placements=moves=0;trace.clear();mak4_reveal_notices_clear(&reveals);reveals.posts=reveals.failures=0;}
 auto stub=uint64_t(ptrauth_strip((void *)&mak4_companion_stub,ptrauth_key_function_pointer));
 uint32_t words[4]={jump[0],jump[1],uint32_t(stub),uint32_t(stub>>32)};
 patch(block,words,4);
}
inline void remove(void (*patch)(uint32_t *,const uint32_t *,size_t)){
 if(!mak4_companion_policy(skylight::slide(),0,patch))throw std::runtime_error("SkyLight companion visibility policy does not match its recovered instructions");
 if(installed())patch(site(),nullWords,4);
 barHeight=0;mak4_reveal_notices_clear(&reveals);
}
}
