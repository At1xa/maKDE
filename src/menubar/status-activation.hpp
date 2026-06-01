#pragma once
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <objc/runtime.h>
#include <dlfcn.h>
#include <ptrauth.h>
#include <cstdint>
#include <cstring>
namespace statusActivation {
inline const char *objectBytes(id item){
#ifdef __OBJC__
    return (const char *)(__bridge const void *)item;
#else
    return (const char *)item;
#endif
}
// ControlCenter StatusItemView action: 100350be4 -> 10036a970. REA evidence and
// symbolic context: research/TRAY.md. The source view is NSStatusItem.view;
// the activation routine does not require a SwiftUI renderer.
struct Bridge {
    uintptr_t base=0;
    ptrdiff_t moduleOffset=0;
    void *(*weakInit)(void *,void *)=nullptr;
    void (*weakDestroy)(void *)=nullptr;
    void (*activate)(void *,void *)=nullptr;
    Class itemClass=Nil;
    bool admit(){
        if(base)return true;
        const unsigned char uuid[]={0x22,0x2b,0xb8,0x87,0x2e,0x44,0x3d,0x95,0xbe,0xd5,0x81,0xf8,0xc8,0x0d,0x88,0x05};
        uintptr_t image=0;
        for(uint32_t i=0;i<_dyld_image_count();++i){
            const auto *header=(const mach_header_64 *)_dyld_get_image_header(i);
            if(header->magic!=MH_MAGIC_64)continue;
            const auto *command=(const load_command *)(header+1);
            for(uint32_t j=0;j<header->ncmds;++j){
                if(command->cmd==LC_UUID && command->cmdsize>=sizeof(uuid_command) &&
                   !memcmp(((const uuid_command *)command)->uuid,uuid,sizeof uuid))image=(uintptr_t)header;
                command=(const load_command *)((const char *)command+command->cmdsize);
            }
        }
        if(!image)return false;
        const uint32_t signature[]={0xd503237f,0xd10143ff,0xa90257f6,0xa9034ff4};
        if(memcmp((void *)(image+0x36a970),signature,sizeof signature))return false;
        itemClass=objc_getClass("ControlCenterApp.StatusItem");
        if(!itemClass)itemClass=objc_getClass("_TtC16ControlCenterApp10StatusItem");
        Ivar module=itemClass?class_getInstanceVariable(itemClass,"module"):nullptr;
        if(!module)return false;
        moduleOffset=ivar_getOffset(module);
        if(moduleOffset<0 || size_t(moduleOffset)+sizeof(void *)>class_getInstanceSize(itemClass))return false;
        weakInit=(decltype(weakInit))dlsym(RTLD_DEFAULT,"swift_weakInit");
        weakDestroy=(decltype(weakDestroy))dlsym(RTLD_DEFAULT,"swift_weakDestroy");
        if(!weakInit || !weakDestroy)return false;
        activate=(decltype(activate))ptrauth_sign_unauthenticated((void *)(image+0x36a970),ptrauth_key_function_pointer,0);
        base=image;return true;
    }
    bool owns(id item)const {
        for(Class type=object_getClass(item);type;type=class_getSuperclass(type))if(type==itemClass)return true;
        return false;
    }
    bool ready(id item){
        if(!admit() || !owns(item))return false;
        void *module=nullptr,*coordinator=nullptr;
        memcpy(&module,objectBytes(item)+moduleOffset,sizeof module);
        memcpy(&coordinator,(void *)(base+0x6dcae8),sizeof coordinator);
        return module && coordinator;
    }
    bool press(id item){
        if(!ready(item))return false;
        void *module=nullptr,*coordinator=nullptr;
        memcpy(&module,objectBytes(item)+moduleOffset,sizeof module);
        memcpy(&coordinator,(void *)(base+0x6dcae8),sizeof coordinator);
        // Native closure owns a box with Swift weak storage at +16. Header words
        // are not accessed by this routine. The C ABI's two arguments are x0/x1.
        alignas(16) uintptr_t box[4]={};
        weakInit(box+2,coordinator);
        auto load=(void *(*)(void *))dlsym(RTLD_DEFAULT,"swift_weakLoadStrong");
        auto release=(void (*)(void *))dlsym(RTLD_DEFAULT,"swift_release");
        if(!load || !release){weakDestroy(box+2);return false;}
        void *strong=load(box+2);
        if(strong!=coordinator){if(strong)release(strong);weakDestroy(box+2);return false;}
        release(strong);
        activate(box,module);
        weakDestroy(box+2);
        return true;
    }
};
}
