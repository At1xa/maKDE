#import <AppKit/AppKit.h>
#include "../../src/menubar/native-presentation.hpp"
#include <ptrauth.h>
#include <cstdio>
#include <cstring>
#include <cstdint>

int main(){@autoreleasepool{
 void *anchor=dlsym(RTLD_DEFAULT,"SLSGetDisplayMenubarHeight");
 if(!nativePresentation::matchingSkyLight(anchor)){puts("FAIL: SkyLight UUID");return 2;}
 intptr_t slide=(intptr_t)ptrauth_strip(anchor,ptrauth_key_function_pointer)-0x185eac5bc;
 const uint32_t reposition[]={0xf9403013,0xb4000513};
 const uint32_t alpha[]={0xf9403014,0xb4000734};
 const uint32_t repositionEntry[]={0xd503237f,0xd10603ff,0x6d0e3bef,0x6d0f33ed};
 const uint32_t alphaEntry[]={0xd503237f,0xd10183ff,0xa9044ff4,0xa9057bfd};
 const uint32_t rebuildEntry[]={0xd503237f,0x6db63bef,0x6d0133ed,0x6d022beb};
 const uint32_t rebuildGuard[]={0x3942cc08,0x3500f848};
 const uint32_t resolutionEntry[]={0xd503237f,0xd10103ff,0xa9024ff4,0xa9037bfd};
 const uint32_t resolutionGuard[]={0xb4000100,0xf940fc08};
 const uint32_t flushEntry[]={0xd503237f,0xd10203ff,0x6d0123e9,0xa9026ffc};
 const uint32_t flushGuard[]={0xf9400396,0xf900039f,0xb4001456};
 auto r=(const uint32_t *)(slide+0x185cf9518),a=(const uint32_t *)(slide+0x185cfa980);
 if(memcmp(r,reposition,sizeof reposition)||memcmp(a,alpha,sizeof alpha)||
    memcmp((void *)(slide+0x185cf94cc),repositionEntry,sizeof repositionEntry)||
    memcmp((void *)(slide+0x185cfa954),alphaEntry,sizeof alphaEntry)||
    memcmp((void *)(slide+0x185cf6a30),rebuildEntry,sizeof rebuildEntry)||
    memcmp((void *)(slide+0x185cf6a80),rebuildGuard,sizeof rebuildGuard)||
    memcmp((void *)(slide+0x185de7b14),resolutionEntry,sizeof resolutionEntry)||
    memcmp((void *)(slide+0x185de7b38),resolutionGuard,sizeof resolutionGuard)||
    memcmp((void *)(slide+0x185ddd6e0),flushEntry,sizeof flushEntry)||
    memcmp((void *)(slide+0x185ddd724),flushGuard,sizeof flushGuard)){puts("FAIL: instructions");return 2;}
 alignas(16) unsigned char space[0x200]{};
 auto re=(void (*)(void *,uint32_t,double,bool,double *))ptrauth_sign_unauthenticated((void *)(slide+0x185cf94cc),ptrauth_key_function_pointer,0);
 auto al=(void (*)(void *,bool))ptrauth_sign_unauthenticated((void *)(slide+0x185cfa954),ptrauth_key_function_pointer,0);
 auto rebuild=(void (*)(void *,void *,bool,int))ptrauth_sign_unauthenticated((void *)(slide+0x185cf6a30),ptrauth_key_function_pointer,0);
 auto resolution=(float (*)(void *))ptrauth_sign_unauthenticated((void *)(slide+0x185de7b14),ptrauth_key_function_pointer,0);
 auto flush=(void (*)(void *,void **,void **,uint32_t))ptrauth_sign_unauthenticated((void *)(slide+0x185ddd6e0),ptrauth_key_function_pointer,0);
 re(space,0,0,false,nullptr);al(space,false);
 space[0xb3]=1;uintptr_t marker=0x1234;memcpy(space+0x60,&marker,sizeof marker);
 rebuild(space,nullptr,false,0);
 uintptr_t after=0;memcpy(&after,space+0x60,sizeof after);
 if(after!=marker || space[0xb3]!=1){puts("FAIL: rebuild changed a guarded Space");return 1;}
 if(resolution(nullptr)!=0){puts("FAIL: unexpected null window resolution");return 1;}
 void *windows[1]={nullptr},*regions[1]={reinterpret_cast<void *>(uintptr_t(1))};
 flush(nullptr,windows,regions,1);
 puts("PASS: reposition and alpha null-output branches return in own process");
 puts("PASS: guarded rebuild leaves an existing output unchanged");
 puts("PASS: null output resolution returns zero");
 puts("PASS: flush skips a null output");
 return 0;
}}
