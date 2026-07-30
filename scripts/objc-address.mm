// Read-only: prints the unslid (shared-cache static) address of Objective-C
// implementations so they can be matched with saved Ghidra projects. Calls nothing.
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
int main(int argc,char **argv){@autoreleasepool{
 [NSApplication sharedApplication];
 for(int i=1;i+2<argc+1 && i+2<=argc;i+=3){
  bool symbol=!strcmp(argv[i],"C");
  Class c=objc_getClass(argv[i]);bool meta=argv[i+1][0]=='+';SEL s=sel_registerName(argv[i+2]);
  Method m=c?(meta?class_getClassMethod(c,s):class_getInstanceMethod(c,s)):nullptr;
  void *address=symbol?dlsym(RTLD_DEFAULT,argv[i+2]):m?(void *)method_getImplementation(m):nullptr;
  if(!address){printf("%s %s%s: missing\n",argv[i],argv[i+1],argv[i+2]);continue;}
  IMP imp=(IMP)address;Dl_info info{};dladdr(address,&info);
  intptr_t slide=0;for(uint32_t k=0;k<_dyld_image_count();k++)if(_dyld_get_image_header(k)==info.dli_fbase){slide=_dyld_get_image_vmaddr_slide(k);break;}
  printf("%s[%s %s] %lx offset=%lx %s %s",argv[i+1],argv[i],argv[i+2],(unsigned long)((uintptr_t)imp-slide),(unsigned long)((uintptr_t)imp-(uintptr_t)info.dli_fbase),m?method_getTypeEncoding(m):"C-ABI-unvalidated",info.dli_fname);
  auto header=(const mach_header_64 *)info.dli_fbase;
  if(header && header->magic==MH_MAGIC_64){
   auto command=(const load_command *)(header+1);
   for(uint32_t n=0;n<header->ncmds;++n){
    if(command->cmd==LC_UUID && command->cmdsize>=sizeof(uuid_command)){
     printf(" uuid=");for(unsigned char byte:((const uuid_command *)command)->uuid)printf("%02x",byte);
     break;
    }
    command=(const load_command *)((const char *)command+command->cmdsize);
   }
  }
  printf("\n");
 }
}}
