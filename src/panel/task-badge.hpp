#pragma once
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include "task-geometry.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
// Task badges: plasma-desktop 6.4.6 taskmanager TaskBadgeOverlay.qml and Badge.qml,
// with kdeclarative's BadgeEffect (badge.frag: icon * (1 - mask.alpha)).
// Drawing uses y-down task coordinates, as kdeTask geometry does.
namespace taskBadge {
struct NumberFormatter {
 CFLocaleRef locale=nullptr;
 CFNumberFormatterRef formatter=nullptr;
 NumberFormatter()=default;
 NumberFormatter(const NumberFormatter&)=delete;NumberFormatter&operator=(const NumberFormatter&)=delete;
 ~NumberFormatter(){if(formatter)CFRelease(formatter);if(locale)CFRelease(locale);}
 CFStringRef format(long long number,CFLocaleRef current){
  if(current!=locale || !formatter){
   if(current)CFRetain(current);
   if(formatter)CFRelease(formatter);if(locale)CFRelease(locale);
   locale=current;formatter=CFNumberFormatterCreate(nullptr,locale,kCFNumberFormatterDecimalStyle);
  }
  return CFNumberFormatterCreateStringWithValue(nullptr,formatter,kCFNumberLongLongType,&number);
 }
};
// Plasma reads counts (Unity LauncherEntry); macOS application badges are free
// text. Integer labels take Badge.qml's number rules, other labels show as sent.
// Returns null when no badge is visible (countVisible false). Caller releases.
inline CFStringRef text(CFStringRef label){
 if(!label || !CFStringGetLength(label))return nullptr;
 char buffer[32];
 if(CFStringGetLength(label)<20 && CFStringGetCString(label,buffer,sizeof buffer,kCFStringEncodingASCII)){
  const char *digits=buffer+(buffer[0]=='-');
  bool integer=*digits && strspn(digits,"0123456789")==strlen(digits);
  if(integer){
   long long number=strtoll(buffer,nullptr,10);
   if(number<0)return CFSTR("—");   // i18nc "Invalid number of new messages"
   if(number>9999)return CFSTR("9,999+"); // i18nc "Over 9999 new messages"
   // number.toLocaleString(Qt.locale(), 'f', 0)
   static thread_local NumberFormatter formatter;
   CFLocaleRef locale=CFLocaleCopyCurrent();CFStringRef result=formatter.format(number,locale);
   CFRelease(locale);return result;
  }
 }
 return (CFStringRef)CFRetain(label);
}

// Kirigami.Theme in the panel's Plasma theme colour scheme (Window set):
// backgroundColor, highlightColor (Selection), textColor. Defaults are Oxygen's
// colors file, where Selection has no BackgroundNormal and KColorScheme falls
// back to its built-in Selection background.
struct Colors{
 double background[3]={0,0,0},highlight[3]={61/255.,174/255.,233/255.},text[3]={230/255.,231/255.,232/255.};
};
// assets/oxygen-tray/colors: key=r,g,b lines (text, background, highlight).
inline Colors colors(const char *path){
 Colors result;
 FILE *file=path?fopen(path,"r"):nullptr;if(!file)return result;
 char line[128];
 while(fgets(line,sizeof line,file)){
  char key[32];int r,g,b;
  if(sscanf(line,"%31[a-z]=%d,%d,%d",key,&r,&g,&b)!=4)continue;
  double *target=!strcmp(key,"text")?result.text:!strcmp(key,"background")?result.background:!strcmp(key,"highlight")?result.highlight:nullptr;
  if(target){target[0]=r/255.;target[1]=g/255.;target[2]=b/255.;}
 }
 fclose(file);return result;
}

struct Layout{
 kdeTask::Badge geometry{};
 CTLineRef line=nullptr;
 double ascent=0,descent=0,width=0;
 Layout()=default;
 Layout(const Layout&)=delete;Layout&operator=(const Layout&)=delete;
 Layout(Layout &&other){*this=std::move(other);}
 Layout &operator=(Layout &&other){if(this!=&other){if(line)CFRelease(line);geometry=other.geometry;line=other.line;ascent=other.ascent;descent=other.descent;width=other.width;other.line=nullptr;}return *this;}
 ~Layout(){if(line)CFRelease(line);}
};
inline CTLineRef line(CFStringRef text,CTFontRef family,double pixel,const double rgb[3],double *width,double *ascent,double *descent){
 CTFontRef face=family?CTFontCreateCopyWithAttributes(family,pixel,nullptr,nullptr):CTFontCreateUIFontForLanguage(kCTFontUIFontSystem,pixel,nullptr);
 CGColorRef color=CGColorCreateSRGB(rgb[0],rgb[1],rgb[2],1);
 const void *keys[]={kCTFontAttributeName,kCTForegroundColorAttributeName},*values[]={face,color};
 CFDictionaryRef attributes=CFDictionaryCreate(nullptr,keys,values,2,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
 CFAttributedStringRef string=CFAttributedStringCreate(nullptr,text,attributes);
 CTLineRef result=CTLineCreateWithAttributedString(string);
 CFRelease(string);CFRelease(attributes);CGColorRelease(color);CFRelease(face);
 CGFloat above=0,below=0;*width=CTLineGetTypographicBounds(result,&above,&below,nullptr);*ascent=above;*descent=below;
 return result;
}
// Badge.qml label: height min(gridUnit * 2, round(badge height)), fontSizeMode
// VerticalFit from pointSize 1024 down to minimumPointSize 5.
inline Layout layout(CFStringRef text,const kdeTask::Rect &box,const kdeTask::Icon &icon,CTFontRef family,const Colors &colors){
 Layout result;
 if(!text || !kdeTask::badgeVisible(box))return result;
 double height=kdeTask::badgeHeight(icon);if(height<=0)return result;
 double band=std::min(18.0*2,std::round(height)); // Units.gridUnit 18
 result.line=line(text,family,100,colors.text,&result.width,&result.ascent,&result.descent);
 double pixel=std::max(5.0,100*band/(result.ascent+result.descent));
 CFRelease(result.line);
 result.line=line(text,family,pixel,colors.text,&result.width,&result.ascent,&result.descent);
 result.geometry=kdeTask::badge(box,height,kdeTask::badgeWidth(height,result.width));
 return result;
}
inline CGPathRef pill(const kdeTask::Rect &r,double inset=0){
 CGRect rect=CGRectInset(CGRectMake(r.x,r.y,r.width,r.height),inset,inset);
 // QtQuick Rectangle clamps radius to half the shorter side.
 double radius=std::min(rect.size.width,rect.size.height)/2;
 return CGPathCreateWithRoundedRect(rect,radius,radius,nullptr);
}
// BadgeEffect: clears the icon under the mask. Call between drawing the icon
// into a transparency layer and ending that layer.
inline void cut(CGContextRef context,const Layout &badge){
 if(!badge.line)return;
 CGPathRef mask=pill(badge.geometry.mask);
 CGContextSaveGState(context);CGContextSetBlendMode(context,kCGBlendModeDestinationOut);
 CGContextAddPath(context,mask);CGContextSetGrayFillColor(context,0,1);CGContextFillPath(context);
 CGContextRestoreGState(context);CGPathRelease(mask);
}
// Badge.qml: opaque backgroundColor pill, highlightColor at 0.3 alpha with a
// 1 px highlightColor border inside it, then the centred label.
inline void draw(CGContextRef context,const Layout &badge,const Colors &colors){
 if(!badge.line)return;
 const kdeTask::Rect &r=badge.geometry.badge;
 CGContextSaveGState(context);
 CGPathRef outer=pill(r),border=pill(r,0.5);
 CGContextAddPath(context,outer);CGContextSetRGBFillColor(context,colors.background[0],colors.background[1],colors.background[2],1);CGContextFillPath(context);
 CGContextAddPath(context,outer);CGContextSetRGBFillColor(context,colors.highlight[0],colors.highlight[1],colors.highlight[2],0.3);CGContextFillPath(context);
 CGContextAddPath(context,border);CGContextSetRGBStrokeColor(context,colors.highlight[0],colors.highlight[1],colors.highlight[2],1);CGContextSetLineWidth(context,1);CGContextStrokePath(context);
 CGPathRelease(outer);CGPathRelease(border);
 // y-down context: flip the glyphs about the baseline.
 double baseline=r.y+(r.height-(badge.ascent+badge.descent))/2+badge.ascent;
 CGContextTranslateCTM(context,r.x+(r.width-badge.width)/2,baseline);
 CGContextScaleCTM(context,1,-1);
 CGContextSetTextMatrix(context,CGAffineTransformIdentity);CGContextSetTextPosition(context,0,0);
 CTLineDraw(badge.line,context);
 CGContextRestoreGState(context);
}
}
