#pragma once
#include <algorithm>
#include <cmath>
namespace kdeTask {
// plasma-desktop 6.4.6 taskmanager code/layoutmetrics.js and Task.qml, horizontal
// icons-only, default iconSpacing=1, one row. Margins come from normal FrameSvg.
struct Margins{double left,top,right,bottom;};
inline double maximumWidth(double height,Margins m){return height+m.left+m.right;}
inline double iconMargin(double size,double total,double margin){
 if(size<=0)return margin;
 return size-total<16?std::ceil(margin*(16/size)/2):margin;
}
struct Icon{double x,y,size;}; // y down from the task top
inline Icon icon(double width,double height,double minimumWidth,Margins m){
 double left=iconMargin(width,m.left+m.right,m.left),right=iconMargin(width,m.left+m.right,m.right);
 double top=iconMargin(height,m.top+m.bottom,m.top),bottom=iconMargin(height,m.top+m.bottom,m.bottom);
 double boxWidth=std::max(0.0,std::min(minimumWidth,height)-left-right);
 double boxHeight=std::max(0.0,height-top-bottom);
 double size=std::min(boxWidth,boxHeight);
 return {(width-size)/2,top+(boxHeight-size)/2,size};
}
}
