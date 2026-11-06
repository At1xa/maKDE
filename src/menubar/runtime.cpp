#include "../iconcache.hpp"
#include <dispatch/dispatch.h>
#include "server-skylight.hpp"
#include "server-outputs.hpp"
#include "kawase.h"
#include "window-drag.h"
#include "server-channel.h"
#include "../inject/calls.h"
#include "server-tracking.hpp"
extern "C" void *objc_autoreleasePoolPush(void);
extern "C" void objc_autoreleasePoolPop(void *);
namespace {
// A kawase.c call: its report into out, its refusal thrown.
template<class Call> void kawase(std::ostream &out,Call call){
 char *text=nullptr;size_t size=0;FILE *f=open_memstream(&text,&size);
 need(f,"Cannot buffer the blur report");
 const char *error=call(f);fclose(f);
 if(text){out<<text;free(text);}
 if(error)throw std::runtime_error(error);
}
int retired(){
 if(mak4_kawase_hooked()||mak4_window_drag_installed())return 0;
 mak4_kawase_destroy();return 1;
}
int execute(const std::string &command,const char *path,std::ostream &out){
 need(!mak4_server_channel_closed(),"WindowServer runtime is retiring");
 (void)path;
 const std::string &cmd=command;
 if(cmd=="retire"){
  if(serverOutputs::gated())serverOutputs::restore(out);
  mak4_window_drag_remove(serverOutputs::patch);
  kawase(out,[](FILE *f){return mak4_kawase_remove(serverOutputs::patch,f);});
  need(mak4_server_channel_retire(retired),"Cannot schedule WindowServer runtime retirement");
  out<<"PASS: WindowServer runtime retiring after outstanding calls.\n";return 0;
 }
 // "outputs-retire R G B BAR": the panel's background, 0-255 sRGB, and its top
 // strip in points for fullscreen companions (0 keeps Apple's bar).
 if(cmd.rfind("outputs-retire ",0)==0){
  std::istringstream words(cmd.substr(15));int r,g,b,bar;
  need(bool(words>>r>>g>>b>>bar)&&r>=0&&r<256&&g>=0&&g<256&&b>=0&&b<256&&bar>=0&&bar<=256,
   "outputs-retire takes the panel background as R G B, 0-255, and its top strip, 0-256 pt");
  const char *error=mak4_window_drag_install(skylight::slide(),bar,serverOutputs::patch);
  if(error)throw std::runtime_error(error);
  const float background[3]={r/255.0f,g/255.0f,b/255.0f};
  try{serverOutputs::retire(background,bar,out);}catch(...){mak4_window_drag_remove(serverOutputs::patch);throw;}
  return 0;
 }
 if(cmd=="outputs-restore"){serverOutputs::restore(out);mak4_window_drag_remove(serverOutputs::patch);return 0;}
 if(cmd=="outputs-status"){serverOutputs::report(out);out<<"Window drag exclusion "<<(mak4_window_drag_installed()?"installed":"native")<<", "<<mak4_window_drag_calls()<<" rectangle(s).\n";return 0;}
 if(cmd=="outputs-trace"){serverOutputs::trace(out);return 0;}
 if(cmd=="track-status"){serverTracking::report(out);return 0;}
 // KWin's blur for every blurred backdrop (kawase.c).
 // "kawase-on|kawase-passive [STRENGTH SATURATION NOISE]": KWin's Effect-blur settings, its defaults without.
 if(cmd.rfind("kawase-on",0)==0||cmd.rfind("kawase-passive",0)==0){
  std::istringstream words(cmd);std::string verb;Mak4KawaseSettings settings{15,150,5};words>>verb;
  if(verb!="kawase-on"&&verb!="kawase-passive")throw std::runtime_error("Unknown command: "+cmd);
  int strength,saturation,noise;if(words>>strength>>saturation>>noise)settings={strength,saturation,noise};
  int mode=verb=="kawase-on"?MAK4_KAWASE_ACTIVE:MAK4_KAWASE_PASSIVE;
  kawase(out,[&](FILE *f){return mak4_kawase_install(serverOutputs::patch,mode,&settings,f);});return 0;
 }
 if(cmd=="kawase-off"){kawase(out,[](FILE *f){return mak4_kawase_remove(serverOutputs::patch,f);});return 0;}
 if(cmd=="kawase-status"){kawase(out,[](FILE *f){mak4_kawase_report(f);return (const char *)nullptr;});return 0;}
 if(cmd=="kawase-trace"){kawase(out,[](FILE *f){mak4_kawase_trace(f);return (const char *)nullptr;});return 0;}
 throw std::runtime_error("Unknown command: "+cmd);
}
}
extern "C" int menubar_run(const char *command,const char *path,const char *report){
 std::ostringstream out;int rc=1;void *pool=objc_autoreleasePoolPush();
 try{rc=execute(command,path,out);}catch(const std::exception &e){out<<"ERROR: "<<e.what()<<"\n";}catch(...){out<<"ERROR: unexpected exception\n";}
 objc_autoreleasePoolPop(pool);
 // Written whole, then renamed: mak4-windowserver may be polling for the report.
 auto part=std::string(report)+".part";std::ofstream(part)<<out.str();rename(part.c_str(),report);return rc;
}
namespace {
const bool listening=(mak4_server_channel_listen(menubar_run),true);
}
