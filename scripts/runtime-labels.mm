// Read-only Objective-C labels from a selected running image; no instances or hooks.
#import <objc/runtime.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <ptrauth.h>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <cstring>
#include <string>
extern "C" const char *mak4_runtime_labels_call(const char *filter,const char *imageName){
    static thread_local std::string response;
    response="PASS: runtime method labels.\n";
    if(!filter || !*filter || !imageName || !*imageName){response="ERROR: class and image filters required.\n";return response.c_str();}
    const mach_header_64 *header=nullptr;intptr_t slide=0;
    for(uint32_t i=0;i<_dyld_image_count();++i){
        const char *path=_dyld_get_image_name(i),*name=strrchr(path,'/');
        if(strcmp(name?name+1:path,imageName))continue;
        header=(const mach_header_64 *)_dyld_get_image_header(i);slide=_dyld_get_image_vmaddr_slide(i);break;
    }
    if(!header || header->magic!=MH_MAGIC_64){response="ERROR: selected 64-bit image not loaded.\n";return response.c_str();}
    bool uuid=false;const uint8_t *cursor=(const uint8_t *)(header+1);
    for(uint32_t i=0;i<header->ncmds;++i){
        const load_command *command=(const load_command *)cursor;
        if(command->cmd==LC_UUID){
            response+="# ";response+=imageName;response+=" UUID ";
            for(uint8_t value:((const uuid_command *)command)->uuid){char hex[3];snprintf(hex,sizeof hex,"%02x",value);response+=hex;}
            response+='\n';uuid=true;break;
        }
        cursor+=command->cmdsize;
    }
    if(!uuid){response="ERROR: loaded image UUID missing.\n";return response.c_str();}
    unsigned count=0,exported=0;std::string matches;Class *classes=objc_copyClassList(&count);
    for(unsigned i=0;i<count;++i){
        Class type=classes[i];if(!strstr(class_getName(type),filter))continue;
        if(matches.size()<1200){matches+=class_getName(type);matches+=' ';}
        for(bool meta:{false,true}){
            unsigned methodsCount=0;Method *methods=class_copyMethodList(meta?object_getClass(type):type,&methodsCount);
            for(unsigned m=0;m<methodsCount;++m){
                void *code=ptrauth_strip((void *)method_getImplementation(methods[m]),ptrauth_key_function_pointer);
                Dl_info info{};if(!dladdr(code,&info) || info.dli_fbase!=header)continue;
                char address[32];snprintf(address,sizeof address,"%llx",(unsigned long long)((uintptr_t)code-slide));
                response+=address;response+=meta?"\t+[":"\t-[";response+=class_getName(type);response+='_';
                response+=sel_getName(method_getName(methods[m]));response+="]\t";
                response+=method_getTypeEncoding(methods[m]);response+='\n';++exported;
            }
            free(methods);
        }
    }
    free(classes);
    if(!exported)response="ERROR: no methods match both filters; matched classes: "+matches+"\n";
    else if(response.size()>3800)response="ERROR: method labels exceed reply capacity; use a narrower class filter.\n";
    return response.c_str();
}
