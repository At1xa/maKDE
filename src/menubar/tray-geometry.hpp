#pragma once
#include <algorithm>
namespace kdeTray {
// Plasma systemtray main.qml tasksGrid; default scaleIconsToFit=false,
// iconSpacing=2, Kirigami smallSpacing=4, smallMedium icon=22.
struct Grid {
    int rows,columns,cellWidth,cellHeight;
    int width()const{return columns*cellWidth;}
};
inline Grid grid(int thickness,int count){
    int rows=std::max(1,std::min(count,thickness/(22+4)));
    return {rows,(count+rows-1)/rows,thickness<22?22:22+2*4,thickness/rows};
}
}
