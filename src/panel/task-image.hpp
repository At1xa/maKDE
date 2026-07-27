#pragma once
#include "../dock/frame.hpp"
#include <cmath>
#include <cstdint>
#include <ImageIO/ImageIO.h>
#include "icon-highlight.hpp"
#include "task-theme.h"
namespace oxygenTask {
// kirigami primitives/shaders/icon.frag highlight (Icon.active, Task.qml binds
// it to task.highlighted with Icon's 0.7 amount): on premultiplied RGB,
// rgb = pow(rgb, 1/(2*max(0.25,amount*a)+0.5)). Zero amount is the identity.
// Like the shader, results are not clamped to alpha (additive over-brightening).
using kirigamiIcon::highlight;
enum class State { Launcher,Normal,Focus,Minimized,Attention };
// Task.qml and code/tools.js (Plasma 6.4.6): prefer directional state/hover
// prefixes, fall back to generic prefixes, then the non-hovered state.
class Theme {
 oxygenPanel::Assets assets;
 std::string directory;
 // Whole frames pre-rendered by tasks-export --frames with KSvg's own algorithm
 // (vector elements at their section sizes); integral task sizes only.
 CGImageRef exact(const std::string &prefix,double w,double h,double scale)const{
  if(w!=std::round(w) || h!=std::round(h))return nullptr;
  char name[512];snprintf(name,sizeof name,"%s/frames/%s-%gx%g@%g.png",directory.c_str(),prefix.c_str(),w,h,scale);
  CFURLRef url=CFURLCreateFromFileSystemRepresentation(nullptr,(const UInt8 *)name,strlen(name),false);
  CGImageSourceRef source=url?CGImageSourceCreateWithURL(url,nullptr):nullptr;if(url)CFRelease(url);
  CGImageRef image=source?CGImageSourceCreateImageAtIndex(source,0,nullptr):nullptr;if(source)CFRelease(source);
  return image;
 }
 mak4_task_theme *cache=nullptr;
 static int exists(void *context,const char *prefix){return static_cast<Theme *>(context)->assets.find(std::string(prefix)+"-center")!=nullptr;}
 static int fixedMargins(void *context,const char *prefix,mak4_task_margins *out){
  auto &assets=static_cast<Theme *>(context)->assets;auto found=assets.margins.find(prefix);
  if(found==assets.margins.end())return 0;auto m=found->second;*out={m.left,m.top,m.right,m.bottom};return 1;
 }
 static CGImageRef render(void *context,const char *prefix,double w,double h,double scale){
  auto &theme=*static_cast<Theme *>(context);auto image=theme.exact(prefix,w,h,scale);
  return image?image:oxygenPanel::renderFrame(theme.assets,prefix,w,h,scale);
 }
public:
 explicit Theme(const std::string &directory):assets(directory),directory(directory){mak4_task_theme_source source{this,exists,fixedMargins,render};cache=mak4_task_theme_create(&source);need(cache,"Cannot prepare task theme cache");}
 ~Theme(){mak4_task_theme_destroy(cache);}
 Theme(const Theme&)=delete;Theme&operator=(const Theme&)=delete;
 std::string prefix(bool top,State state,bool hover)const{
  return mak4_task_theme_prefix(cache,top,unsigned(state),hover);
 }
 oxygenPanel::Margins margins(bool top)const{
  mak4_task_margins m;need(mak4_task_theme_margins(cache,top,&m),"Missing Oxygen task margins");return {m.left,m.top,m.right,m.bottom};
 }
 CGImageRef image(bool top,State state,bool hover,double w,double h,double scale){
  return mak4_task_theme_image(cache,top,unsigned(state),hover,w,h,scale);
 }
 void clear(){mak4_task_theme_clear(cache);}
 size_t cached()const{return mak4_task_theme_cached(cache);}
};
}
