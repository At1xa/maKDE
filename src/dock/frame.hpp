#pragma once
#include "../iconcache.hpp"
namespace oxygenPanel {
// solid: an opaque one-colour piece (the mask centers), filled instead of resampled
// from 1024x1024 on every render; the result is identical and half the render time.
struct Piece { CGImageRef image=nullptr; double w=0,h=0; bool solid=false; CGFloat rgba[4]{}; };
inline void findSolid(Piece &p){
 auto px=imagePixels(p.image);if(px[3]!=255)return;
 for(size_t i=4;i<px.size();i+=4)if(memcmp(&px[i],&px[0],4))return;
 p.solid=true;for(int k=0;k<4;k++)p.rgba[k]=px[k]/255.0;
}
struct Assets {
 std::map<std::string,Piece> pieces;
 Assets(const fs::path &dir){
  std::ifstream f(dir/"pieces.tsv");need(bool(f),"Missing Oxygen piece manifest");
  std::string name;while(f>>name){if(name=="frame"){std::string side;int compose;f>>side>>compose;need(compose==1,"Unsupported frame composition");continue;}
   double w,h;need(bool(f>>w>>h),"Malformed manifest");need(name.find('/')==std::string::npos,"Invalid piece name");
   auto &p=pieces.emplace(name,Piece{loadImage(dir/(name+".png")),std::round(w),std::round(h)}).first->second;
   if(name.find("center")!=std::string::npos)findSolid(p);
  }
 }
 ~Assets(){for(auto &[name,p]:pieces)if(p.image)CGImageRelease(p.image);}
 const Piece &at(const std::string &n)const{auto i=pieces.find(n);need(i!=pieces.end(),"Missing Oxygen piece: "+n);return i->second;}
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
inline void draw(CGContextRef c,const Piece &p,CGRect top,double height,double scale){
 if(!p.solid)return draw(c,p.image,top,height,scale);
 auto color=CGColorCreateSRGB(p.rgba[0],p.rgba[1],p.rgba[2],p.rgba[3]);CGContextSetFillColorWithColor(c,color);CGColorRelease(color);
 CGContextFillRect(c,CGRectMake(top.origin.x*scale,(height-top.origin.y-top.size.height)*scale,top.size.width*scale,top.size.height*scale));
}
inline CGImageRef render(const Assets&a,const std::string&side,double w,double h,double scale,unsigned borders=AllBorders){
 need(std::isfinite(w)&&std::isfinite(h)&&w>0&&h>0&&w<=8192&&h<=8192&&(scale==1||scale==2),"Invalid panel geometry");
 size_t pw=std::lround(w*scale),ph=std::lround(h*scale);
 auto c=context(pw,ph),mask=context(pw,ph);auto full=CGRectMake(0,0,w,h);
 auto ml=layout(a,"mask-"+side,w,h,borders);
 for(auto &[part,r]:ml)draw(mask,a.at("mask-"+side+"-"+part),r,h,scale);
 auto maskImage=CGBitmapContextCreateImage(mask);CGContextRelease(mask);
 draw(c,a.at(side+"-center"),full,h,scale);
 CGContextSetBlendMode(c,kCGBlendModeDestinationIn);draw(c,maskImage,full,h,scale);CGImageRelease(maskImage);
 CGContextSetBlendMode(c,kCGBlendModeNormal);
 for(auto &[part,r]:layout(a,side,w,h,borders))if(part!="center")draw(c,a.at(side+"-"+part),r,h,scale);
 auto out=CGBitmapContextCreateImage(c);CGContextRelease(c);return out;
}
inline void save(CGImageRef image,const fs::path&p){auto d=CGImageDestinationCreateWithURL((CFURLRef)url(p),CFSTR("public.png"),1,nullptr);need(d,"Cannot create output");CGImageDestinationAddImage(d,image,nullptr);need(CGImageDestinationFinalize(d),"PNG export failed");CFRelease(d);}
}
