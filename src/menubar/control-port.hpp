#pragma once
// Commands reach an already loaded runtime on its main loop, without another
// injected worker. Menu input and drawing remain entirely inside the owner.
#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <unistd.h>
#include <cstring>
#include <stdexcept>
#include <string>

namespace menuControl {
inline std::string name(const std::string &path, pid_t pid) {
    auto begin=path.find_last_of('/');
    auto stem=path.substr(begin==std::string::npos?0:begin+1);
    if(stem.size()>6 && stem.compare(stem.size()-6,6,".dylib")==0)stem.resize(stem.size()-6);
    return "org.mak4.menu."+stem+"."+std::to_string(pid);
}
inline CFStringRef portName(const std::string &path,pid_t pid){
    return CFStringCreateWithCString(nullptr,name(path,pid).c_str(),kCFStringEncodingUTF8);
}
// False means no endpoint exists. A delivery error is never silently replayed:
// a timed-out command might already have changed the runtime.
inline bool send(const std::string &path,pid_t pid,const std::string &command,const std::string &argument,std::string &reply){
    CFStringRef name=portName(path,pid);
    CFMessagePortRef port=CFMessagePortCreateRemote(nullptr,name);CFRelease(name);
    if(!port)return false;
    std::string bytes=command+'\0'+argument+'\0';
    CFDataRef request=CFDataCreate(nullptr,(const UInt8 *)bytes.data(),bytes.size()),response=nullptr;
    SInt32 result=CFMessagePortSendRequest(port,0,request,5,15,kCFRunLoopDefaultMode,&response);
    CFRelease(request);CFRelease(port);
    if(result!=kCFMessagePortSuccess || !response){
        if(response)CFRelease(response);
        throw std::runtime_error("menu runtime delivery failed ("+std::to_string(result)+"); command was not replayed");
    }
    if(CFDataGetLength(response))reply.assign((const char *)CFDataGetBytePtr(response),CFDataGetLength(response));
    else reply.clear();
    CFRelease(response);
    return true;
}

#ifdef MAK4_MENU_CONTROL_CALL
static CFDataRef receive(CFMessagePortRef,SInt32,CFDataRef data,void *){
    @autoreleasepool {
        const char *reply="ERROR: malformed menu command.\n";
        CFIndex length=data?CFDataGetLength(data):0;
        if(length>=2){
            const char *bytes=(const char *)CFDataGetBytePtr(data),*end=bytes+length;
            const char *separator=(const char *)memchr(bytes,0,length);
            if(separator && separator<end-1 && memchr(separator+1,0,end-separator-1)==end-1)
                reply=MAK4_MENU_CONTROL_CALL(bytes,separator+1);
        }
        if(!reply)reply="ERROR: menu runtime returned no reply.\n";
        return CFDataCreate(nullptr,(const UInt8 *)reply,strlen(reply));
    }
}
__attribute__((constructor)) static void listen(){
    Dl_info image{};
    if(!dladdr((void *)&listen,&image) || !image.dli_fname)return;
    CFStringRef name=portName(image.dli_fname,getpid());
    CFMessagePortRef port=CFMessagePortCreateLocal(nullptr,name,receive,nullptr,nullptr);CFRelease(name);
    if(!port)return; // The controller retains the native API path for restricted owners.
    CFRunLoopSourceRef source=CFMessagePortCreateRunLoopSource(nullptr,port,0);
    CFRunLoopAddSource(CFRunLoopGetMain(),source,kCFRunLoopCommonModes);
    CFRelease(source);CFRelease(port);
}
#endif
}
