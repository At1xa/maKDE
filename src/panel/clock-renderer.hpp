#pragma once
#import <AppKit/AppKit.h>
#import <CoreText/CoreText.h>
#include "../menubar/clock.hpp"
// Shared drawing for the menu surface and the combined panel. The owner controls
// scheduling; drawing reads only cached CoreText lines and resolved geometry.
namespace { namespace panelClock {
struct Renderer {

    bool enabled = false, oneLine = false;
    double smallFont = 11, defaultFont = 13; // Qt's small/default font pixel sizes
    double contentHeight = 0, contentBottom = 0; // the panel content area the applet sits in
    CTLineRef time = nullptr, date = nullptr;
    __strong NSString *timeText = nil, *dateText = nil;
    double timeWidth = 0, dateWidth = 0, spaceAdvance = 0, separator = 0;
    double timeHeight = 0, dateHeight = 0;
    double timeAscent = 0, timeDescent = 0, dateAscent = 0, dateDescent = 0;
    NSSize content = {0, 0};
    NSTimeInterval lastMinute = -1;

    __strong NSFont *font=nil;
    __strong NSColor *foreground=nil;
    Renderer()=default;
    Renderer(const Renderer&)=delete;Renderer&operator=(const Renderer&)=delete;
    ~Renderer(){clear();}
// The clock's font keeps the menu font's family at KDE's pixel sizes (DigitalClock.qml:627-630
// sets fontHelper.font.family to Kirigami.Theme.defaultFont.family).
NSFont *clockFont(double pixel){
    NSFont *face=font?[NSFont fontWithName:font.fontName size:pixel]:nil;
    return face?:[NSFont systemFontOfSize:pixel];
}
CTLineRef clockLine(NSString *text,NSFont *face,double *width,double *ascent,double *descent){
    NSMutableAttributedString *string=[[NSMutableAttributedString alloc] initWithString:text];
    if(string.length)[string addAttributes:@{NSFontAttributeName:face,NSForegroundColorAttributeName:foreground} range:NSMakeRange(0,string.length)];
    CTLineRef line=CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)string);
    CGFloat above=0,below=0;double w=CTLineGetTypographicBounds(line,&above,&below,nullptr);
    if(width)*width=w;if(ascent)*ascent=above;if(descent)*descent=below;
    return line;
}
// One line uses fontSizeMode VerticalFit (DigitalClock.qml:290,306): shrink the font until the
// line fits the applet height. Two lines set font.pixelSize directly (188,207).
CTLineRef clockFitted(NSString *text,double pixel,double band,double *width,double *ascent,double *descent){
    CTLineRef line=clockLine(text,clockFont(pixel),width,ascent,descent);
    if(line && band>0 && *ascent+*descent>band){
        double scaled=pixel*band/(*ascent+*descent);
        CFRelease(line);
        line=clockLine(text,clockFont(scaled),width,ascent,descent);
    }
    return line;
}
void clear(){
    if(this->time)CFRelease(this->time);
    if(this->date)CFRelease(this->date);
    this->time=this->date=nullptr;this->timeText=this->dateText=nil;
    this->timeWidth=this->dateWidth=this->spaceAdvance=this->separator=0;
    this->timeHeight=this->dateHeight=0;
    this->timeAscent=this->timeDescent=this->dateAscent=this->dateDescent=0;
    this->content=NSZeroSize;
}
void build(NSDate *when=nil){
    clear();
    if(!this->enabled || this->contentHeight<=0)return;
    NSDate *now=when ?: NSDate.date;
    // Qt.formatTime/formatDate with the locale short formats (DigitalClock.qml:551,718); the
    // compact representation never shows seconds (showSeconds 1 is the tooltip's, 546).
    this->timeText=[NSDateFormatter localizedStringFromDate:now dateStyle:NSDateFormatterNoStyle timeStyle:NSDateFormatterShortStyle];
    this->dateText=[NSDateFormatter localizedStringFromDate:now dateStyle:NSDateFormatterShortStyle timeStyle:NSDateFormatterNoStyle];
    // The compact representation's defaults: adaptive, date shown, no time zone (the Local zone
    // with showLocalTimezone false, main.xml:9-12,22-25,106-114).
    kdeClock::Metrics metrics;
    metrics.height=this->contentHeight;metrics.smallFont=this->smallFont;metrics.defaultFont=this->defaultFont;
    metrics.showDate=true;metrics.timezoneVisible=false;metrics.horizontal=true;metrics.display=kdeClock::DateDisplay::Adaptive;
    kdeClock::Fonts fonts=kdeClock::fonts(metrics);
    this->oneLine=kdeClock::oneLine(metrics);
    this->timeHeight=fonts.timeHeight;this->dateHeight=fonts.dateHeight;
    if(this->oneLine){
        this->time=clockFitted(this->timeText,fonts.time,this->timeHeight,&this->timeWidth,&this->timeAscent,&this->timeDescent);
        this->date=clockFitted(this->dateText,fonts.date,this->dateHeight,&this->dateWidth,&this->dateAscent,&this->dateDescent);
        CTLineRef space=clockLine(@" ",clockFont(this->dateHeight),&this->spaceAdvance,nullptr,nullptr);
        if(space)CFRelease(space);
    }else{
        this->time=clockLine(this->timeText,clockFont(fonts.time),&this->timeWidth,&this->timeAscent,&this->timeDescent);
        this->date=clockLine(this->dateText,clockFont(fonts.date),&this->dateWidth,&this->dateAscent,&this->dateDescent);
    }
    kdeClock::Widths widths{this->timeWidth,0,this->dateWidth};
    kdeClock::Content content=kdeClock::content(metrics,fonts,widths,this->spaceAdvance);
    this->content=NSMakeSize(ceil(content.width),ceil(content.height));
    this->separator=content.separator;
    this->lastMinute=floor(now.timeIntervalSince1970/60.0);
}
void draw(CGContextRef context,NSRect bounds,NSRect dirty,CGFloat end=0){
    if(!this->enabled || (!this->time && !this->date) || this->content.width<=0)return;
    CGFloat width=this->content.width,y=this->contentBottom,blockHeight=this->content.height;
    NSRect block=NSMakeRect(bounds.size.width-end-width,y,width,blockHeight);
    if(!NSIntersectsRect(block,dirty))return;
    CGAffineTransform previousText=CGContextGetTextMatrix(context);
    CGContextSaveGState(context);CGContextSetAlpha(context,1);
    // AppKit can leave an inverted text matrix in a view drawing context.
    // CoreText uses our upright, unflipped panel coordinates.
    CGContextSetTextMatrix(context,CGAffineTransformIdentity);
    CGContextClipToRect(context,CGRectMake(block.origin.x,this->contentBottom,width,this->contentHeight));
    auto baseline=[&](CGFloat bottom,CGFloat band,double ascent,double descent){
        return round(bottom+(band-ascent-descent)/2+descent);
    };
    if(!this->oneLine){
        // DigitalClock.qml:165-215: the time stacked above the date, both centred, the
        // largeSpacing split evenly by the centring.
        if(this->time){
            CGContextSetTextPosition(context,block.origin.x+round((width-this->timeWidth)/2),baseline(y+this->dateHeight,this->timeHeight,this->timeAscent,this->timeDescent));
            CTLineDraw(this->time,context);
        }
        if(this->date){
            CGContextSetTextPosition(context,block.origin.x+round((width-this->dateWidth)/2),baseline(y,this->dateHeight,this->dateAscent,this->dateDescent));
            CTLineDraw(this->date,context);
        }
    }else{
        // DigitalClock.qml:252,565-578: the date, a separator, then the time at the right.
        if(this->date){
            CGContextSetTextPosition(context,block.origin.x,baseline(y,blockHeight,this->dateAscent,this->dateDescent));
            CTLineDraw(this->date,context);
        }
        if(this->date && this->separator>0){
            CGFloat separatorHeight=0.8*blockHeight;
            CGContextSetFillColorWithColor(context,foreground.CGColor);
            CGContextFillRect(context,CGRectMake(round(block.origin.x+this->dateWidth+this->spaceAdvance+this->separator/2),y+(blockHeight-separatorHeight)/2,this->separator,separatorHeight));
        }
        if(this->time){
            CGContextSetTextPosition(context,block.origin.x+width-this->timeWidth,baseline(y,blockHeight,this->timeAscent,this->timeDescent));
            CTLineDraw(this->time,context);
        }
    }
    CGContextRestoreGState(context);
    // Quartz does not include the text matrix in its saved graphics state.
    CGContextSetTextMatrix(context,previousText);
}
};
}}
