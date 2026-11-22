#import <AppKit/AppKit.h>
#include "../src/inject/api.h"
#include "../src/menubar/control-client.h"
#include <climits>
extern "C" char *sandbox_extension_issue_file(const char *,const char *,uint32_t);
static bool sendControl(const char *path,pid_t pid,const char *command,const std::string &argument,std::string &reply){
    CFDataRef response=nullptr;
    int result=mak4_control_send_image(path,pid,command,argument.c_str(),&response);
    if(!result)return false;
    if(result<0)throw std::runtime_error("menu runtime delivery failed ("+std::to_string(result)+"); command was not replayed");
    if(CFDataGetLength(response))reply.assign((const char *)CFDataGetBytePtr(response),CFDataGetLength(response));
    else reply.clear();
    CFRelease(response);
    return true;
}
int main(int argc,char **argv){@autoreleasepool{
    if(argc<4 || argc>5)return 2;
    char *end=nullptr;long pid=strtol(argv[1],&end,10);
    if(!*argv[1] || *end || pid<=0 || pid>INT_MAX)return 2;
    NSRunningApplication *app=[NSRunningApplication runningApplicationWithProcessIdentifier:(pid_t)pid];
    if(![app.bundleIdentifier isEqual:@"com.apple.controlcenter"]){fputs("Expected an explicit running Control Center PID\n",stderr);return 2;}
    try{
        std::string reply,arg=argc==5?argv[4]:"";
        if(!sendControl(argv[2],pid,argv[3],arg,reply)){
            char *issued=sandbox_extension_issue_file("com.apple.app-sandbox.read",argv[2],0);
            if(!issued)throw std::runtime_error("cannot issue scoped probe read extension");
            std::string token=issued;free(issued);
            char err[512] = "";
            if (mak4_inject_run(pid, argv[2], "", "", token.c_str(), "", "", 0, nullptr, 0, err, sizeof err) != 0)
                fprintf(stderr,"Probe loader: %s\n", err[0] ? err : "failed");
            if(!sendControl(argv[2],pid,argv[3],arg,reply))throw std::runtime_error("probe endpoint unavailable");
        }
        fputs(reply.c_str(),stdout);return reply.rfind("ERROR:",0)==0?1:0;
    }catch(const std::exception &error){fprintf(stderr,"%s\n",error.what());return 1;}
}}
