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
static void queueWork(unsigned n){
    std::lock_guard<std::mutex> guard(lock);
    for(unsigned i=0;i<n;++i)jobs.push_back({"absent-fixture-entry",64,0});
    addWorkers();wake.notify_all();
}
int main(){
    check::that(!installed && workerCount==0,"Loading a disabled preview runtime creates no workers or Finder hooks in the fixture");
    startWorkers();
    bool idleEmpty=waitCount(0);
    gate=dispatch_semaphore_create(0);
    poolFixture=objc_allocateClassPair(objc_getClass("NSObject"),"MAK4PreviewWorkerPoolFixture",0);
    class_addMethod(object_getClass((id)poolFixture),sel_registerName("new"),(IMP)heldPool,"@@:");objc_registerClassPair(poolFixture);
    bool serial=true,capped=true;
    for(unsigned want=1;want<=4;++want){
        queueWork(1);
        serial&=waitCount(want) && waitEntered(want);
    }
    queueWork(1);
    capped=workerCount==4;
    bool nonblocking=false;
    std::atomic<bool> stopReturned{false};
    std::thread stopper([&]{stopWorkers();stopReturned=true;});
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    while(!stopReturned && std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(1));
    nonblocking=stopReturned;
    for(unsigned i=0;i<4;++i)dispatch_semaphore_signal(gate);
    stopper.join();
    bool retired=waitCount(0);
    {
        std::lock_guard<std::mutex> guard(lock);
        jobs.clear();
    }
    bool restarted=true;
    for(unsigned cycle=0;cycle<3;++cycle){
        startWorkers();restarted&=waitCount(0);
        stopWorkers();restarted&=waitCount(0);
    }
    check::that(idleEmpty,"Starting with no queued work creates no workers");
    check::that(serial,"Workers grow one per queued job, so a single job uses a serial path");
    check::that(capped,"The pool never exceeds four workers");
    check::that(nonblocking,"Stopping returns while workers are still inside a slow operation");
    check::that(restarted && retired,"Stopping retires idle workers and an empty restart stays idle");
    dispatch_release(gate);
    return check::finish("Folder worker lifecycle");
}
