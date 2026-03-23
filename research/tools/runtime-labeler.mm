// Explicit PID only. Reuse the production injector and scoped sandbox read extension.
#import <Foundation/Foundation.h>
#include "../../src/inject/api.hpp"
#include <climits>
#include <cstdlib>
#include <cstdio>
#include <string>
#include <stdexcept>
extern "C" char *sandbox_extension_issue_file(const char *,const char *,uint32_t);
int main(int argc,char **argv){@autoreleasepool{
    if(argc!=5){fputs("usage: runtime-labeler PID DYLIB CLASS_SUBSTRING IMAGE_BASENAME\n",stderr);return 2;}
    char *end=nullptr;long pid=strtol(argv[1],&end,10);
    if(!*argv[1] || *end || pid<=0 || pid>INT_MAX){fputs("Invalid PID\n",stderr);return 2;}
    try{
        char *issued=sandbox_extension_issue_file("com.apple.app-sandbox.read",argv[2],0);
        if(!issued)throw std::runtime_error("Cannot issue research-library read extension");
        std::string token=issued;free(issued);
        auto response=injection::run((pid_t)pid,argv[2],argv[3],argv[4],token,"","mak4_runtime_labels_call");
        fputs(response.c_str(),stdout);
        return response.rfind("PASS:",0)==0?0:1;
    }catch(const std::exception &error){fprintf(stderr,"runtime-labeler: %s\n",error.what());return 1;}
}}
