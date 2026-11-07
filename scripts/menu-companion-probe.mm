#import <AppKit/AppKit.h>
#include "../src/menubar/server-outputs.hpp"
#include <cstdio>
#include <vector>
#include <sys/mman.h>

extern "C" unsigned run_policy(void *,void *);
asm(".text\n.p2align 2\n_run_policy:\n"
    "stp x20,x30,[sp,#-16]!\nmov x20,x0\nblr x1\n"
    "ldp x20,x30,[sp],#16\nret\n");

static bool policy(unsigned expected){
 auto memory=mmap(nullptr,vm_page_size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
 if(memory==MAP_FAILED)return false;
 auto words=static_cast<uint32_t *>(memory);
 memcpy(words,serverCompanions::at(0x185cf8910),8);
 words[2]=0x52800020;words[3]=0xd65f03c0; // fall through: mov w0,#1; ret
 words[15]=0x52800000;words[16]=0xd65f03c0; // native branch target: mov w0,#0; ret
 alignas(16) unsigned char space[0x100]{};
 bool ok=mprotect(memory,vm_page_size,PROT_READ|PROT_EXEC)==0;
 if(ok)ok=run_policy(space,memory)==expected;
 *reinterpret_cast<void **>(space+0x60)=space;
 if(ok)ok=run_policy(space,memory)==1;
 munmap(memory,vm_page_size);
 return ok;
}

// Own-process check of serverCompanions: reposition_one_menu_bar is called with a
// Space that has no output. Patched, its null block reaches the stub with the
// Space and reveal, then returns the native null-path rect through the epilogue without
// writing travel. Placement itself needs WindowServer's tiled Spaces; a
// recorder stands in for it here.
static void *seenSpace;static double seenReveal;static int calls;
static void record(void *space,unsigned,double reveal){seenSpace=space;seenReveal=reveal;++calls;}
static double fixtureReveal(void *space){double value;memcpy(&value,static_cast<unsigned char *>(space)+0x80,sizeof value);return value;}
int main(){@autoreleasepool{
 try{
  auto block=serverCompanions::site();
  if(!policy(0)){puts("FAIL: native missing-output branch");return 1;}
  if(*reinterpret_cast<const CGRect **>(serverCompanions::nullRect+skylight::slide())!=&CGRectZero){puts("FAIL: null block's rect is not CGRectZero");return 1;}
  auto reposition=(CGRect (*)(void *,unsigned,double,double *))skylight::resolve(serverCompanions::reposition);
  auto page=uintptr_t(block)&~uintptr_t(vm_page_size-1);
  std::vector<uint8_t> original(vm_page_size);memcpy(original.data(),(void *)page,vm_page_size);
  alignas(16) unsigned char space[0x200]{};
  auto call=[&](void *s,double reveal){
   double travel=42;calls=0;seenSpace=nullptr;
   if(s)memcpy(static_cast<unsigned char *>(s)+0x80,&reveal,sizeof reveal);
   CGRect r=reposition(s,7,reveal,&travel);
   return CGRectEqualToRect(r,CGRectZero)&&travel==42;
  };
  serverCompanions::place=record;
  serverCompanions::install(serverOutputs::patch,0);
  serverCompanions::native.reveal=fixtureReveal;
  if(!policy(1)){puts("FAIL: retired output still forces hidden companions");return 1;}
  if(!serverCompanions::installed()){puts("FAIL: null block not patched");return 1;}
  if(!call(space,0.25)||calls!=1||seenSpace!=space||seenReveal!=0.25){puts("FAIL: patched null path");return 1;}
  if(!call(nullptr,0.5)||calls){puts("FAIL: patched null-Space path");return 1;}
  puts("PASS: patched null block places for the Space and returns the native rect through the epilogue");
  serverCompanions::install(serverOutputs::patch,0);
  serverCompanions::native.reveal=fixtureReveal;
  if(!call(space,1)||calls!=1){puts("FAIL: repeated install");return 1;}
  serverCompanions::remove(serverOutputs::patch);
  if(!policy(0)){puts("FAIL: native missing-output branch not restored");return 1;}
  if(serverCompanions::installed()||memcmp(original.data(),(void *)page,vm_page_size)){puts("FAIL: restored page differs");return 1;}
  if(!call(space,0.25)||calls){puts("FAIL: restored null path");return 1;}
  puts("PASS: restored page matches the original bytes and executes");
 }catch(const std::exception &e){printf("FAIL: %s\n",e.what());return 2;}
 return 0;
}}
