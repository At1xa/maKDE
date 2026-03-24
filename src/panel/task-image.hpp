#pragma once
#include "../dock/frame.hpp"
#include <tuple>
namespace oxygenTask {
enum class State { Launcher,Normal,Focus,Minimized,Attention };
// Task.qml and code/tools.js (Plasma 6.4.6): prefer directional state/hover
// prefixes, fall back to generic prefixes, then the non-hovered state.
class Theme {
 oxygenPanel::Assets assets;
 using Key=std::tuple<std::string,double,double,double>;
 std::map<Key,CGImageRef> images;
 bool exists(const std::string &p)const{return assets.find(p+"-center");}
public:
 explicit Theme(const std::string &directory):assets(directory){}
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
  if(found!=images.end())return CGImageRetain(found->second);
  auto rendered=oxygenPanel::renderFrame(assets,p,w,h,scale);
  if(images.size()>=32)clear();images[key]=rendered;return CGImageRetain(rendered);
 }
 void clear(){for(auto &entry:images)CGImageRelease(entry.second);images.clear();}
 size_t cached()const{return images.size();}
};
}
