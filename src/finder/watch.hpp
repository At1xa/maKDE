#pragma once
#include <CoreServices/CoreServices.h>
#include <dispatch/dispatch.h>

namespace preview {
class FolderWatch {
    FSEventStreamRef stream=nullptr;
    dispatch_queue_t queue=nullptr;
public:
    FolderWatch()=default;
    FolderWatch(const FolderWatch&)=delete;FolderWatch&operator=(const FolderWatch&)=delete;
    ~FolderWatch(){stop();}
    bool active()const{return stream!=nullptr;}
    bool start(CFStringRef path,FSEventStreamCallback callback){
        if(stream)return true;
        const void *value=path;
        CFArrayRef paths=CFArrayCreate(nullptr,&value,1,&kCFTypeArrayCallBacks);
        stream=FSEventStreamCreate(nullptr,callback,nullptr,paths,kFSEventStreamEventIdSinceNow,0.3,kFSEventStreamCreateFlagNone);
        CFRelease(paths);
        if(!stream)return false;
        queue=dispatch_queue_create("org.mak4.folderpreview.watch",nullptr);
        FSEventStreamSetDispatchQueue(stream,queue);
        if(!FSEventStreamStart(stream)){stop();return false;}
        return true;
    }
    // drain, when given, completes after every callback already queued.
    void stop(dispatch_group_t drain=nullptr){
        if(stream){FSEventStreamStop(stream);FSEventStreamInvalidate(stream);FSEventStreamRelease(stream);stream=nullptr;}
        if(queue && drain)dispatch_group_async_f(drain,queue,nullptr,(dispatch_function_t)free);
        if(queue){dispatch_release(queue);queue=nullptr;}
    }
};
}
