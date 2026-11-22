#include <mach/mach.h>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <chrono>
#include <cstring>
#include <thread>
#include <stdexcept>
#include <signal.h>
#include "../src/inject/api.h"
int main(int argc,char **argv) {
    if ((argc!=3 && argc!=4) || task_set_exc_guard_behavior(mach_task_self(),TASK_EXC_GUARD_MP_DELIVER|TASK_EXC_GUARD_MP_FATAL)!=KERN_SUCCESS) return 2;
    try {
        if(argc==4 && (!strcmp(argv[3],"--offer") || !strcmp(argv[3],"--offer-timeout") || !strcmp(argv[3],"--offer-exit"))) {
            bool exiting=!strcmp(argv[3],"--offer-exit");
            bool timeout=exiting || !strcmp(argv[3],"--offer-timeout");
            task_t task=MACH_PORT_NULL;
            mach_port_t offered=MACH_PORT_NULL,local=MACH_PORT_NULL;
            mach_msg_type_name_t disposition=0;
            int owned=0;
            auto require=[](bool value){if(!value)throw std::runtime_error("offered-right ownership failed");};
            require(task_for_pid(mach_task_self(),atoi(argv[1]),&task)==KERN_SUCCESS);
            require(mach_port_allocate(task,MACH_PORT_RIGHT_RECEIVE,&offered)==KERN_SUCCESS);
            require(mach_port_extract_right(task,offered,MACH_MSG_TYPE_MAKE_SEND,&local,&disposition)==KERN_SUCCESS);
            require(mach_port_insert_right(task,offered,local,MACH_MSG_TYPE_COPY_SEND)==KERN_SUCCESS);
            bool rejected=false;
            owned=-1;
            {
                char err[512] = "";
                std::string arg = std::to_string(offered);
                if (mak4_inject_run_with_right(atoi(argv[1])+1, argv[2], "bind", arg.c_str(), "", "mak4_offer_probe", task, offered, &owned, nullptr, 0, err, sizeof err) != 0)
                    rejected=true;
            }
            require(rejected && !owned);
            mach_port_urefs_t references=0;
            require(mach_port_get_refs(task,offered,MACH_PORT_RIGHT_SEND,&references)==KERN_SUCCESS && references==1);
            auto started=std::chrono::steady_clock::now();
            std::string reply;
            bool timedout=false;
            std::thread killer;
            if(exiting)killer=std::thread([&]{std::this_thread::sleep_for(std::chrono::milliseconds(100));kill(atoi(argv[1]),SIGTERM);});
            {
                char rbuf[512] = "";
                char err[512] = "";
                std::string arg = std::to_string(offered);
                if (mak4_inject_run_with_right(atoi(argv[1]), argv[2], timeout?"timeout":"bind", arg.c_str(), "", "mak4_offer_probe", task, offered, &owned, rbuf, sizeof rbuf, err, sizeof err) == 0) {
                    reply = rbuf;
                } else {
                    if (!timeout) throw std::runtime_error(err[0] ? err : "runWithRight failed");
                    timedout = exiting || std::string(err).find("load timed out") != std::string::npos;
                }
            }
            if(killer.joinable())killer.join();
            require(owned && (timeout?timedout:reply.rfind("PASS:",0)==0));
            if(exiting){
                require(std::chrono::steady_clock::now()-started<std::chrono::seconds(2));
                require(mach_port_deallocate(mach_task_self(),local)==KERN_SUCCESS);
                require(mach_port_deallocate(mach_task_self(),task)==KERN_SUCCESS);
                puts("PASS: target exit ends unconfirmed-worker cleanup promptly");return 0;
            }
            if(!timeout)require(std::chrono::steady_clock::now()-started<std::chrono::milliseconds(500));
            require(mach_port_get_refs(task,offered,MACH_PORT_RIGHT_SEND,&references)==KERN_SUCCESS && references==(timeout?1u:2u));
            char effect[4096]={0};
            if(timeout){
                const char *slash=strrchr(argv[2],'/');require(slash);
                snprintf(effect,sizeof effect,"%.*s/marker.effect",(int)(slash-argv[2]),argv[2]);
                FILE *file=fopen(effect,"r");char text[32]={0};require(file);
                require(fread(text,1,sizeof(text)-1,file)==4 && !strcmp(text,"late"));fclose(file);
                file=fopen(effect,"w");require(file);fputs("restored",file);fclose(file);
            }
            auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
            do {
                require(std::chrono::steady_clock::now()<deadline);
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                require(mach_port_get_refs(task,offered,MACH_PORT_RIGHT_SEND,&references)==KERN_SUCCESS);
            } while(references==2);
            require(references==1);
            if(timeout){
                FILE *file=fopen(effect,"r");char text[32]={0};require(file);
                require(fread(text,1,sizeof(text)-1,file)==8 && !strcmp(text,"restored"));fclose(file);
            }
            require(mach_port_deallocate(task,offered)==KERN_SUCCESS);
            require(mach_port_mod_refs(task,offered,MACH_PORT_RIGHT_RECEIVE,-1)==KERN_SUCCESS);
            require(mach_port_deallocate(mach_task_self(),local)==KERN_SUCCESS);
            require(mach_port_deallocate(mach_task_self(),task)==KERN_SUCCESS);
            puts(timeout?"PASS: timed-out call returned only after worker exit and offered-reference cleanup":"PASS: injected completion released only the offered reference after delayed teardown");
            return 0;
        }
        for (int i=0;i<64;++i) {
            char err[512] = "";
            if (mak4_inject_run(atoi(argv[1]), argv[2], "", "", "", "", "mak4_buttons_call", 0, nullptr, 0, err, sizeof err) != 0)
                throw std::runtime_error(err[0] ? err : "injection failed");
        }
        return 0;
    } catch (const std::exception &error) { fprintf(stderr,"%s\n",error.what()); return 1; }
}
