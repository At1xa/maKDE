#include <sys/types.h>
#define main buttonsControllerMain
// Fixture pids are not processes: only the one named here has exited.
#define MAK4_BUTTONS_OWNER_EXITED
static pid_t exitedFixture;
static bool ownerExited(pid_t pid) { return pid == exitedFixture; }
#include "../src/buttons/controller.mm"
#undef main
#include "check.hpp"
#include <atomic>
#include <thread>

static std::atomic<unsigned> active{0},peak{0},calls{0},arguments{0};
namespace injection {
void forget(pid_t) {}
std::string run(pid_t pid,const std::string &,const std::string &command,const std::string &argument,const std::string &runtimeToken,const std::string &artworkToken,const std::string &,bool) {
    if(command=="set" ? argument=="fixture-assets" && runtimeToken=="fixture-runtime-token" && artworkToken=="fixture-artwork-token" : argument.empty() && runtimeToken.empty() && artworkToken.empty())++arguments;
    unsigned running=++active,previous=peak.load();
    while(previous<running && !peak.compare_exchange_weak(previous,running)) {}
    ++calls;std::this_thread::sleep_for(std::chrono::milliseconds(30));--active;
    if(pid==500003)throw std::runtime_error("fixture failure");
    return "PASS: fixture reply\n";
}
}
@interface ButtonAppFixture : NSRunningApplication
@property(nonatomic) pid_t fixturePid;
@end
@implementation ButtonAppFixture
- (pid_t)processIdentifier{return self.fixturePid;}
- (NSString *)localizedName{return [NSString stringWithFormat:@"Fixture%d",self.fixturePid];}
@end
int main(){@autoreleasepool{
    library="/fixture/buttons-controller-"+std::to_string(getpid())+".dylib";
    std::vector<NSRunningApplication *> apps;
    for(pid_t pid=500001;pid<=500004;++pid){ButtonAppFixture *app=[ButtonAppFixture new];app.fixturePid=pid;apps.push_back(app);}
    std::string report;
    unsigned failed=applyAll(apps,"verify",&report);
    check::that(calls==4 && peak>1,"Independent application commands run concurrently exactly once");
    check::that(failed==1 && report.find("fixture failure")!=std::string::npos,"One failed owner does not prevent other owners from completing");
    size_t position=0;bool ordered=true;
    for(pid_t pid=500001;pid<=500004;++pid){
        auto found=report.find("Fixture"+std::to_string(pid)+" [",position);
        if(found==std::string::npos){ordered=false;break;}position=found+1;
    }
    check::that(ordered,"Parallel command reports preserve application order");
    check::that(arguments==4,"Status commands carry no load-only arguments");
    assets="fixture-assets";libraryToken="fixture-runtime-token";assetsToken="fixture-artwork-token";
    bool lifecycle=true;
    for(const auto &command:{"set","restore"}){
        report.clear();calls=0;arguments=0;
        lifecycle&=applyAll(apps,command,&report)==1 && calls==4 && arguments==4;
    }
    check::that(lifecycle,"On and off preserve per-owner results and command arguments");
    report.clear();exitedFixture=500003;
    check::that(applyAll(apps,"set",&report)==0 && report.find("Fixture500003 [500003]: PASS: exited")!=std::string::npos,"An owner that quit during its command is not a failure");
    exitedFixture=0;
    report.clear();calls=0;
    check::that(applyAll({},"verify",&report)==0 && report.empty() && calls==0,"An empty application group performs no runtime calls");
    return check::finish("Window-button controller");
}}
