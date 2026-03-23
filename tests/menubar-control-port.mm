#import <Foundation/Foundation.h>
#include <string>
#include <cstdio>
static unsigned calls;
static const char *command(const char *verb,const char *argument){
    static std::string reply;
    ++calls;
    reply=std::string(NSThread.isMainThread?"main":"worker")+" "+std::to_string(calls)+" "+verb+" "+argument;
    return reply.c_str();
}
#define MAK4_MENU_CONTROL_CALL command
#include "../src/menubar/control-port.hpp"
int main(int argc,char **argv){@autoreleasepool{
    if(argc==2 && !strcmp(argv[1],"serve")){
        puts("ready");fflush(stdout);[NSRunLoop.currentRunLoop run];return 0;
    }
    if(argc!=5)return 2;
    try{
        std::string reply;
        if(!menuControl::send(argv[0],atoi(argv[1]),argv[2],argv[3],reply))return 3;
        if(reply!=argv[4]){fprintf(stderr,"unexpected response: %s\n",reply.c_str());return 4;}
        return 0;
    }catch(const std::exception &error){fprintf(stderr,"%s\n",error.what());return 1;}
}}
