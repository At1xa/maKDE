#pragma once
// Commands reach an already loaded runtime on its main loop, without another
// injected worker. Menu input and drawing remain entirely inside the owner.
#include <CoreFoundation/CoreFoundation.h>
#include <sys/types.h>
#include <stdexcept>
#include <string>
#include "control-client.h"

namespace menuControl {
// False means no endpoint exists. A delivery error is never silently replayed:
// a timed-out command might already have changed the runtime.
inline bool send(const std::string &path,pid_t pid,const std::string &command,const std::string &argument,std::string &reply){
    CFDataRef response=nullptr;
    int result=mak4_control_send_image(path.c_str(),pid,command.c_str(),argument.c_str(),&response);
    if(!result)return false;
    if(result<0){
        throw std::runtime_error("menu runtime delivery failed ("+std::to_string(result)+"); command was not replayed");
    }
    if(CFDataGetLength(response))reply.assign((const char *)CFDataGetBytePtr(response),CFDataGetLength(response));
    else reply.clear();
    CFRelease(response);
    return true;
}

}
