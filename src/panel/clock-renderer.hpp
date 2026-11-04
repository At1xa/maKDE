#pragma once
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <cmath>
#include "clock-line.h"
#include "clock-renderer.h"

namespace { namespace panelClock {
struct Renderer : mak4_clock_renderer {
 Renderer(){mak4_clock_init(this);}
 Renderer(const Renderer&)=delete;
 Renderer&operator=(const Renderer&)=delete;
 ~Renderer(){mak4_clock_destroy(this);}
 void setFont(CTFontRef value){mak4_clock_set_font(this,value);}
 void setForeground(CGColorRef value){mak4_clock_set_foreground(this,value);}
 void clear(){mak4_clock_clear(this);}
 void clearFormats(){mak4_clock_formats_clear(&formats);}
 void build(double when=NAN){mak4_clock_build(this,when);}
 CGRect contentFrame(CGRect bounds,double end=0)const{return mak4_clock_content_frame(this,bounds,end);}
 void draw(CGContextRef context,CGRect bounds,CGRect dirty,double end=0){mak4_clock_draw(this,context,bounds,dirty,end);}
};
}}
