#include <objc/runtime.h>
#include <cstring>
static Class poolFixture=nullptr;
static auto fixtureClass(const char *name)->decltype(objc_getClass(name)){
    if(!strcmp(name,"ISIconFactory"))return nullptr;
    if(!strcmp(name,"NSAutoreleasePool") && poolFixture)return poolFixture;
    return objc_getClass(name);
}
#define objc_getClass fixtureClass
#include "../src/finder/preview.cpp"
#undef objc_getClass
#include "check.hpp"

static bool waitCount(unsigned count){
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    while(workerCount!=count && std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return workerCount==count;
}
static dispatch_semaphore_t gate;
static std::atomic<unsigned> entered{0};
static id heldPool(id,SEL){++entered;dispatch_semaphore_wait(gate,DISPATCH_TIME_FOREVER);return nil;}
static bool waitEntered(unsigned count){
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    while(entered<count && std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return entered>=count;
}
int main(){
    check::that(!installed && workerCount==0,"Loading a disabled preview runtime creates no workers or Finder hooks in the fixture");
    bool started=true,restarted=true,stopped=true;
    for(unsigned cycle=0;cycle<3;++cycle){
        startWorkers();started&=waitCount(4);
        for(unsigned restart=0;restart<20;++restart){stopWorkers();startWorkers();restarted&=workerCount<=4;}
        stopWorkers();stopped&=waitCount(0);
    }
    check::that(started,"Enabling preview work starts four utility workers");
    check::that(restarted,"Rapid on/off cycles keep the worker pool bounded at four");
    check::that(stopped,"Disabling previews wakes and retires all idle workers");
    gate=dispatch_semaphore_create(0);
    poolFixture=objc_allocateClassPair(objc_getClass("NSObject"),"MAK4PreviewWorkerPoolFixture",0);
    class_addMethod(object_getClass((id)poolFixture),sel_registerName("new"),(IMP)heldPool,"@@:");objc_registerClassPair(poolFixture);
    startWorkers();
    {std::lock_guard<std::mutex> guard(lock);for(unsigned i=0;i<4;++i)jobs.push_back({"absent-fixture-entry",64,0});wake.notify_all();}
    bool busy=waitEntered(4);std::atomic<bool> stopReturned{false};
    std::thread stopper([&]{stopWorkers();stopReturned=true;});
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    while(!stopReturned && std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(1));
    bool nonblocking=stopReturned;
    if(nonblocking){startWorkers();restarted&=workerCount==4;}
    for(unsigned i=0;i<4;++i)dispatch_semaphore_signal(gate);
    stopper.join();stopWorkers();bool retired=waitCount(0);
    check::that(busy && nonblocking,"Stopping returns while all four workers are still inside a slow operation");
    check::that(restarted && retired,"A busy restart reuses existing workers and final stop retires them after completion");
    dispatch_release(gate);
    return check::finish("Folder worker lifecycle");
}
