#pragma once
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>
#include <dlfcn.h>
#include <unistd.h>
#include "remote.h"

namespace remoteSurface {
inline NSString *channel(NSString *name){return mak4_remote_channel(name.UTF8String);}
inline NSString *encode(id value){return mak4_remote_encode(value);}
inline id decode(NSString *text){return mak4_remote_decode(text);}
inline void publish(NSString *kind,NSString *message){mak4_remote_publish(kind.UTF8String,message);}
inline void announce(NSString *object){mak4_remote_announce(object);}
inline uint32_t context(NSWindow *window){return mak4_remote_context(window);}
inline NSString *ownPort(){return mak4_remote_own_port();}
inline bool command(NSString *name,const char *verb,NSString *argument){return mak4_remote_command(name,verb,argument);}
inline bool layout(NSString *name,NSArray *frames){return command(name,"remote-layout",encode(frames));}
}
