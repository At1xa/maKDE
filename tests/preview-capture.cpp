#include "../src/preview.hpp"
#include "check.hpp"
#include <thread>
#include <atomic>
#include <new>

static std::atomic<bool> rejectBuffer{false};
void *operator new(size_t size){
    if(rejectBuffer && size>=65536)throw std::bad_alloc();
    if(void *value=malloc(size?size:1))return value;
    throw std::bad_alloc();
}
void operator delete(void *value)noexcept{free(value);}
void *operator new[](size_t size){return ::operator new(size);}
void operator delete[](void *value)noexcept{::operator delete(value);}

static volatile sig_atomic_t interruptions;
static void interrupted(int){++interruptions;}

int main(int argc,char **argv){
    if(argc>1){
        if(!strcmp(argv[1],"--closed-streams")){
            int report=fcntl(STDOUT_FILENO,F_DUPFD,100);
            close(STDIN_FILENO);close(STDOUT_FILENO);close(STDERR_FILENO);
            auto nested=preview::capture({argv[0],"--binary"});
            bool valid=nested.size()==256 && nested.front()==0 && nested.back()==255;
            if(valid)write(report,"OK",2);close(report);return valid?0:1;
        }
        if(!strcmp(argv[1],"--descriptor")){
            if(fcntl(atoi(argv[2]),F_GETFD)>=0)return 7;
            return write(STDOUT_FILENO,"closed",6)==6?0:1;
        }
        if(!strcmp(argv[1],"--fail")){write(STDOUT_FILENO,"partial",7);return 7;}
        bool delayed=!strcmp(argv[1],"--delayed"),cleanup=!strcmp(argv[1],"--cleanup");
        if(delayed)usleep(150000);
        size_t remaining=!strcmp(argv[1],"--limit")?(64u<<20):!strcmp(argv[1],"--binary") || delayed || cleanup?256:SIZE_MAX;
        unsigned char bytes[65536];for(size_t i=0;i<sizeof bytes;++i)bytes[i]=(unsigned char)i;
        while(remaining){
            ssize_t count=write(STDOUT_FILENO,bytes,std::min(remaining,sizeof bytes));
            if(count<0 && errno==EINTR)continue;
            if(count<=0)return 1;
            remaining-=size_t(count);
        }
        if(cleanup){close(STDOUT_FILENO);usleep(150000);}
        return 0;
    }
    alarm(15);
    std::string executable=fs::canonical(argv[0]);
    auto binary=preview::capture({executable,"--binary"});bool exact=binary.size()==256;
    for(size_t i=0;i<binary.size();++i)exact&=binary[i]==(unsigned char)i;
    check::that(exact,"Subprocess capture preserves binary stdout byte for byte");
    auto nested=preview::capture({executable,"--closed-streams"});
    check::that(std::string(nested.begin(),nested.end())=="OK","Capture configures child streams even when the caller has closed stdin, stdout and stderr");
    struct sigaction action{},previous{};action.sa_handler=interrupted;sigemptyset(&action.sa_mask);
    sigaction(SIGUSR1,&action,&previous);
    bool retried=true;
    for(const char *mode:{"--delayed","--cleanup"}){
        interruptions=0;pid_t parent=getpid();
        std::thread signaler([parent]{usleep(50000);kill(parent,SIGUSR1);});
        auto output=preview::capture({executable,mode});signaler.join();
        retried&=output.size()==256 && interruptions>0;
    }
    sigaction(SIGUSR1,&previous,nullptr);
    check::that(retried,"Signals interrupting output reads or child cleanup do not lose valid output");
    int base=open("/dev/null",O_RDONLY),descriptor=fcntl(base,F_DUPFD,200);close(base);
    auto isolated=preview::capture({executable,"--descriptor",std::to_string(descriptor)});close(descriptor);
    check::that(descriptor>=200 && std::string(isolated.begin(),isolated.end())=="closed","Subprocesses inherit only explicitly configured descriptors");
    check::that(preview::capture({executable,"--fail"}).empty() && preview::capture({"/nonexistent/mak4-capture"}).empty() && preview::capture({}).empty(),"Failed and invalid commands return no partial output");
    {auto limit=preview::capture({executable,"--limit"});check::that(limit.size()==(64u<<20),"Valid output at the 64 MiB limit is preserved");}
    check::that(preview::capture({executable,"--flood"}).empty(),"An output flood is terminated and reaped without blocking at the pipe limit");
    int availableBefore=dup(STDIN_FILENO);close(availableBefore);
    bool failedAllocation=false;rejectBuffer=true;
    try{(void)preview::capture({executable,"--flood"});}catch(const std::bad_alloc &){failedAllocation=true;}
    rejectBuffer=false;
    check::that(failedAllocation,"The fixture rejects output-buffer growth without applying system memory pressure");
    int availableAfter=dup(STDIN_FILENO);close(availableAfter);
    check::that(availableBefore>=0 && availableAfter==availableBefore,"Output-buffer allocation failure releases the capture pipe descriptor");
    int status=0;errno=0;
    check::that(waitpid(-1,&status,WNOHANG)==-1 && errno==ECHILD,"Capture leaves no running children or zombies");
    alarm(0);return check::finish("Preview subprocess capture");
}
