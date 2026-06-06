#import <AppKit/AppKit.h>
#include "../../src/menubar/native-presentation.hpp"
#include <mach/mach_vm.h>
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>
#include <ptrauth.h>
#include <vector>
#include <cstdio>
#include <cstring>

int main(){@autoreleasepool{
 void *symbol=dlsym(RTLD_DEFAULT,"SLSGetDisplayMenubarHeight");
 if(!nativePresentation::matchingSkyLight(symbol)){puts("FAIL: UUID");return 2;}
 intptr_t slide=(intptr_t)ptrauth_strip(symbol,ptrauth_key_function_pointer)-0x185eac5bc;
 uintptr_t site=slide+0x185cf6ba0,page=site&~(uintptr_t(vm_page_size)-1);
 uint32_t original[]={0x52830283,0x94038f70,0xaa0003fc,0xb4000073};
 if(memcmp((void *)(site-4),original,sizeof original)){puts("FAIL: instructions");return 2;}
 std::vector<uint8_t> saved(vm_page_size);memcpy(saved.data(),(void *)page,vm_page_size);
 void *copy=mmap(nullptr,vm_page_size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
 if(copy==MAP_FAILED)return 2;
 memcpy(copy,saved.data(),vm_page_size);uint32_t substitute=0xd2800000;
 memcpy((char *)copy+site-page,&substitute,sizeof substitute);
 if(mprotect(copy,vm_page_size,PROT_READ|PROT_EXEC)){perror("mprotect");return 2;}
 sys_icache_invalidate(copy,vm_page_size);
 mach_vm_address_t target=page;vm_prot_t current=0,maximum=0;
 kern_return_t result=mach_vm_remap(mach_task_self(),&target,vm_page_size,0,
  VM_FLAGS_FIXED|VM_FLAGS_OVERWRITE,mach_task_self(),(mach_vm_address_t)copy,
  false,&current,&maximum,VM_INHERIT_NONE);
 if(result!=KERN_SUCCESS){printf("remap=%d\n",result);return 2;}
 sys_icache_invalidate((void *)page,vm_page_size);
 memcpy(saved.data()+site-page,&substitute,sizeof substitute);
 bool same=!memcmp((void *)page,saved.data(),vm_page_size);
 printf("own-process Skylight page: same=%d protection=%d maximum=%d; modified call not executed\n",same,current,maximum);
 return same?0:1;
}}
