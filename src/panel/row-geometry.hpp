#pragma once
#include <cmath>
#include <initializer_list>
namespace panelRow {
// Horizontal panel applet area, already inset by the Oxygen frame margins.
// Plasma containments/panel main.qml uses Kirigami.Units.smallSpacing (4).
// Flexible space remains between the leading tasks/menu and trailing status/clock.
// Compression across owners is a separate policy: overflow never yields overlapping slots.
struct Widths {double menu=0,tasks=0,status=0,clock=0;};
struct Slot {double x=0,width=0;};
struct Layout {bool fits=false;double required=0;Slot menu,tasks,status,clock;};
inline Layout layout(double width,Widths requested){
 Layout result;unsigned count=0;double sum=0;
 if(!std::isfinite(width) || width<0)return result;
 for(double value:{requested.menu,requested.tasks,requested.status,requested.clock}){
  if(!std::isfinite(value) || value<0)return result;
  if(value>0){++count;sum+=value;}
 }
 result.required=sum+(count?count-1:0)*4;
 if(result.required>width)return result;
 result.fits=true;double left=0,right=width;
 if(requested.tasks>0){result.tasks={left,requested.tasks};left+=requested.tasks+4;}
 if(requested.menu>0)result.menu={left,requested.menu};
 if(requested.clock>0){right-=requested.clock;result.clock={right,requested.clock};right-=4;}
 if(requested.status>0){right-=requested.status;result.status={right,requested.status};}
 return result;
}
}
