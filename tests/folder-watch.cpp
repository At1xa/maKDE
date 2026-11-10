#include "../src/finder/watch.h"
#include "check.hpp"
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>
#include <cstdlib>

static std::atomic<unsigned> events{0};
static void changed(ConstFSEventStreamRef,void *,size_t count,void *,const FSEventStreamEventFlags *,const FSEventStreamEventId *){events+=(unsigned)count;}
int main(){
    char pattern[]="/tmp/mak4-folder-watch.XXXXXX";char *directory=mkdtemp(pattern);
    if(!directory)return 1;
    CFStringRef path=CFStringCreateWithCString(nullptr,directory,kCFStringEncodingUTF8);
    mak4_folder_watch watch{};bool delivered=true,stopped=true;
    for(unsigned cycle=0;cycle<3;++cycle){
        if(!mak4_folder_watch_start(&watch,path,changed)){delivered=false;break;}
        delivered&=mak4_folder_watch_active(&watch) && mak4_folder_watch_start(&watch,path,changed);
        unsigned before=events;
        std::ofstream(std::filesystem::path(directory)/("active-"+std::to_string(cycle)))<<cycle;
        auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        while(events==before && std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(10));
        delivered&=events>before;
        mak4_folder_watch_stop(&watch,nullptr);mak4_folder_watch_stop(&watch,nullptr);stopped&=!mak4_folder_watch_active(&watch);
        std::this_thread::sleep_for(std::chrono::milliseconds(350));before=events;
        std::ofstream(std::filesystem::path(directory)/("inactive-"+std::to_string(cycle)))<<cycle;
        std::this_thread::sleep_for(std::chrono::milliseconds(500));stopped&=events==before;
    }
    mak4_folder_watch_stop(&watch,nullptr);CFRelease(path);std::filesystem::remove_all(directory);
    check::that(delivered,"Folder event watching starts, delivers changes and restarts without duplicate subscriptions");
    check::that(stopped,"Stopped folder watchers release their subscription and receive no disk-change callbacks");
    return check::finish("Folder event lifecycle");
}
