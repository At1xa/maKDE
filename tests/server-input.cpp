#include "check.hpp"
#include "../src/menubar/server-input.hpp"

static unsigned char *liveWindow;
static unsigned alphaCalls;
static void *findWindow(uint32_t){return liveWindow;}
static void setAlpha(void *,const uint32_t *,const float *value,unsigned){memcpy(liveWindow+0x194,value,4);++alphaCalls;}

int
main(void)
{
 using Create=void *(*)(CGRect);
 auto create=reinterpret_cast<Create>(dlsym(RTLD_DEFAULT,"CGRegionCreateWithRect"));
 serverInput::contains=reinterpret_cast<bool (*)(void *,CGPoint)>(dlsym(RTLD_DEFAULT,"CGRegionContainsPoint"));
 if(!create || !serverInput::contains){check::that(false,"CoreGraphics region contracts are available");return check::finish("Hosted input");}
 alignas(16) unsigned char window[0x1a0]{};
 uint64_t tags=serverInput::hostedTag;
 void *shape=create(CGRectMake(0,0,120,40)),*event=create(CGRectMake(20,0,80,40));
 memcpy(window+0x78,&tags,sizeof tags);memcpy(window+0xd8,&shape,sizeof shape);memcpy(window+0xf0,&event,sizeof event);
 CGPoint point=CGPointMake(60,20);
 uint64_t regs[]={reinterpret_cast<uint64_t>(window),5,reinterpret_cast<uint64_t>(&point),0};
 check::equal(mak4_input_result(9,regs),0xb,"system-alpha-zero source accepts the interior of its explicit event region");
 point.x=10;
 check::equal(mak4_input_result(9,regs),4,"transparent inset outside the event region stays click-through");
 tags|=1ull<<9;memcpy(window+0x78,&tags,sizeof tags);point.x=60;
 check::equal(mak4_input_result(9,regs),1,"ignore-mouse tag still rejects an event-region interior");
 tags=serverInput::hostedTag;memcpy(window+0x78,&tags,sizeof tags);
 void *none=nullptr;memcpy(window+0xf0,&none,sizeof none);
 check::equal(mak4_input_result(9,regs),0xf,"unshaped tagged source accepts its window interior");
 point.x=130;
 check::equal(mak4_input_result(9,regs),7,"native window shape still excludes points outside the source");
 point.x=60;
 check::equal(mak4_input_result(8,regs),0xf,"undrawn content does not block a tagged source");
 check::equal(mak4_input_result(10,regs),0xf,"per-pixel alpha does not block a tagged source");
 check::equal(mak4_input_result(3,regs),3,"screen geometry rejection stays unchanged");
 tags=0;memcpy(window+0x78,&tags,sizeof tags);
 check::equal(mak4_input_result(9,regs),9,"untagged system-alpha-zero windows stay rejected");
 liveWindow=window;serverInput::setAlpha=setAlpha;serverInput::findWindow=findWindow;
 uint32_t id=123;void *owner=(void *)uintptr_t(456);float system=.75f;
 memcpy(window,&id,4);memcpy(window+0x28,&owner,sizeof owner);memcpy(window+0x194,&system,4);
 tags=serverInput::hostedTag;memcpy(window+0x78,&tags,8);
 serverInput::suppress(window);memcpy(&system,window+0x194,4);
 check::that(system==0 && alphaCalls==1 && serverInput::suppressed.size()==1,"tagging suppresses composition in WindowServer and saves the original alpha");
 serverInput::suppress(window);
 check::that(alphaCalls==1,"unchanged hosted tags do not resend an alpha update");
 tags=0;memcpy(window+0x78,&tags,8);serverInput::suppress(window);memcpy(&system,window+0x194,4);
 check::that(system==.75f && serverInput::suppressed.empty(),"clearing the hosted tag restores the original system alpha");
 tags=serverInput::hostedTag;memcpy(window+0x78,&tags,8);serverInput::suppress(window);
 unsigned before=alphaCalls;liveWindow=nullptr;
 serverInput::restoreAlpha(id,serverInput::suppressed.at(id));
 check::that(alphaCalls==before,"restoration skips a source that has already closed");
 serverInput::suppressed.clear();
 CFRelease(shape);CFRelease(event);
 return check::finish("Hosted input");
}
