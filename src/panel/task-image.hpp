#pragma once
#include "../dock/frame.hpp"
#include <tuple>
#include <cmath>
#include <cstdint>
#include <ImageIO/ImageIO.h>
#include "icon-highlight.hpp"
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
 using Key=std::tuple<std::string,double,double,double>;
 struct Cached { CGImageRef image; uint64_t used; };
 std::map<Key,Cached> images;
 uint64_t use=0;
 bool exists(const std::string &p)const{return assets.find(p+"-center");}
public:
 explicit Theme(const std::string &directory):assets(directory),directory(directory){}
 ~Theme(){clear();}
 Theme(const Theme&)=delete;Theme&operator=(const Theme&)=delete;
 std::string prefix(bool top,State state,bool hover)const{
  const std::string base=state==State::Launcher?"":state==State::Focus?"focus":state==State::Minimized?"minimized":state==State::Attention?"attention":"normal";
  const std::string edge=top?"north-":"south-";
  std::vector<std::string> candidates;
  auto add=[&](const std::string &p){candidates.push_back(edge+p);candidates.push_back(p);};
  if(hover){add((base.empty()?"launcher":base)+"-hover");if(!base.empty())add("hover");}
  add(base);
  for(auto &p:candidates)if(exists(p))return p;
  return {}; // Oxygen has no launcher frame until hover.
 }
 oxygenPanel::Margins margins(bool top)const{
  auto p=prefix(top,State::Normal,false);auto found=assets.margins.find(p);
  need(found!=assets.margins.end(),"Missing Oxygen task margins");return found->second;
 }
 CGImageRef image(bool top,State state,bool hover,double w,double h,double scale){
  auto p=prefix(top,state,hover);if(p.empty())return nullptr;
  Key key{p,w,h,scale};auto found=images.find(key);
  if(found!=images.end()){found->second.used=++use;return CGImageRetain(found->second.image);}
  auto rendered=exact(p,w,h,scale);
  if(!rendered)rendered=oxygenPanel::renderFrame(assets,p,w,h,scale);
  if(images.size()>=32){
   auto oldest=images.begin();
   for(auto entry=images.begin();entry!=images.end();++entry)if(entry->second.used<oldest->second.used)oldest=entry;
   CGImageRelease(oldest->second.image);images.erase(oldest);
  }
  images[key]={rendered,++use};return CGImageRetain(rendered);
 }
 void clear(){for(auto &entry:images)CGImageRelease(entry.second.image);images.clear();use=0;}
 size_t cached()const{return images.size();}
};
}
