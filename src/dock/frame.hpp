#pragma once
#include "../iconcache.hpp"
namespace oxygenPanel {
// solid: an opaque one-colour piece (the mask centers), filled instead of resampled
// from 1024x1024 on every render; the result is identical and half the render time.
// A solid piece keeps only its colour; its source bitmap is released.
// tile: a centre KSvg repeats at its natural size (hint-tile-center) instead of stretching.
struct Piece { CGImageRef image=nullptr; double w=0,h=0; bool solid=false; CGFloat rgba[4]{}; bool tile=false; };
inline void findSolid(Piece &p){
 auto px=imagePixels(p.image);if(px[3]!=255)return;
 for(size_t i=4;i<px.size();i+=4)if(memcmp(&px[i],&px[0],4))return;
 p.solid=true;for(int k=0;k<4;k++)p.rgba[k]=px[k]/255.0;
 CGImageRelease(p.image);p.image=nullptr;
}
// only: when set, loads just that side's pieces and masks (e.g. "north").
struct Margins { double left=0,top=0,right=0,bottom=0; };
struct Assets {
 std::map<std::string,Piece> pieces;
 std::map<std::string,Margins> margins; // KSvg fixed margins per prefix (north, thick, ...)
 std::map<std::string,Margins> insets; // KSvg hint-SIDE-inset per prefix, -1 where absent
 std::set<std::string> composed; // sides whose centre composes over the borders
 Assets(const fs::path &dir,const std::string &only={}){
  try {
  std::ifstream f(dir/"pieces.tsv");need(bool(f),"Missing Oxygen piece manifest");
  bool found=only.empty()||only=="shadow"; // shadow tiles are not a frame
  auto wanted=[&](const std::string &n){return only.empty()||n.rfind(only+"-",0)==0||n.rfind("mask-"+only+"-",0)==0;};
  bool compose=true;std::set<std::string> tiled;std::string name;while(f>>name){
   if(name=="tile"){std::string side;int flag;need(bool(f>>side>>flag),"Malformed tile hint");if(flag)tiled.insert(side);continue;}
   if(name=="insets"){std::string prefix;Margins m;need(bool(f>>prefix>>m.left>>m.top>>m.right>>m.bottom),"Malformed insets");insets[prefix]=m;continue;}if(name=="frame"){std::string side;int flag;f>>side>>flag;need(flag==0||flag==1,"Unsupported frame composition");compose=flag;if(flag)composed.insert(side);found|=side==only;continue;}
   if(name=="margins"){std::string prefix;Margins m;need(bool(f>>prefix>>m.left>>m.top>>m.right>>m.bottom),"Malformed margins");margins[prefix]=m;continue;}
   double w,h;need(bool(f>>w>>h),"Malformed manifest");need(name.find('/')==std::string::npos,"Invalid piece name");
   if(!wanted(name))continue;
   bool fractional=!compose;
   auto &p=pieces.emplace(name,Piece{loadImage(dir/(name+".png")),fractional?w:std::round(w),fractional?h:std::round(h)}).first->second;
   if(name.find("center")!=std::string::npos){
    auto side=name.rfind("mask-",0)==0?name.substr(5):name;side=side.substr(0,side.find('-'));
    p.tile=tiled.count(side)>0;
    findSolid(p);
   }
  }
  need(found,"Missing Oxygen frame: "+only);
  } catch(...) {
   for(auto &[name,p]:pieces)if(p.image)CGImageRelease(p.image);
   throw;
  }
 }
 ~Assets(){for(auto &[name,p]:pieces)if(p.image)CGImageRelease(p.image);}
 const Piece &at(const std::string &n)const{auto i=pieces.find(n);need(i!=pieces.end(),"Missing Oxygen piece: "+n);return i->second;}
 const Piece *find(const std::string &n)const{auto i=pieces.find(n);return i==pieces.end()?nullptr:&i->second;}
 Assets(const Assets&)=delete; Assets&operator=(const Assets&)=delete;
};
inline CGContextRef context(size_t w,size_t h){auto cs=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);auto c=CGBitmapContextCreate(nullptr,w,h,8,w*4,cs,kCGImageAlphaPremultipliedLast);CGColorSpaceRelease(cs);need(c,"Cannot allocate panel image");CGContextSetInterpolationQuality(c,kCGInterpolationHigh);return c;}
// KSvg::FrameSvg::EnabledBorders values. Plasma disables the borders where a panel
// touches the screen edge (PanelView::updateEnabledBorders).
enum Border:unsigned{TopBorder=1,BottomBorder=2,LeftBorder=4,RightBorder=8,AllBorders=15};
// FrameSvgPrivate: a disabled border has zero size and is not painted; a corner
// needs both of its borders. The center (compose-over-border) covers everything.
inline std::map<std::string,CGRect> layout(const Assets&a,const std::string&p,double w,double h,unsigned borders=AllBorders){
 double l=borders&LeftBorder?a.at(p+"-left").w:0,r=borders&RightBorder?a.at(p+"-right").w:0,t=borders&TopBorder?a.at(p+"-top").h:0,b=borders&BottomBorder?a.at(p+"-bottom").h:0;
 need(w>=l+r&&h>=t+b,"Panel too small for native Oxygen borders");
 std::map<std::string,CGRect> out{{"center",CGRectMake(l,t,w-l-r,h-t-b)}};
 if(t)out["top"]=CGRectMake(l,0,w-l-r,t);
 if(b)out["bottom"]=CGRectMake(l,h-b,w-l-r,b);
 if(l)out["left"]=CGRectMake(0,t,l,h-t-b);
 if(r)out["right"]=CGRectMake(w-r,t,r,h-t-b);
 if(t&&l)out["topleft"]=CGRectMake(0,0,l,t);
 if(t&&r)out["topright"]=CGRectMake(w-r,0,r,t);
 if(b&&l)out["bottomleft"]=CGRectMake(0,h-b,l,b);
 if(b&&r)out["bottomright"]=CGRectMake(w-r,h-b,r,b);
 return out;
}
inline void draw(CGContextRef c,CGImageRef image,CGRect top,double height,double scale){CGContextDrawImage(c,CGRectMake(top.origin.x*scale,(height-top.origin.y-top.size.height)*scale,top.size.width*scale,top.size.height*scale),image);}
// QPainter::drawTiledPixmap: whole tiles from the section's top-left, clipped to it.
inline void tile(CGContextRef c,const Piece &p,CGRect top,double height,double scale){
 need(p.w>0&&p.h>0,"Empty tiled piece");
 CGContextSaveGState(c);
 CGContextClipToRect(c,CGRectMake(top.origin.x*scale,(height-top.origin.y-top.size.height)*scale,top.size.width*scale,top.size.height*scale));
 for(double y=0;y<top.size.height;y+=p.h)
  for(double x=0;x<top.size.width;x+=p.w)
   draw(c,p.image,CGRectMake(top.origin.x+x,top.origin.y+y,p.w,p.h),height,scale);
 CGContextRestoreGState(c);
}
inline void draw(CGContextRef c,const Piece &p,CGRect top,double height,double scale){
 if(!p.solid)return p.tile?tile(c,p,top,height,scale):draw(c,p.image,top,height,scale);
 auto color=CGColorCreateSRGB(p.rgba[0],p.rgba[1],p.rgba[2],p.rgba[3]);CGContextSetFillColorWithColor(c,color);CGColorRelease(color);
 CGContextFillRect(c,CGRectMake(top.origin.x*scale,(height-top.origin.y-top.size.height)*scale,top.size.width*scale,top.size.height*scale));
}
// A theme may omit corner elements; KSvg paints nothing there. The exporter supplies a
// missing mask corner that the frame draws (export.cpp). Edges and centers stay required.
inline bool corner(const std::string &part){return part=="topleft"||part=="topright"||part=="bottomleft"||part=="bottomright";}
inline const Piece *piece(const Assets&a,const std::string&name,const std::string&part){return corner(part)?a.find(name):&a.at(name);}
template<class T,void(*Release)(T)> struct Owned {
 T value;
 explicit Owned(T value):value(value){}
 ~Owned(){if(value)Release(value);}
 operator T()const{return value;}
 Owned(const Owned&)=delete;Owned&operator=(const Owned&)=delete;
};
// The frame's mask (KSvg alphaMask: the mask- prefixed frame with the same borders). Plasma
// also restricts blur and background contrast to it (PanelView::updateMask).
inline CGImageRef renderMask(const Assets&a,const std::string&side,double w,double h,double scale,unsigned borders=AllBorders){
 need(std::isfinite(w)&&std::isfinite(h)&&w>0&&h>0&&w<=8192&&h<=8192&&(scale==1||scale==2),"Invalid panel geometry");
 size_t pw=std::lround(w*scale),ph=std::lround(h*scale);
 Owned<CGContextRef,CGContextRelease> mask(CGBitmapContextCreate(nullptr,pw,ph,8,pw,nullptr,kCGImageAlphaOnly));
 need(mask,"Cannot allocate panel mask");CGContextSetInterpolationQuality(mask,kCGInterpolationHigh);
 for(auto &[part,r]:layout(a,"mask-"+side,w,h,borders))if(auto p=piece(a,"mask-"+side+"-"+part,part))draw(mask,*p,r,h,scale);
 auto out=CGBitmapContextCreateImage(mask);need(out,"Cannot create panel mask");return out;
}
// KSvg's ordinary, unmasked FrameSvg path (widgets/tasks). The panel render()
// below keeps its compose-over-border behavior and the Assets ABI stays unchanged.
inline CGImageRef renderFrame(const Assets&a,const std::string&side,double w,double h,double scale,unsigned borders=AllBorders){
  need(std::isfinite(w)&&std::isfinite(h)&&w>0&&h>0&&w<=8192&&h<=8192&&(scale==1||scale==2),"Invalid frame geometry");
  Owned<CGContextRef,CGContextRelease> c(context(std::lround(w*scale),std::lround(h*scale)));
  auto sections=layout(a,side,w,h,borders);
  draw(c,a.at(side+"-center"),sections.at("center"),h,scale);
  // KSvg generateFrameBackground: center, rounded corners, then stretched
  // left/right/top/bottom. Non-composed frames keep CompositionMode_Source.
  CGContextSetBlendMode(c,kCGBlendModeCopy);
  for(auto part:{"topleft","topright","bottomleft","bottomright","left","right","top","bottom"}){
   auto found=sections.find(part);if(found==sections.end())continue;
   auto r=found->second;
   if(corner(part))r=CGRectMake(std::round(r.origin.x*scale)/scale,std::round(r.origin.y*scale)/scale,std::ceil(r.size.width*scale)/scale,std::ceil(r.size.height*scale)/scale);
   if(auto p=piece(a,side+"-"+part,part))draw(c,*p,r,h,scale);
  }
  auto out=CGBitmapContextCreateImage(c);need(out,"Cannot create Oxygen frame");return out;
}
inline CGImageRef render(const Assets&a,const std::string&side,double w,double h,double scale,unsigned borders=AllBorders){
 // Without hint-compose-over-border (Breeze) KSvg paints the ordinary frame.
 if(!a.composed.count(side))return renderFrame(a,side,w,h,scale,borders);
 Owned<CGImageRef,CGImageRelease> maskImage(renderMask(a,side,w,h,scale,borders));
 size_t pw=std::lround(w*scale),ph=std::lround(h*scale);
 Owned<CGContextRef,CGContextRelease> c(context(pw,ph));auto full=CGRectMake(0,0,w,h);
 CGContextSaveGState(c);CGContextClipToMask(c,CGRectMake(0,0,pw,ph),maskImage);
 draw(c,a.at(side+"-center"),full,h,scale);CGContextRestoreGState(c);
 for(auto &[part,r]:layout(a,side,w,h,borders))if(part!="center")if(auto p=piece(a,side+"-"+part,part))draw(c,*p,r,h,scale);
 auto out=CGBitmapContextCreateImage(c);need(out,"Cannot create panel image");return out;
}
inline void save(CGImageRef image,const fs::path&p){auto d=CGImageDestinationCreateWithURL((CFURLRef)url(p),CFSTR("public.png"),1,nullptr);need(d,"Cannot create output");CGImageDestinationAddImage(d,image,nullptr);need(CGImageDestinationFinalize(d),"PNG export failed");CFRelease(d);}
}
