#import <AppKit/AppKit.h>
#include "../src/panel/row-geometry.hpp"
#include "../src/panel/clock-renderer.hpp"
#include <cstdio>
#include <limits>
static unsigned failures;
static void check(bool value,const char *message){printf("%s: %s\n",value?"PASS":"FAIL",message);if(!value)++failures;}
static NSData *paint(panelClock::Renderer &clock,bool dim=false,bool dirty=true,bool marker=false,bool invertedText=false,CGAffineTransform *textAfter=nullptr){
 NSMutableData *data=[NSMutableData dataWithLength:512*64*4];CGColorSpaceRef space=CGColorSpaceCreateDeviceRGB();
 CGContextRef context=CGBitmapContextCreate(data.mutableBytes,512,64,8,512*4,space,kCGImageAlphaPremultipliedLast);CGColorSpaceRelease(space);
 CGContextSetTextMatrix(context,invertedText?CGAffineTransformMakeScale(1,-1):CGAffineTransformIdentity);CGContextSetAlpha(context,dim?0.3:1);
 clock.draw(context,NSMakeRect(0,0,512,64),dirty?NSMakeRect(0,0,512,64):NSMakeRect(0,0,1,1),4);
 if(textAfter)*textAfter=CGContextGetTextMatrix(context);
 if(marker){CGContextSetRGBFillColor(context,1,1,1,1);CGContextFillRect(context,CGRectMake(0,0,2,2));}
 CGContextRelease(context);return data;
}
int main(){@autoreleasepool{
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
 auto row=panelRow::layout(600,{100,200,120,80});
 check(row.fits && row.required==512 && row.menu.x==0 && row.tasks.x==104 && row.clock.x==520 && row.status.x==396,"Menu/tasks lead and status/clock trail with Plasma applet spacing");
 auto edge=panelRow::layout(512,{100,200,120,80});
 check(edge.fits && edge.tasks.x+edge.tasks.width+4==edge.status.x,"Exact-fit allocation keeps all four regions disjoint");
 auto overflow=panelRow::layout(511,{100,200,120,80});
 check(!overflow.fits && !overflow.tasks.width && !overflow.clock.width,"Overflow does not publish overlapping or truncated slots");
 auto alone=panelRow::layout(100,{0,0,0,80});
 check(alone.fits && alone.required==80 && alone.clock.x==20,"Absent applets create no phantom spacing");
 check(!panelRow::layout(-1,{}).fits && !panelRow::layout(100,{-1,0,0,0}).fits && !panelRow::layout(100,{0,NAN,0,0}).fits && !panelRow::layout(INFINITY,{}).fits,"Invalid or non-finite metrics cannot escape the allocator");
 panelClock::Renderer clock;clock.enabled=true;clock.font=[NSFont menuBarFontOfSize:14];clock.foreground=NSColor.whiteColor;clock.contentHeight=22;clock.contentBottom=1;
 NSDate *date=[NSDate dateWithTimeIntervalSince1970:1767225600];clock.build(date);
 check(clock.oneLine && clock.content.width>0 && clock.timeText.length && clock.dateText.length,"Shared clock resolves the KDE compact single-line state");
 NSData *normal=paint(clock),*dim=paint(clock,true);
 check([normal isEqual:paint(clock,false,true,false,true)],"Clock text stays upright when AppKit supplies an inverted text matrix");
 CGAffineTransform afterText;paint(clock,false,true,false,true,&afterText);
 check(CGAffineTransformEqualToTransform(afterText,CGAffineTransformMakeScale(1,-1)),"Clock rendering restores the caller's text matrix");check([normal isEqual:dim],"Clock drawing is independent of a preceding disabled menu's alpha");
 NSData *marker=paint(clock,true,true,true);const uint8_t *bytes=(const uint8_t *)marker.bytes;
 unsigned markerAlpha=0;for(size_t row=0;row<64;++row)markerAlpha=std::max(markerAlpha,(unsigned)bytes[(row*512)*4+3]);
 check(markerAlpha>60 && markerAlpha<100,"Clock rendering restores its caller's graphics state");
 NSData *clean=paint(clock,false,false);bool blank=true;for(NSUInteger i=0;i<clean.length;++i)blank&=((const uint8_t *)clean.bytes)[i]==0;
 check(blank,"Nonintersecting dirty regions skip clock painting");
 clock.build(date);check([normal isEqual:paint(clock)],"Cached clock extraction preserves repeatable pixel output");
 clock.contentHeight=44;clock.build(date);check(!clock.oneLine && clock.content.width>0 && clock.content.height>22,"Thick panels use the shared stacked clock state");
 clock.enabled=false;clock.build(date);check(!clock.time && !clock.date && clock.content.width==0,"Disabled clock releases glyphs and reservation");
 puts(failures?"Panel row: FAILED":"Panel row: passed");return failures?1:0;
}}
