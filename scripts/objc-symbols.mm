// Read-only runtime labels for stripped AppKit methods; no desktop activation.
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <ptrauth.h>
#include <cstdio>
#include <cstring>
static void emit(FILE *output,Class type,bool meta){
    unsigned count=0;Method *methods=class_copyMethodList(meta?object_getClass(type):type,&count);
    for(unsigned i=0;i<count;++i){
        IMP implementation=method_getImplementation(methods[i]);
        void *code=ptrauth_strip((void *)implementation,ptrauth_key_function_pointer);Dl_info image{};
        if(!dladdr(code,&image) || !image.dli_fname || !strstr(image.dli_fname,"/AppKit.framework/"))continue;
        intptr_t slide=0;bool found=false;
        for(uint32_t index=0;index<_dyld_image_count();++index)
            if((void *)_dyld_get_image_header(index)==image.dli_fbase){slide=_dyld_get_image_vmaddr_slide(index);found=true;break;}
        if(!found)continue;
        fprintf(output,"%llx\t%c[%s_%s]\t%s\n",(unsigned long long)((uintptr_t)code-slide),meta?'+':'-',
                class_getName(type),sel_getName(method_getName(methods[i])),method_getTypeEncoding(methods[i]));
    }
    free(methods);
}
int main(int argc,char **argv){@autoreleasepool{
    if(argc<3){fputs("usage: objc-symbols OUTPUT.tsv CLASS_OR_SELECTOR_SUBSTRING...\n",stderr);return 2;}
    [NSApplication sharedApplication];FILE *output=fopen(argv[1],"w");if(!output){perror(argv[1]);return 1;}
    for(uint32_t image=0;image<_dyld_image_count();++image){
        if(!strstr(_dyld_get_image_name(image),"/AppKit.framework/"))continue;
        const mach_header_64 *header=(const mach_header_64 *)_dyld_get_image_header(image);
        const uint8_t *cursor=(const uint8_t *)(header+1);
        for(uint32_t i=0;i<header->ncmds;++i){
            const load_command *command=(const load_command *)cursor;
            if(command->cmd==LC_UUID){fprintf(output,"# AppKit UUID ");for(uint8_t value:((const uuid_command *)command)->uuid)fprintf(output,"%02x",value);fprintf(output,"\n");}
            cursor+=command->cmdsize;
        }
    }
    unsigned count=0;Class *types=objc_copyClassList(&count);
    for(unsigned i=0;i<count;++i){
        bool selected=false;
        for(int argument=2;argument<argc;++argument)if(strstr(class_getName(types[i]),argv[argument]))selected=true;
        if(selected){emit(output,types[i],false);emit(output,types[i],true);}
    }
    free(types);fclose(output);puts("Runtime AppKit method labels saved without activating an app.");return 0;
}}
