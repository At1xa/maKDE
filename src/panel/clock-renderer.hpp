#pragma once
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include "../menubar/clock.hpp"
#include "DigitalClock.hpp"
#include <cmath>
// Shared drawing for the menu surface, the combined panel and the native Clock slot
// (C++: also used inside Control Centre's runtime). The owner controls scheduling;
// drawing reads only cached CoreText lines and resolved geometry.
namespace { namespace panelClock {
struct DateFormats {
    CFLocaleRef locale=nullptr;
    CFTimeZoneRef timezone=nullptr;
    CFDateFormatterRef formatters[2]{};
    DateFormats()=default;
    DateFormats(const DateFormats&)=delete;DateFormats&operator=(const DateFormats&)=delete;
    ~DateFormats(){clear();}
    void clear(){
        for(auto &formatter:formatters){if(formatter)CFRelease(formatter);formatter=nullptr;}
        if(locale)CFRelease(locale);if(timezone)CFRelease(timezone);locale=nullptr;timezone=nullptr;
    }
    CFStringRef format(CFAbsoluteTime when,bool date,CFLocaleRef current,CFTimeZoneRef zone){
        if(locale!=current || timezone!=zone){
            if(current)CFRetain(current);if(zone)CFRetain(zone);
            clear();locale=current;timezone=zone;
        }
        auto &formatter=formatters[date?1:0];
        if(!formatter){
            formatter=CFDateFormatterCreate(nullptr,locale,date?kCFDateFormatterShortStyle:kCFDateFormatterNoStyle,date?kCFDateFormatterNoStyle:kCFDateFormatterShortStyle);
            CFDateFormatterSetProperty(formatter,kCFDateFormatterTimeZone,timezone);
        }
        return CFDateFormatterCreateStringWithAbsoluteTime(nullptr,formatter,when);
    }
};
inline DateFormats &dateFormats(){static thread_local DateFormats formats;return formats;}
struct Renderer {

    bool enabled = false, oneLine = false;
    double smallFont = 11, defaultFont = 13; // Qt's small/default font pixel sizes
    double contentHeight = 0, contentBottom = 0; // the panel content area the applet sits in
    CTLineRef time = nullptr, date = nullptr;
    CFStringRef timeText = nullptr, dateText = nullptr;
    double timeWidth = 0, dateWidth = 0, spaceAdvance = 0, separator = 0;
    double timeHeight = 0, dateHeight = 0;
    double timeAscent = 0, timeDescent = 0, dateAscent = 0, dateDescent = 0;
    CGSize content = {0, 0};
    double lastMinute = -1; // Unix minute of the last build

    CTFontRef font = nullptr;        // family source (retained)
    CGColorRef foreground = nullptr; // text and separator colour (retained)
    Renderer()=default;
    Renderer(const Renderer&)=delete;Renderer&operator=(const Renderer&)=delete;
    ~Renderer(){clear();setFont(nullptr);setForeground(nullptr);}
void setFont(CTFontRef value){if(value)CFRetain(value);if(font)CFRelease(font);font=value;}
void setForeground(CGColorRef value){if(value)CGColorRetain(value);if(foreground)CGColorRelease(foreground);foreground=value;}
// The clock's font keeps the menu font's family at KDE's pixel sizes (DigitalClock.qml:627-630
// sets fontHelper.font.family to Kirigami.Theme.defaultFont.family).
CTFontRef clockFont(double pixel){
    return font?CTFontCreateCopyWithAttributes(font,pixel,nullptr,nullptr):CTFontCreateUIFontForLanguage(kCTFontUIFontSystem,pixel,nullptr);
}
CTLineRef clockLine(CFStringRef text,CTFontRef face,double *width,double *ascent,double *descent){
    CGColorRef color=foreground?CGColorRetain(foreground):CGColorCreateGenericGray(0,1);
    const void *keys[]={kCTFontAttributeName,kCTForegroundColorAttributeName},*values[]={face,color};
    CFDictionaryRef attributes=CFDictionaryCreate(nullptr,keys,values,2,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
    CFAttributedStringRef string=CFAttributedStringCreate(nullptr,text,attributes);
    CTLineRef line=CTLineCreateWithAttributedString(string);
    CFRelease(string);CFRelease(attributes);CGColorRelease(color);CFRelease(face);
    CGFloat above=0,below=0;double w=CTLineGetTypographicBounds(line,&above,&below,nullptr);
    if(width)*width=w;if(ascent)*ascent=above;if(descent)*descent=below;
    return line;
}
// One line uses fontSizeMode VerticalFit (DigitalClock.qml:290,306): shrink the font until the
// line fits the applet height. Two lines set font.pixelSize directly (188,207).
CTLineRef clockFitted(CFStringRef text,double pixel,double band,double *width,double *ascent,double *descent){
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
    if(this->timeText)CFRelease(this->timeText);
    if(this->dateText)CFRelease(this->dateText);
    this->time=this->date=nullptr;this->timeText=this->dateText=nullptr;
    this->timeWidth=this->dateWidth=this->spaceAdvance=this->separator=0;
    this->timeHeight=this->dateHeight=0;
    this->timeAscent=this->timeDescent=this->dateAscent=this->dateDescent=0;
    this->content=CGSizeZero;
}
static CFStringRef format(CFAbsoluteTime when,bool date){
    CFLocaleRef locale=CFLocaleCopyCurrent();
    CFTimeZoneRef timezone=CFTimeZoneCopyDefault();
    CFStringRef text=dateFormats().format(when,date,locale,timezone);
    CFRelease(timezone);CFRelease(locale);return text;
}
// unixTime NAN: now.
void build(double unixTime=NAN){
    clear();
    if(!this->enabled || this->contentHeight<=0)return;
    CFAbsoluteTime now=std::isfinite(unixTime)?unixTime-kCFAbsoluteTimeIntervalSince1970:CFAbsoluteTimeGetCurrent();
    // Qt.formatTime/formatDate with the locale short formats (DigitalClock.qml:551,718); the
    // compact representation never shows seconds (showSeconds 1 is the tooltip's, 546).
    this->timeText=format(now,false);
    this->dateText=format(now,true);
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
        CTLineRef space=clockLine(CFSTR(" "),clockFont(this->dateHeight),&this->spaceAdvance,nullptr,nullptr);
        if(space)CFRelease(space);
    }else{
        this->time=clockLine(this->timeText,clockFont(fonts.time),&this->timeWidth,&this->timeAscent,&this->timeDescent);
        this->date=clockLine(this->dateText,clockFont(fonts.date),&this->dateWidth,&this->dateAscent,&this->dateDescent);
    }
    kdeClock::Widths widths{this->timeWidth,0,this->dateWidth};
    kdeClock::Content content=kdeClock::content(metrics,fonts,widths,this->spaceAdvance);
    this->content=CGSizeMake(ceil(content.width),ceil(content.height));
    this->separator=content.separator;
    this->lastMinute=floor((now+kCFAbsoluteTimeIntervalSince1970)/60.0);
}
CGRect contentFrame(CGRect bounds,double end=0) const {
    return CGRectMake(bounds.size.width-end-content.width,contentBottom,content.width,contentHeight);
}
void draw(CGContextRef context,CGRect bounds,CGRect dirty,double end=0){
    if(!this->enabled || (!this->time && !this->date) || this->content.width<=0)return;
    double width=this->content.width,y=this->contentBottom,blockHeight=this->content.height;
    CGRect block=contentFrame(bounds,end);block.size.height=blockHeight;
    if(!CGRectIntersectsRect(block,dirty))return;
    CGAffineTransform previousText=CGContextGetTextMatrix(context);
    CGContextSaveGState(context);CGContextSetAlpha(context,1);
    // AppKit can leave an inverted text matrix in a view drawing context.
    // CoreText uses our upright, unflipped panel coordinates.
    CGContextSetTextMatrix(context,CGAffineTransformIdentity);
    CGContextClipToRect(context,CGRectMake(block.origin.x,this->contentBottom,width,this->contentHeight));
    auto baseline=[&](double bottom,double band,double ascent,double descent){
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
            const auto separator=kdeClock::separatorGeometry(this->timeHeight,blockHeight,this->dateWidth,this->spaceAdvance,this->oneLine,true);
            if(foreground)CGContextSetFillColorWithColor(context,foreground);else CGContextSetGrayFillColor(context,0,1);
            CGRect rect=CGRectMake(block.origin.x+separator.x,y+blockHeight-separator.y-separator.height,separator.width,separator.height);
            CGPathRef path=CGPathCreateWithRoundedRect(rect,separator.radius,separator.radius,nullptr);
            CGContextAddPath(context,path);CGContextFillPath(context);CGPathRelease(path);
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
