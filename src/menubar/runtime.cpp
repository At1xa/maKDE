// Loaded into WindowServer. Draws Oxygen's top-panel frame inside Apple's own menu
// bar layer tree (SLMenuBarOnScreenRootLayer), directly above SLMenuBarBackdropLayer
// and below the selection pills, menu titles and status items.
#include "../dock/frame.hpp"
#include <IOSurface/IOSurfaceRef.h>
#include <dispatch/dispatch.h>
#include <memory>
#include <atomic>
#include <pthread.h>
#include <tuple>
#include "server-height.hpp"
#include "server-outputs.hpp"
#include "server-kawase.hpp"
#include "server-tracking.hpp"
#include "server-input.hpp"
extern "C" void *objc_autoreleasePoolPush(void);
extern "C" void objc_autoreleasePoolPop(void *);
namespace {
const char *panelName = "oxygen-menubar-panel";
struct Bar {id root=nil,backdrop=nil,panel=nil;Class rootClass=nullptr,backdropClass=nullptr;bool backdropHidden=false;float backdropOpacity=1;CGImageRef image=nullptr;CGSize size{};double scale=0;};
std::unique_ptr<oxygenPanel::Assets> assets;
std::vector<Bar> bars;
using PanelKey=std::tuple<double,double,double>;
std::map<PanelKey,CGImageRef> panelImages;
CGImageRef panelImage(CGSize size,double scale){
 auto key=PanelKey{size.width,size.height,scale};auto found=panelImages.find(key);
 if(found!=panelImages.end())return CGImageRetain(found->second);
 auto image=oxygenPanel::render(*assets,"north",size.width,size.height,scale,oxygenPanel::BottomBorder);
 // Common display/Space dimensions share one bitmap. A retired size can remain
 // warm, but no more than eight variants are retained by the cache itself.
 if(panelImages.size()>=8){auto old=panelImages.begin();CGImageRelease(old->second);panelImages.erase(old);}
 panelImages.emplace(key,image);return CGImageRetain(image);
}
std::atomic<bool> hideMaterial{true};
// Integrated panel: the frontmost app's Global Menu replaces Apple's title group
// (app titles, Apple logo, title shadow). Native titles keep their IOSurface;
// this stops compositing them, it is not native UI shutdown. Native opacity is 1.
std::atomic<bool> hideTitles{false};
std::string assetPath;
void scheduleReattach();
void watchLayers(Bar &b);
void unwatchLayers(Bar &b);
void startWatching();
void stopWatching();
void rebindBackdrop(Bar &b);
std::string name(id layer){return text(msg(layer,"name"));}
id child(id layer,const std::string &wanted){
 auto children=msg(layer,"sublayers");
 for(unsigned long i=0;i<msg<unsigned long>(children,"count");i++){auto c=msg(children,"objectAtIndex:",i);if(name(c)==wanted)return c;}
 return nil;
}
void collect(id layer,std::vector<id>&out,int depth=0){
 if(name(layer)=="SLMenuBarOnScreenRootLayer"){out.push_back(layer);return;}
 if(depth>40)return;
 auto children=msg(layer,"sublayers");
 for(unsigned long i=0;i<msg<unsigned long>(children,"count");i++)collect(msg(children,"objectAtIndex:",i),out,depth+1);
}
std::vector<id> roots(){
 std::vector<id> out;auto all=msg(cls("CAContext"),"allContexts");
 for(unsigned long i=0;i<msg<unsigned long>(all,"count");i++){auto l=msg(msg(all,"objectAtIndex:",i),"layer");if(l)collect(l,out);}
 return out;
}
// Device pixels per point of this bar, from the IOSurface WindowServer renders the titles into.
double scaleOf(id root,CGSize size){
 for(auto n:{"SLMenuBarBackdropLayer"}){
  auto l=child(root,n);if(!l)continue;auto c=msg(l,"contents");
  if(c&&CFGetTypeID((CFTypeRef)c)==IOSurfaceGetTypeID()){double s=IOSurfaceGetWidth((IOSurfaceRef)c)/size.width;if(s==1||s==2)return s;}
 }
 auto group=child(root,"SLMenuBarTextGroupLayer");auto t=group?child(group,"SLMenuBarTextLayer"):nil;auto c=t?msg(t,"contents"):nil;
 if(c&&CFGetTypeID((CFTypeRef)c)==IOSurfaceGetTypeID()){double s=IOSurfaceGetHeight((IOSurfaceRef)c)/size.height;if(s==1||s==2)return s;}
 double s=msg<double>(root,"contentsScale");need(s==1||s==2,"Cannot determine menu bar scale");return s;
}
void titleOpacity(id root,bool hidden){
 auto group=child(root,"SLMenuBarTextGroupLayer");if(!group)return;
 float want=hidden?0.0f:1.0f;if(msg<float>(group,"opacity")!=want)msg<void>(group,"setOpacity:",want);
}
void update(Bar &b){
 rebindBackdrop(b);
 // Native rebuilds may remove or reorder our child. Keep it immediately above
 // the current backdrop, preserving Apple's foreground/selection layer order.
 auto sub=msg(b.root,"sublayers");
 if(msg(b.panel,"superlayer")!=b.root || msg<unsigned long>(sub,"indexOfObject:",b.panel)!=msg<unsigned long>(sub,"indexOfObject:",b.backdrop)+1)
  msg<void>(b.root,"insertSublayer:above:",b.panel,b.backdrop);
 auto size=msg<CGRect>(b.root,"bounds").size;double scale=scaleOf(b.root,size);
 if(size.width!=b.size.width||size.height!=b.size.height||scale!=b.scale){
  // Plasma disables the panel borders that touch the screen edge: a full-width top panel keeps only its bottom border.
  auto image=panelImage(size,scale);
  msg<void>(b.panel,"setContents:",(id)image);if(b.image)CGImageRelease(b.image);b.image=image;b.size=size;b.scale=scale;
 }
 msg<void>(b.panel,"setFrame:",CGRectMake(0,0,size.width,size.height));msg<void>(b.panel,"setContentsScale:",scale);
 msg<void>(b.panel,"setHidden:",false);
 // WindowServer un-hides the material itself (e.g. when the active app changes) but
 // leaves its opacity alone, so the material is made transparent rather than hidden.
 if(hideMaterial)msg<void>(b.backdrop,"setOpacity:",0.0f);
 titleOpacity(b.root,hideTitles);
}
void attach(id root){
 auto backdrop=child(root,"SLMenuBarBackdropLayer");need(backdrop,"Menu bar without SLMenuBarBackdropLayer");
 need(!child(root,panelName),"A previous Oxygen panel is still attached; restart WindowServer by logging out");
 Bar b;b.root=msg(root,"retain");b.backdrop=msg(backdrop,"retain");b.backdropHidden=msg<bool>(backdrop,"isHidden");b.backdropOpacity=msg<float>(backdrop,"opacity");
 b.panel=msg(msg(cls("CALayer"),"layer"),"retain");msg<void>(b.panel,"setName:",str(panelName));
 msg<void>(b.panel,"setAnchorPoint:",CGPointMake(0,0));
 msg<void>(root,"insertSublayer:above:",b.panel,backdrop);
 bars.push_back(b);watchLayers(bars.back());update(bars.back());
}
void begin(){msg<void>(cls("CATransaction"),"begin");msg<void>(cls("CATransaction"),"setDisableActions:",true);}
void commit(){msg<void>(cls("CATransaction"),"commit");msg<void>(cls("CATransaction"),"flush");}
void restore(){
 stopWatching();
 for(auto &b:bars){
  unwatchLayers(b);
  titleOpacity(b.root,false);
  msg<void>(b.backdrop,"setHidden:",b.backdropHidden);msg<void>(b.backdrop,"setOpacity:",b.backdropOpacity);msg<void>(b.panel,"removeFromSuperlayer");
  msg<void>(b.panel,"release");msg<void>(b.backdrop,"release");msg<void>(b.root,"release");if(b.image)CGImageRelease(b.image);
 }
 bars.clear();for(auto &[key,image]:panelImages){(void)key;CGImageRelease(image);}panelImages.clear();assets.reset();assetPath.clear();
}
void verify(std::ostream &out){
 need(assets&&!bars.empty(),"No Oxygen menu bar in this WindowServer");
 auto live=roots();
 for(auto r:live)need(std::any_of(bars.begin(),bars.end(),[&](auto&b){return b.root==r;}),"WindowServer built a new menu bar; apply again");
 for(auto &b:bars){
  need(msg(b.panel,"superlayer")==b.root,"Oxygen panel was detached");
  need(!msg<bool>(b.panel,"isHidden"),"Oxygen panel is hidden");
  need(msg(b.panel,"contents")==(id)b.image,"Panel image was replaced");
  auto size=msg<CGRect>(b.root,"bounds").size;need(size.width==b.size.width&&size.height==b.size.height,"Panel no longer matches the menu bar size");
  auto sub=msg(b.root,"sublayers");unsigned long pi=msg<unsigned long>(sub,"indexOfObject:",b.panel),bi=msg<unsigned long>(sub,"indexOfObject:",b.backdrop);
  need(pi==bi+1,"Panel is not directly above Apple's backdrop");
  if(hideMaterial)need(msg<float>(b.backdrop,"opacity")==0,"Apple's menu bar material became visible");
  if(auto group=child(b.root,"SLMenuBarTextGroupLayer"))need(msg<float>(group,"opacity")==(hideTitles?0.0f:1.0f),"Native title visibility does not match the requested state");
 }
 out<<"PASS: Oxygen north frame on "<<bars.size()<<" menu bar(s), "<<bars[0].size.width<<"x"<<bars[0].size.height<<"pt @"<<bars[0].scale<<"x; directly above Apple's backdrop"<<(hideMaterial?" (hidden)":"")<<", below "<<(hideTitles?"hidden native titles (integrated panel)":"titles")<<" and status items.\n";
}
void dumpLayer(std::ostream &out,id l,int depth){
 auto r=msg<CGRect>(l,"frame");auto c=msg(l,"contents");
 out<<std::string(depth*2,' ')<<object_getClassName(l)<<" "<<(name(l).empty()?"-":name(l))<<" "<<r.origin.x<<","<<r.origin.y<<" "<<r.size.width<<"x"<<r.size.height
    <<" hidden="<<msg<bool>(l,"isHidden")<<" opacity="<<msg<float>(l,"opacity")<<" contents="<<(c?object_getClassName(c):"-");
 if(c&&CFGetTypeID((CFTypeRef)c)==IOSurfaceGetTypeID())out<<" "<<IOSurfaceGetWidth((IOSurfaceRef)c)<<"x"<<IOSurfaceGetHeight((IOSurfaceRef)c);
 out<<"\n";auto children=msg(l,"sublayers");
 for(unsigned long i=0;i<msg<unsigned long>(children,"count");i++)dumpLayer(out,msg(children,"objectAtIndex:",i),depth+1);
}
// Rebuilds follow CoreAnimation layer creation and display events. Existing
// bars update from their own geometry setters; their backdrops clamp opacity.
// No timer scans CAContext trees while the machine is idle.
void reattach(){
 if(!assets)return;
 void *pool=objc_autoreleasePoolPush();
 try{
  auto live=roots();
  begin();
  try{
   if(!live.empty()) // don't churn while WindowServer rebuilds everything
    for(auto it=bars.begin();it!=bars.end();){
     if(std::find(live.begin(),live.end(),it->root)==live.end()){
      unwatchLayers(*it);titleOpacity(it->root,false);
      msg<void>(it->backdrop,"setHidden:",it->backdropHidden);msg<void>(it->backdrop,"setOpacity:",it->backdropOpacity);
      msg<void>(it->panel,"removeFromSuperlayer");
      msg<void>(it->panel,"release");msg<void>(it->backdrop,"release");msg<void>(it->root,"release");
      if(it->image)CGImageRelease(it->image);
      it=bars.erase(it);
     }else{
      ++it;
     }
    }
   for(auto r:live)
    if(std::none_of(bars.begin(),bars.end(),[&](auto&b){return b.root==r;})&&!child(r,panelName))
     attach(r);
   for(auto &b:bars)update(b);
  }catch(...){commit();throw;}
  commit();
 }catch(...){}
 objc_autoreleasePoolPop(pool);
}
bool refreshQueued=false,updating=false;
std::atomic<bool> watching{false};
Method nameMethod=nullptr;
IMP originalName=nullptr;
std::map<Class,Class> rootClasses,backdropClasses;
void scheduleReattach(){
 if(!assets||refreshQueued)return;
 refreshQueued=true;
 dispatch_async(dispatch_get_main_queue(),^{refreshQueued=false;reattach();});
}
void named(id self,SEL selector,id value){
 ((void(*)(id,SEL,id))originalName)(self,selector,value);
 if(watching&&value&&(msg<bool>(value,"isEqualToString:",(id)CFSTR("SLMenuBarOnScreenRootLayer")) || msg<bool>(value,"isEqualToString:",(id)CFSTR("SLMenuBarBackdropLayer"))))
  dispatch_async(dispatch_get_main_queue(),^{scheduleReattach();});
}
void sublayers(id self,SEL selector,id value){
 auto original=class_getSuperclass(object_getClass(self));
 while(original&&method_getImplementation(class_getInstanceMethod(original,selector))==(IMP)sublayers)original=class_getSuperclass(original);
 ((void(*)(id,SEL,id))method_getImplementation(class_getInstanceMethod(original,selector)))(self,selector,value);
 if(watching)dispatch_async(dispatch_get_main_queue(),^{scheduleReattach();});
}
void resized(id self,SEL selector,CGRect bounds){
 auto original=class_getSuperclass(object_getClass(self));
 while(original&&method_getImplementation(class_getInstanceMethod(original,selector))==(IMP)resized)original=class_getSuperclass(original);
 ((void(*)(id,SEL,CGRect))method_getImplementation(class_getInstanceMethod(original,selector)))(self,selector,bounds);
 if(!pthread_main_np()){dispatch_async(dispatch_get_main_queue(),^{scheduleReattach();});return;}
 if(updating||!assets)return;
 for(auto &bar:bars)if(bar.root==self){
  if(bounds.size.width==bar.size.width&&bounds.size.height==bar.size.height)return;
  updating=true;
  msg<void>(cls("CATransaction"),"begin");msg<void>(cls("CATransaction"),"setDisableActions:",true);
  try{if(bounds.size.width>0&&bounds.size.height>0)update(bar);}catch(...){}
  msg<void>(cls("CATransaction"),"commit");updating=false;break;
 }
}
void opacity(id self,SEL selector,float value){
 if(watching&&hideMaterial){
  value=0;
  if(msg<float>(self,"opacity")==0)return;
 }
 auto original=class_getSuperclass(object_getClass(self));
 while(original&&method_getImplementation(class_getInstanceMethod(original,selector))==(IMP)opacity)original=class_getSuperclass(original);
 ((void(*)(id,SEL,float))method_getImplementation(class_getInstanceMethod(original,selector)))(self,selector,value);
}
void backdropContents(id self,SEL selector,id value){
 auto original=class_getSuperclass(object_getClass(self));
 while(original&&method_getImplementation(class_getInstanceMethod(original,selector))==(IMP)backdropContents)original=class_getSuperclass(original);
 ((void(*)(id,SEL,id))method_getImplementation(class_getInstanceMethod(original,selector)))(self,selector,value);
 if(!pthread_main_np()){dispatch_async(dispatch_get_main_queue(),^{scheduleReattach();});return;}
 if(!assets||!value||CFGetTypeID((CFTypeRef)value)!=IOSurfaceGetTypeID())return;
 for(auto &bar:bars)if(bar.backdrop==self){
  if(IOSurfaceGetWidth((IOSurfaceRef)value)!=bar.size.width*bar.scale)scheduleReattach();
  break;
 }
}
Class watchedClass(Class original,bool root){
 auto &classes=root?rootClasses:backdropClasses;
 auto found=classes.find(original);if(found!=classes.end())return found->second;
 char name[128];snprintf(name,sizeof name,"MAK4MenuBar_%s_%llx_%llx",root?"Root":"Backdrop",(unsigned long long)(uintptr_t)original,(unsigned long long)(uintptr_t)&watchedClass);
 auto replacement=objc_allocateClassPair(original,name,0);need(replacement,"Cannot create menu-bar layer class");
 auto selector=sel_registerName(root?"setBounds:":"setOpacity:");auto method=class_getInstanceMethod(original,selector);
 need(method,"Menu-bar layer lacks geometry/opacity setter");
 class_addMethod(replacement,selector,root?(IMP)resized:(IMP)opacity,method_getTypeEncoding(method));
 if(root){
  auto setter=sel_registerName("setSublayers:");auto layers=class_getInstanceMethod(original,setter);
  need(layers&&!strcmp(method_getTypeEncoding(layers),"v24@0:8@16"),"Unexpected menu-bar sublayers setter ABI");
  class_addMethod(replacement,setter,(IMP)sublayers,method_getTypeEncoding(layers));
 }
 if(!root){
  auto contents=sel_registerName("setContents:");auto setter=class_getInstanceMethod(original,contents);
  need(setter,"Menu-bar backdrop lacks contents setter");
  class_addMethod(replacement,contents,(IMP)backdropContents,method_getTypeEncoding(setter));
 }
 objc_registerClassPair(replacement);classes[original]=replacement;return replacement;
}
void watchLayers(Bar &b){
 b.rootClass=object_getClass(b.root);b.backdropClass=object_getClass(b.backdrop);
 auto root=watchedClass(b.rootClass,true),backdrop=watchedClass(b.backdropClass,false);
 object_setClass(b.root,root);object_setClass(b.backdrop,backdrop);
}
void rebindBackdrop(Bar &b){
 auto current=child(b.root,"SLMenuBarBackdropLayer");need(current,"Menu bar without SLMenuBarBackdropLayer");
 if(current==b.backdrop)return;
 // A retained retired backdrop must regain its own class and material state.
 if(b.backdropClass&&object_getClass(b.backdrop)==backdropClasses[b.backdropClass])object_setClass(b.backdrop,b.backdropClass);
 msg<void>(b.backdrop,"setHidden:",b.backdropHidden);msg<void>(b.backdrop,"setOpacity:",b.backdropOpacity);
 msg<void>(b.backdrop,"release");
 b.backdrop=msg(current,"retain");b.backdropClass=object_getClass(current);
 b.backdropHidden=msg<bool>(current,"isHidden");b.backdropOpacity=msg<float>(current,"opacity");
 object_setClass(current,watchedClass(b.backdropClass,false));
}
void unwatchLayers(Bar &b){
 if(b.rootClass&&object_getClass(b.root)==rootClasses[b.rootClass])object_setClass(b.root,b.rootClass);
 if(b.backdropClass&&object_getClass(b.backdrop)==backdropClasses[b.backdropClass])object_setClass(b.backdrop,b.backdropClass);
}
void displayChanged(CGDirectDisplayID,CGDisplayChangeSummaryFlags flags,void*){
 if(flags&kCGDisplayBeginConfigurationFlag)return;
 dispatch_async(dispatch_get_main_queue(),^{scheduleReattach();});
}
void startWatching(){
 if(watching)return;
 nameMethod=class_getInstanceMethod(objc_getClass("CALayer"),sel_registerName("setName:"));
 need(nameMethod,"CALayer lacks setName:");
 originalName=method_setImplementation(nameMethod,(IMP)named);
 auto result=CGDisplayRegisterReconfigurationCallback(displayChanged,nullptr);
 if(result!=kCGErrorSuccess){method_setImplementation(nameMethod,originalName);throw std::runtime_error("Cannot watch menu-bar display changes");}
 watching=true;
}
void stopWatching(){
 if(!watching)return;
 watching=false;
 if(method_getImplementation(nameMethod)==(IMP)named)method_setImplementation(nameMethod,originalName);
 CGDisplayRemoveReconfigurationCallback(displayChanged,nullptr);
}
int execute(const std::string &command,const char *path,std::ostream &out){
 std::string cmd=command=="toggle"?(assets?"restore":"set"):command;
 if(cmd=="dump"){for(auto r:roots())dumpLayer(out,r,0);return 0;}
 // "height N ID...": WindowServer's own menu-bar height (server-height.hpp) on the
 // listed CGDirectDisplayIDs; independent of the layer styling.
 if(cmd.rfind("height ",0)==0){
  std::istringstream words(cmd.substr(7));int height=0;words>>height;
  std::vector<CGDirectDisplayID> ids;for(uint32_t id;words>>id;)ids.push_back(id);
  serverHeight::set(height,std::move(ids),out);return 0;
 }
 if(cmd=="height-restore"){serverHeight::restore(out);return 0;}
 // WindowServer's native menu-bar outputs (server-outputs.hpp); independent of
 // the layer styling, which has no outputs to attach to while they are retired.
 // Styling attaches to native outputs; retiring them under it would let it re-attach on restore.
 // "outputs-retire R G B": the panel's background, 0-255 sRGB.
 if(cmd.rfind("outputs-retire ",0)==0){
  need(!assets,"Menu-bar styling is active; turn menu-bar background off first");
  std::istringstream words(cmd.substr(15));int r,g,b;
  need(bool(words>>r>>g>>b)&&r>=0&&r<256&&g>=0&&g<256&&b>=0&&b<256,"outputs-retire takes the panel background as R G B, 0-255");
  const float background[3]={r/255.0f,g/255.0f,b/255.0f};serverOutputs::retire(background,out);return 0;
 }
 if(cmd=="outputs-restore"){serverOutputs::restore(out);return 0;}
 if(cmd=="outputs-status"){serverOutputs::report(out);return 0;}
 if(cmd=="outputs-trace"){serverOutputs::trace(out);return 0;}
 if(cmd=="track-status"){serverTracking::report(out);return 0;}
 // KWin's blur for every blurred backdrop (server-kawase.mm); independent of the layer styling.
 // "kawase-on|kawase-passive [STRENGTH SATURATION NOISE]": KWin's Effect-blur settings, its defaults without.
 if(cmd.rfind("kawase-on",0)==0||cmd.rfind("kawase-passive",0)==0){
  std::istringstream words(cmd);std::string verb;serverKawase::Settings settings;words>>verb;
  if(verb!="kawase-on"&&verb!="kawase-passive")throw std::runtime_error("Unknown command: "+cmd);
  int strength,saturation,noise;if(words>>strength>>saturation>>noise)settings={strength,saturation,noise};
  serverKawase::install(serverOutputs::patch,verb=="kawase-on"?serverKawase::Active:serverKawase::Passive,settings,out);return 0;
 }
 if(cmd=="kawase-off"){serverKawase::remove(serverOutputs::patch,out);return 0;}
 if(cmd=="kawase-status"){serverKawase::report(out);return 0;}
 if(cmd=="kawase-trace"){serverKawase::trace(out);return 0;}
 // Clicks for undrawn windows tagged as hosted (server-input.hpp).
 if(cmd=="input-on"){serverInput::install(serverOutputs::patch,out);return 0;}
 if(cmd=="input-off"){serverInput::remove(serverOutputs::patch,out);return 0;}
 if(cmd=="input-status"){serverInput::report(out);return 0;}
 // Styling and title suppression act on Apple's bar, which the panel's retirement removed.
 need(!serverOutputs::gated()||(cmd!="set"&&cmd!="set-over"&&cmd!="refresh"&&cmd!="titles-hide"&&cmd!="titles-show"),
  "Native menu-bar outputs are retired by the panel; menu-bar styling is unavailable");
 begin();
 try{
  if(cmd=="set"||cmd=="set-over"){
   // Repeated applies reuse decoded pieces and rendered panels when the same
   // live menu bars and style are still present.
   auto live=roots();
   bool same=assets&&assetPath==path&&hideMaterial==(cmd=="set")&&live.size()==bars.size();
   for(auto r:live)if(std::none_of(bars.begin(),bars.end(),[&](auto&b){return b.root==r;}))same=false;
   for(auto &b:bars)if(msg(b.panel,"superlayer")!=b.root||msg(b.panel,"contents")!=(id)b.image)same=false;
   if(same){for(auto &b:bars)update(b);}
   else {
   auto prepared=std::make_unique<oxygenPanel::Assets>(path);
   if(assets)restore();
   assets=std::move(prepared);assetPath=path;hideMaterial=cmd=="set";
   need(!live.empty(),"No menu bar layers found in WindowServer");
   try{for(auto r:live)attach(r);}catch(...){restore();throw;}
   }
  }else if(cmd=="restore"){hideTitles=false;if(assets)restore();out<<"PASS: Apple's menu bar restored.\n";}
  else if(cmd=="refresh"){need(bool(assets),"No Oxygen menu bar is active");for(auto &b:bars)update(b);}
  else if(cmd=="titles-hide"||cmd=="titles-show"){
   need(bool(assets),"No Oxygen menu bar is active");hideTitles=cmd=="titles-hide";
   for(auto &b:bars)titleOpacity(b.root,hideTitles);
  }
  else if(cmd!="verify")throw std::runtime_error("Unknown command: "+cmd);
 }catch(...){commit();throw;}
 commit();
 if(assets&&(cmd=="set"||cmd=="set-over"||cmd=="refresh")){
  try{startWatching();}catch(...){begin();restore();commit();throw;}
 }
 if(cmd!="restore")verify(out);
 return 0;
}
}
extern "C" int menubar_run(const char *command,const char *path,const char *report){
 std::ostringstream out;int rc=1;void *pool=objc_autoreleasePoolPush();
 try{rc=execute(command,path,out);}catch(const std::exception &e){out<<"ERROR: "<<e.what()<<"\n";}catch(...){out<<"ERROR: unexpected exception\n";}
 objc_autoreleasePoolPop(pool);
 // Written whole, then renamed: mak4-windowserver may be polling for the report.
 auto part=std::string(report)+".part";std::ofstream(part)<<out.str();rename(part.c_str(),report);return rc;
}
// Control channel established by native loading. WindowServer's sandbox
// won't register a Mach port, but it reads its own GPUBundles folder: root (mak4-windowserver) writes
// <dylib stem>.request there ("ID\nCOMMAND\nREPORT\n"); this runtime writes REPORT.ack on
// pickup and then REPORT, running layer mutations on the main thread.
namespace {
std::string requestPath,assetDir,lastId;
bool readRequest(std::string &id,std::string &command,std::string &report){
 std::ifstream in(requestPath);return std::getline(in,id)&&std::getline(in,command)&&std::getline(in,report);
}
void serve(){
 std::string id,command,report;
 if(!readRequest(id,command,report)||id==lastId)return;
 lastId=id;std::ofstream(report+".ack");
 dispatch_async(dispatch_get_main_queue(),^{menubar_run(command.c_str(),assetDir.c_str(),report.c_str());});
}
void listen(){
 Dl_info info;if(!dladdr((void*)&listen,&info)||!info.dli_fname)return;
 fs::path self(info.dli_fname);
 requestPath=(self.parent_path()/(self.stem().string()+".request")).string();assetDir=(self.parent_path()/"oxygen").string();
 std::string command,report;readRequest(lastId,command,report); // a request left from an earlier WindowServer is stale
 int fd=open(self.parent_path().c_str(),O_EVTONLY);if(fd<0)return; // the loader reports a missing channel
 auto queue=dispatch_queue_create("org.mak4.menubar",nullptr);
 auto source=dispatch_source_create(DISPATCH_SOURCE_TYPE_VNODE,fd,DISPATCH_VNODE_WRITE,queue);
 dispatch_source_set_event_handler(source,^{serve();});
 dispatch_resume(source); // lives as long as WindowServer
}
// A static initializer, not __attribute__((constructor)): those run before the strings above are constructed.
const bool listening=(listen(),true);
}
