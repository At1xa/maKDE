#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace kirigamiIcon {
// Kirigami primitives/shaders/icon.frag, Icon.active (highlight_amount = 0.7).
// The shader operates on premultiplied components and preserves alpha.
inline double component(double value,double alpha,double amount=0.7){
 return std::pow(value,1/(2*std::max(0.25,amount*alpha)+0.5));
}
inline void highlight(uint8_t *rgba,size_t count,double amount=0.7){
 for(size_t i=0;i<count;++i,rgba+=4){
  double alpha=rgba[3]/255.;if(alpha<=0)continue;
  for(int c=0;c<3;++c)rgba[c]=(uint8_t)std::lround(std::min(1.,component(rgba[c]/255.,alpha,amount))*255);
 }
}
}
