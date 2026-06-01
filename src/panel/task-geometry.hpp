#pragma once
#include <algorithm>
#include <cmath>
namespace kdeTask {
// plasma-desktop 6.4.6 taskmanager code/layoutmetrics.js and Task.qml, horizontal
// icons-only, default iconSpacing=1, one row. Margins come from normal FrameSvg.
struct Margins{double left,top,right,bottom;};
inline double maximumWidth(double height,Margins m){return height+m.left+m.right;}
// layoutmetrics.js preferredMinLauncherWidth, horizontal icons-only.
inline double minimumWidth(double height,Margins m){
 double base=std::min(height,48.0);
 if(base<=0)return 0;
 double available=base-m.top-m.bottom;
 auto adjust=[&](double margin){return available<16 && available>0?std::floor((margin*(16/available))/3):margin;};
 return base+m.left+m.right-adjust(m.top)-adjust(m.bottom);
}
inline double iconMargin(double size,double total,double margin){
 if(size<=0)return margin;
 return size-total<16?std::ceil(margin*(16/size)/2):margin;
}
// kirigami platform/units.cpp IconSizes::roundedIconSize.
inline int roundedIconSize(int size){
 return size<16?size:size<22?16:size<32?22:size<48?32:size<64?48:size;
}
struct Rect{double x,y,width,height;}; // y down from the task top
struct Icon{double x,y,size;};
// Task.qml iconBox ("standalone": centred horizontally, top margin).
inline Rect iconBox(double width,double height,double minimumWidth,Margins m){
 double top=iconMargin(height,m.top+m.bottom,m.top),bottom=iconMargin(height,m.top+m.bottom,m.bottom);
 // Task.qml standalone state subtracts both horizontal frame margins from
 // iconBox, using the task width for adjustMargin's available-space check.
 double boxWidth=std::max(0.0,std::min(minimumWidth,height)
  -iconMargin(width,m.left+m.right,m.left)-iconMargin(width,m.left+m.right,m.right));
 double boxHeight=std::max(0.0,height-top-bottom);
 return {(width-boxWidth)/2,top,boxWidth,boxHeight};
}
// Kirigami Icon (roundToIconSize=true) filling iconBox: painted size is
// roundedIconSize of the truncated box minimum, snapped to device pixels and centred.
inline Icon icon(double width,double height,double minimumWidth,Margins m,double scale=1){
 Rect box=iconBox(width,height,minimumWidth,m);
 double size=std::round(roundedIconSize(int(std::min(box.width,box.height)))*scale)/scale;
 return {(width-size)/2,box.y+(box.height-size)/2,size};
}
// The launcher (Finder) stands where KDE's default panel has Kickoff, which is an
// applet, not a task (applets/kickoff/package/contents/ui/main.qml:196-290). It does
// not declare CanFillArea, so the containment insets it across the panel by
// min(spacingAtMinSize, fixedMargins) (containments/panel main.qml:229-246). Its
// Kirigami.Icon fills that height (Layout.fillHeight, maximumHeight iconSizes.huge 64),
// is as wide as it is tall (preferredWidth = height for a square icon), and the applet
// is exactly that wide (sizing.preferredWidth; container maximumWidth = min(maximum,
// preferred), main.qml:263-269). roundToIconSize paints roundedIconSize centred
// (icon.cpp:603, 724). No task frame is drawn.
struct Launcher{Rect item;Icon icon;};
inline Launcher launcher(double height,double inset,double scale=1){
 double side=std::min(64.0,std::max(0.0,height-2*inset));
 double size=std::round(roundedIconSize(int(side))*scale)/scale;
 double top=inset+(height-2*inset-side)/2; // Qt.AlignVCenter in the inset area
 return {{0,top,side,side},{(side-size)/2,top+(side-size)/2,size}};
}
// containments/panel main.qml:396-397: currentLayout column spacing between applets.
constexpr double appletSpacing=4; // Kirigami.Units.smallSpacing
// TaskBadgeOverlay.qml fills iconBox; Task.qml loads it only while iconBox.height
// >= iconSizes.small. The badge's right edge is the box's right edge, y = offset;
// the mask is the badge grown by offset on every side (rightMargin -offset, y 0).
// shiftBadgeDown needs an audio stream icon, which these tasks never show.
struct Badge{Rect badge,mask;};
inline bool badgeVisible(const Rect &box){return box.height>=16;}
// Badge.qml: height round(icon.paintedHeight * 0.45), radius height / 2,
// implicitWidth max(height, round(label.contentWidth + radius / 2)).
inline double badgeHeight(const Icon &icon){return std::round(icon.size*0.45);}
inline double badgeWidth(double height,double contentWidth){return std::max(height,std::round(contentWidth+height/4));}
inline Badge badge(const Rect &box,double height,double width){
 double offset=std::round(std::max(4/2.0,box.width/32)); // Units.smallSpacing / 2
 double right=box.x+box.width;
 return {{right-width,box.y+offset,width,height},{right-width-offset,box.y,width+offset*2,height+offset*2}};
}
}
