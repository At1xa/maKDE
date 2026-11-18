#include "frame.hpp"
#include "background-layers.h"
#include "port.hpp"
#include "../inject/calls.h"
#include "menubar-fade.h"
#include "frame-gate.h"
#include "minimize-target.h"
#include "server-handoff.h"
#include <dispatch/dispatch.h>
#include <memory>
#include <atomic>
namespace {
struct State {id floor=nil,layer=nil;CGImageRef image=nullptr;CGRect frame=CGRectNull;int orientation=-1;double scale=0;bool exact=true;};
std::unique_ptr<oxygenPanel::Assets> assets;
State state;
std::string assetPath;
IMP originalLayout=nullptr;Method layoutMethod=nullptr;std::string lastError;dispatch_source_t settleTimer=nullptr;
std::atomic<bool> displayChanged{true};
CGDirectDisplayID display=0;
void displayReconfigured(CGDirectDisplayID,CGDisplayChangeSummaryFlags,void*){displayChanged=true;}
id field(id o,const char*n){auto v=class_getInstanceVariable(object_getClass(o),n);need(v,std::string("Unsupported Dock field: ")+n);return object_getIvar(o,v);}
id findFloor(bool required=true){
 auto tx=msg(cls("DOCKInstallTransaction"),"new");auto rows=msg(tx,"dockContents");id floor=nil;
 for(unsigned long i=0;i<msg<unsigned long>(rows,"count");i++){
  auto row=msg(rows,"objectAtIndex:",i);if(text(msg(row,"objectForKey:",str("type")))!="finder")continue;
  auto tile=msg(tx,"tileForIdentifer:",msg<int>(msg(row,"objectForKey:",str("id")),"intValue"));
  need(tile&&text(msg(tile,"bundleIdentifier"))=="com.apple.finder","Finder identity mismatch");
  auto layer=msg(tile,"layer");while(msg(layer,"superlayer"))layer=msg(layer,"superlayer");
  auto children=msg(layer,"sublayers");for(unsigned long j=0;j<msg<unsigned long>(children,"count");j++){
   auto child=msg(children,"objectAtIndex:",j);if(std::string(class_getName(object_getClass(child)))=="Dock.FloorLayer"&&text(msg(child,"name"))=="floor")floor=child;
  }
 }
 msg<void>(tx,"release");if(required)need(floor,"Could not identify the live Dock floor");return floor;
}
const char *sideOf(int orientation){return orientation==0?"south":orientation==1?"west":"east";}
// An exact render costs ~8ms of Dock main-thread time, and the Dock lays out every
// frame while its length animates (an app launching or quitting). Meanwhile the GPU
// stretches the last exact image as a nine-slice (corners fixed, borders and center
// stretched), and one exact render follows once the geometry has been still a moment.
void paint(){
 auto side=std::string(sideOf(state.orientation));double w=state.frame.size.width,h=state.frame.size.height;
 auto image=oxygenPanel::render(*assets,side,w,h,state.scale);
 double x=std::max(assets->at(side+"-left").w,assets->at(side+"-right").w),y=std::max(assets->at(side+"-top").h,assets->at(side+"-bottom").h);
 msg<void>(state.layer,"setContentsScale:",state.scale);msg<void>(state.layer,"setContents:",(id)image);
 msg<void>(state.layer,"setContentsCenter:",CGRectMake(x/w,y/h,1-2*x/w,1-2*y/h));
 if(state.image)CGImageRelease(state.image);state.image=image;state.exact=true;
}
void fail(const std::exception&e){lastError=e.what();if(state.layer)msg<void>(state.layer,"removeFromSuperlayer");mak4_background_restore();}
void settle(){
 if(!assets||!state.layer||state.exact)return;
 msg<void>(cls("CATransaction"),"begin");msg<void>(cls("CATransaction"),"setDisableActions:",true);
 try{paint();}catch(...){msg<void>(cls("CATransaction"),"commit");throw;}
 msg<void>(cls("CATransaction"),"commit");
}
void settleLater(){
 if(!settleTimer){
  settleTimer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,dispatch_get_main_queue());
  dispatch_source_set_event_handler(settleTimer,^{try{settle();}catch(const std::exception&e){fail(e);}});
  dispatch_resume(settleTimer);
 }
 // Reset a single timer instead of queuing one main-thread block per animation frame.
 dispatch_source_set_timer(settleTimer,dispatch_time(DISPATCH_TIME_NOW,150*NSEC_PER_MSEC),DISPATCH_TIME_FOREVER,10*NSEC_PER_MSEC);
}
void update(){
 auto material=field(state.floor,"_materialLayer");auto frame=msg<CGRect>(material,"frame");int orientation=msg<int>(state.floor,"orientation");
 need(orientation>=0&&orientation<=2,"Unsupported Dock orientation");
 double scale=state.scale;auto currentDisplay=CGMainDisplayID();
 if(displayChanged.exchange(false)||currentDisplay!=display||!scale){
  auto mode=CGDisplayCopyDisplayMode(currentDisplay);need(mode,"Cannot read display mode");
  scale=double(CGDisplayModeGetPixelWidth(mode))/CGDisplayModeGetWidth(mode);CGDisplayModeRelease(mode);display=currentDisplay;
 }
 bool moved=!CGRectEqualToRect(frame,state.frame),restyled=orientation!=state.orientation||scale!=state.scale;
 msg<void>(cls("CATransaction"),"begin");msg<void>(cls("CATransaction"),"setDisableActions:",true);
 try{
  if(moved||restyled){msg<void>(state.layer,"setFrame:",frame);state.frame=frame;state.orientation=orientation;state.scale=scale;}
  if(restyled||!state.image)paint();
  else if(moved){state.exact=false;settleLater();}
  unsigned slot=0;
  for(auto name:{"_materialLayer","_shadowLayer","_innerRimLayer","_rim","_captureOnlyLayer"})mak4_background_detach(slot++,field(state.floor,name));
  // An appearance change rebuilds the floor's sublayers, dropping ours; put it back underneath.
  if(msg(state.layer,"superlayer")!=state.floor){msg<void>(state.layer,"removeFromSuperlayer");msg<void>(state.floor,"insertSublayer:atIndex:",state.layer,0u);}
 }catch(...){msg<void>(cls("CATransaction"),"commit");throw;}
 msg<void>(cls("CATransaction"),"commit");
}
void attachFloor(id floor){
 state.floor=msg(floor,"retain");state.layer=msg(msg(cls("CALayer"),"layer"),"retain");
 msg<void>(state.layer,"setName:",str("oxygen-panel-background"));msg<void>(floor,"insertSublayer:atIndex:",state.layer,0u);
}
// The Dock's layout runs this hook inside the image's call group (calls.h).
void layout(id self,SEL cmd){
 dispatch_group_enter(mak4_calls());
 struct Leave{~Leave(){dispatch_group_leave(mak4_calls());}}leave;
 ((void(*)(id,SEL))originalLayout)(self,cmd);
 if(!assets)return;
 try{if(!state.floor && text(msg(self,"name"))=="floor")attachFloor(self);if(self==state.floor)update();}catch(const std::exception&e){fail(e);}
}
void restore(){
 if(settleTimer){dispatch_source_cancel(settleTimer);dispatch_release(settleTimer);settleTimer=nullptr;}
 CGDisplayRemoveReconfigurationCallback(displayReconfigured,nullptr);displayChanged=true;
 if(layoutMethod&&originalLayout){need(method_getImplementation(layoutMethod)==(IMP)layout,"Another plug-in replaced the layout hook; refusing to overwrite it");method_setImplementation(layoutMethod,originalLayout);layoutMethod=nullptr;originalLayout=nullptr;}
 if(state.layer){msg<void>(state.layer,"removeFromSuperlayer");msg<void>(state.layer,"release");}
 mak4_background_restore();
 if(state.floor)msg<void>(state.floor,"release");if(state.image)CGImageRelease(state.image);
 state=State{};assets.reset();assetPath.clear();lastError.clear();msg<void>(cls("CATransaction"),"flush");
}
void verify(){
 need(assets&&state.layer&&state.image,"No active Oxygen background in this Dock process");need(lastError.empty(),lastError);
 settle();
 need(findFloor()==state.floor,"Dock recreated its floor; apply again");
 need(msg(state.layer,"superlayer")==state.floor,"Oxygen layer was detached");
 need(!msg<bool>(state.layer,"isHidden"),"Oxygen layer is hidden");
 need(msg(state.layer,"contents")==(id)state.image,"Background image was replaced");
 need(CGRectEqualToRect(msg<CGRect>(state.layer,"frame"),msg<CGRect>(field(state.floor,"_materialLayer"),"frame")),"Background no longer follows Dock geometry");
 need(mak4_background_detached(),"Stock background returned to the layer tree");
 need(layoutMethod&&method_getImplementation(layoutMethod)==(IMP)layout,"Layout hook no longer active");
}
}
static bool unloadPending;
// args: COMMAND [ASSET_DIR]
void runtime::handle(const std::vector<std::string>&args,std::ostringstream&out){
 need(args.size()==2||(args.size()==1&&args[0]=="server-status"),"usage: COMMAND ASSET_DIR");
 unloadPending=false;
 std::string cmd=args[0];if(cmd=="toggle")cmd=assets?"restore":"set";
 // The KDE panel follows the Dock's Mission Control fade of the menu bar (menubar-fade.hpp).
 // The panel replaces the Dock's tiles: the Dock's own frames stop (frame-gate.c).
 if(cmd=="frames-retire"){const char *error=nullptr;if(dock_frames_retire(&error))throw std::runtime_error(error);out<<"PASS: Dock production retired.\n";return;}
 if(cmd=="frames-restore"){dock_frames_restore();need(!dock_frames_retired()&&!mak4_minimize_active(),"Cannot restore Dock retirement hooks");out<<"PASS: Dock production restored.\n";return;}
 if(cmd=="frames-status"){out<<(dock_frames_retired()?"PASS: Dock production retired":"ERROR: Dock production active")<<", held="<<dock_frames_held()<<", minimized="<<dock_frames_refused()<<", tiles="<<dock_frames_tiles()<<", regions="<<dock_frames_regions()<<", rectangles="<<dock_frames_rectangles()<<"; "<<mak4_minimize_status()<<".\n";return;}
 // Apps reach mak4-dockd on the Dock server port while the panel runs (server-handoff.c).
 if(cmd=="server-handoff"){char line[256];if(mak4_dock_server_handoff(args[1].c_str(),line,sizeof line))throw std::runtime_error(std::string(line+7,strcspn(line+7,"\n")));out<<line;return;}
 if(cmd=="server-status"){char line[256];mak4_dock_server_status(line,sizeof line);out<<line;return;}
 if(cmd=="fade-on"){if(!mak4_menubar_fade_install()){throw std::runtime_error(mak4_menubar_fade_error());}out<<"PASS: panel follows the Dock's menu-bar fade.\n";return;}
 if(cmd=="fade-off"){mak4_menubar_fade_restore();out<<"PASS: panel fade released.\n";return;}
 if(cmd=="fade-status"){struct mak4_menubar_fade_stats s;mak4_menubar_fade_stats(&s);out<<(s.active?"PASS: panel follows the Dock's menu-bar fade":"ERROR: panel fade not installed")<<", fades="<<s.fades<<", clears="<<s.clears<<", applied="<<s.applied
  <<", alpha="<<s.last_alpha<<", minAlpha="<<s.min_alpha<<", windows="<<s.windows<<".\n";return;}
 if(cmd=="set"){
  if(assets&&assetPath==args[1]&&layoutMethod&&method_getImplementation(layoutMethod)==(IMP)layout){
   // Already on: a quick check, or a full re-apply when the Dock rebuilt something.
   bool ok=!state.floor;
   if(state.floor)try{update();verify();ok=true;}catch(const std::exception&){}
   if(ok){out<<"PASS: Oxygen Dock background already applied.\n";return;}
  }
  auto prepared=std::make_unique<oxygenPanel::Assets>(args[1]);auto floor=findFloor(false);
  if(assets)restore();assets=std::move(prepared);assetPath=args[1];
  try{need(CGDisplayRegisterReconfigurationCallback(displayReconfigured,nullptr)==kCGErrorSuccess,"Cannot watch display changes");layoutMethod=class_getInstanceMethod((Class)cls("Dock.FloorLayer"),sel_registerName("layoutSublayers"));need(layoutMethod,"Missing layout method");originalLayout=method_setImplementation(layoutMethod,(IMP)layout);
   if(floor){attachFloor(floor);update();msg<void>(cls("CATransaction"),"flush");verify();}
  }catch(...){restore();throw;}

 }else if(cmd=="restore"){if(!assets){out<<"PASS: Dock background was not themed.\n";return;}restore();out<<"PASS: original Dock background restored; layout hook removed.\n";}
 else if(cmd=="test-layout"){
  verify();auto oldBounds=msg<CGRect>(state.floor,"frame");auto oldFrame=state.frame;auto grown=oldBounds;grown.size.width+=64;
  float tileSize=msg<float>(msg(cls("NSUserDefaults"),"standardUserDefaults"),"floatForKey:",str("tilesize"));need(tileSize>0,"Missing Dock tile size");
  msg<void>(cls("CATransaction"),"begin");msg<void>(cls("CATransaction"),"setDisableActions:",true);
  try{msg<void>(state.floor,"updateFrame:tileSize:",grown,tileSize);msg<void>(state.floor,"layoutSublayers");verify();need(state.frame.size.width!=oldFrame.size.width,"Dock did not resize its material during test");
   out<<"PASS: live resize hook followed "<<oldFrame.size.width<<" -> "<<state.frame.size.width<<"pt and restored original dimensions.\n";
  }catch(...){msg<void>(state.floor,"updateFrame:tileSize:",oldBounds,tileSize);msg<void>(state.floor,"layoutSublayers");msg<void>(cls("CATransaction"),"commit");throw;}
  msg<void>(state.floor,"updateFrame:tileSize:",oldBounds,tileSize);msg<void>(state.floor,"layoutSublayers");msg<void>(cls("CATransaction"),"commit");verify();need(CGRectEqualToRect(state.frame,oldFrame),"Geometry restore failed");
 }else if(cmd=="verify"){
  need(bool(assets),"No active Oxygen background in this Dock process");
  if(state.layer)verify(); // a hidden, autohidden Dock has not laid its floor out yet: armed is a pass
 }else throw std::runtime_error("Unknown command");
 if(cmd=="set"&&!state.floor)out<<"PASS: Oxygen Dock background armed; the hidden Dock applies it when first shown.\n";
 else if(cmd=="verify"&&!state.layer)out<<"PASS: Oxygen Dock background armed; the hidden Dock applies it when first shown.\n";
 else if(cmd!="restore")out<<"PASS: Oxygen "<<sideOf(state.orientation)<<" frame "<<state.frame.size.width<<"x"<<state.frame.size.height<<"pt @"<<state.scale<<"x; original material, rim and shadow hidden; geometry hook active.\n";
}
// Released with nothing hooked, the image unloads itself (unload.h).
// A handed-off server right returns to this image's notify port: it stays resident until then, and the return retries the unload.
static int readyToUnload(){return !assets && !layoutMethod && !mak4_menubar_fade_active() && !dock_frames_retired() && !mak4_minimize_active() && !mak4_dock_server_away();}
static void retryUnload(){if(unloadPending&&readyToUnload()){unloadPending=false;mak4_dock_server_release();runtime::unload(mak4_calls(),readyToUnload);}}
void runtime::release(){dock_frames_restore();mak4_menubar_fade_restore();if(assets)restore();unloadPending=true;mak4_dock_server_on_return(retryUnload);retryUnload();}
