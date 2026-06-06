#import <AppKit/AppKit.h>
#include "../../src/menubar/native-presentation.hpp"
#include <CommonCrypto/CommonDigest.h>
#include <ptrauth.h>
#include <cstdio>
#include <cstring>
#include <new>

static unsigned destroyed;
@interface MenuProbeObject : NSObject
@end
@implementation MenuProbeObject
-(void)dealloc{++destroyed;}
@end
int main(){@autoreleasepool{
 void *symbol=dlsym(RTLD_DEFAULT,"SLSGetDisplayMenubarHeight");
 if(!nativePresentation::matchingSkyLight(symbol))return 2;
 intptr_t slide=(intptr_t)ptrauth_strip(symbol,ptrauth_key_function_pointer)-0x185eac5bc;
 const uint8_t *code=(const uint8_t *)(slide+0x185cfdd70);
 const uint32_t prefix[]={0xd503237f,0xa9be4ff4,0xa9017bfd,0x910043fd};
 if(memcmp(code,prefix,sizeof prefix))return 2;
 unsigned char digest[CC_SHA256_DIGEST_LENGTH];CC_SHA256(code,0x94,digest);
 const unsigned char expected[]={0x18,0xb4,0xcb,0x66,0x2d,0x9a,0xcb,0x13,0x86,0x75,0x08,0x89,0x09,0x48,0x67,0xa8,0x15,0x6b,0x0c,0x0f,0x7c,0xca,0xcc,0xc3,0x8b,0x37,0xce,0xef,0x85,0x01,0x81,0xff};
 if(memcmp(digest,expected,sizeof expected)){puts("FAIL: destructor bytes");return 2;}
 void **context=(void **)::operator new(0x78);memset(context,0,0x78);
 for(unsigned i=0;i<14;++i)context[i]=(__bridge_retained void *)[MenuProbeObject new];
 using Destructor=void(*)(void *);
 auto destroy=(Destructor)ptrauth_sign_unauthenticated((void *)code,ptrauth_key_function_pointer,0);
 destroy(context);::operator delete(context);
 if(destroyed!=14)return 1;
 auto clearCode=(const uint8_t *)(slide+0x185e03e80);
 const uint32_t clearPrefix[]={0xd503237f,0xa9be4ff4,0xa9017bfd,0x910043fd};
 if(memcmp(clearCode,clearPrefix,sizeof clearPrefix))return 2;
 CC_SHA256(clearCode,0x1a8,digest);
 const unsigned char clearExpected[]={0xc6,0x07,0x39,0x99,0xec,0xf1,0x6e,0xaa,0x64,0xfb,0x7b,0x82,0xf2,0x61,0x2b,0xaa,0x7d,0xe6,0x10,0x71,0xad,0x06,0x8e,0xae,0xf7,0xf2,0xec,0x28,0x62,0x97,0x48,0x58};
 if(memcmp(digest,clearExpected,sizeof clearExpected)){puts("FAIL: menu clear bytes");return 2;}
 alignas(16) unsigned char space[0x200]{},window[0x900]{};
 context=(void **)::operator new(0x78);memset(context,0,0x78);
 for(unsigned i=0;i<14;++i)context[i]=(__bridge_retained void *)[MenuProbeObject new];
 void *windowPtr=window;memcpy(space+0x60,&windowPtr,sizeof windowPtr);memcpy(space+0xc8,&context,sizeof context);
 double reveal=.25;memcpy(space+0x80,&reveal,sizeof reveal);
 CGColorSpaceRef color=CGColorSpaceCreateDeviceRGB();memcpy(space+0xc0,&color,sizeof color);
 auto clear=(Destructor)ptrauth_sign_unauthenticated((void *)clearCode,ptrauth_key_function_pointer,0);
 clear(space);
 void *out=nullptr,*ctx=nullptr;memcpy(&out,space+0x60,sizeof out);memcpy(&ctx,space+0xc8,sizeof ctx);memcpy(&reveal,space+0x80,sizeof reveal);
 printf("destroyed=%u output=%p context=%p reveal=%f\n",destroyed,out,ctx,reveal);
 return destroyed==28 && !out && !ctx && reveal==1?0:1;
}}
