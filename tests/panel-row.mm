// Panel row layout (tasks, menus, tray, clock) and the shared clock renderer.
// Runs without a display: nothing is drawn on screen.
#import <AppKit/AppKit.h>
#include "../src/panel/row-geometry.h"
#include "../src/panel/clock-renderer.hpp"
#include "../src/panel/tray-grid.h"
#include "check.hpp"
#include <algorithm>
#include <cmath>

// Clock drawing options for paint().
struct Paint {
    bool dimmed = false;          // a preceding disabled menu left the alpha at 0.3
    bool dirtyWholeRow = true;    // false: only a 1x1 corner needs redrawing
    bool markerAfter = false;     // draw a white 2x2 square after the clock
    bool flippedText = false;     // AppKit handed us an upside-down text matrix
};

const int width = 512, height = 64;

// Draws the clock into a 512x64 bitmap and returns its pixels (RGBA).
NSData *paint(panelClock::Renderer &clock, Paint options = {}, CGAffineTransform *textMatrixAfter = nullptr) {
    NSMutableData *pixels = [NSMutableData dataWithLength:width * height * 4];
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef context = CGBitmapContextCreate(pixels.mutableBytes, width, height, 8, width * 4, space,
                                                 kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(space);

    CGContextSetTextMatrix(context, options.flippedText ? CGAffineTransformMakeScale(1, -1) : CGAffineTransformIdentity);
    CGContextSetAlpha(context, options.dimmed ? 0.3 : 1);

    NSRect whole = NSMakeRect(0, 0, width, height);
    NSRect dirty = options.dirtyWholeRow ? whole : NSMakeRect(0, 0, 1, 1);
    clock.draw(context, whole, dirty, 4);

    if (textMatrixAfter) *textMatrixAfter = CGContextGetTextMatrix(context);
    if (options.markerAfter) {
        CGContextSetRGBFillColor(context, 1, 1, 1, 1);
        CGContextFillRect(context, CGRectMake(0, 0, 2, 2));
    }
    CGContextRelease(context);
    return pixels;
}

bool allTransparent(NSData *pixels) {
    const uint8_t *bytes = (const uint8_t *)pixels.bytes;
    return std::all_of(bytes, bytes + pixels.length, [](uint8_t value) { return value == 0; });
}

// Strongest alpha in the leftmost pixel column (where the marker square is).
unsigned leftColumnAlpha(NSData *pixels) {
    const uint8_t *bytes = (const uint8_t *)pixels.bytes;
    unsigned strongest = 0;
    for (int row = 0; row < height; row++) strongest = std::max<unsigned>(strongest, bytes[row * width * 4 + 3]);
    return strongest;
}

void rowLayout() {
    check::section("Row layout (widths: tasks 100, menus 200, tray 120, clock 80)");

    auto row = mak4_row_layout(600, {100, 200, 120, 80});
    check::that(row.fits, "fits in 600 points");
    check::equal(row.required, 512, "needs 512 points including Plasma applet spacing");
    check::equal(row.tasks.x, 0, "tasks lead");
    check::equal(row.menu.x, 204, "menus follow the tasks");
    check::equal(row.status.x, 396, "tray trails");
    check::equal(row.clock.x, 520, "clock is last");

    auto exact = mak4_row_layout(512, {100, 200, 120, 80});
    check::that(exact.fits, "fits exactly in 512 points");
    check::equal(exact.menu.x + exact.menu.width + 4, exact.status.x, "exact fit keeps menus and tray apart");

    auto tooNarrow = mak4_row_layout(511, {100, 200, 120, 80});
    check::that(!tooNarrow.fits, "does not fit in 511 points");
    check::that(!tooNarrow.tasks.width && !tooNarrow.clock.width, "an overflowing row publishes no overlapping slots");

    auto clockOnly = mak4_row_layout(100, {0, 0, 0, 80});
    check::equal(clockOnly.required, 80, "absent applets add no spacing");
    check::equal(clockOnly.clock.x, 20, "a lone clock sits at the right");

    check::that(!mak4_row_layout(-1, {}).fits, "negative width is rejected");
    check::that(!mak4_row_layout(100, {-1, 0, 0, 0}).fits, "negative applet width is rejected");
    check::that(!mak4_row_layout(100, {0, NAN, 0, 0}).fits, "NaN applet width is rejected");
    check::that(!mak4_row_layout(INFINITY, {}).fits, "infinite width is rejected");
}

void clockFormatting() {
    mak4_clock_formats formats{};bool same=true;
    for(CFStringRef identifier:{CFSTR("en_US"),CFSTR("de_DE"),CFSTR("ar_EG")}){
        CFLocaleRef locale=CFLocaleCreate(nullptr,identifier);
        for(CFStringRef name:{CFSTR("America/New_York"),CFSTR("Asia/Tokyo")}){
            CFTimeZoneRef zone=CFTimeZoneCreateWithName(nullptr,name,false);
            for(double unixTime:{0.,1710053999.,1710054000.,1730613599.,1730613600.})for(bool date:{false,true}){
                CFAbsoluteTime when=unixTime-kCFAbsoluteTimeIntervalSince1970;
                CFDateFormatterRef fresh=CFDateFormatterCreate(nullptr,locale,date?kCFDateFormatterShortStyle:kCFDateFormatterNoStyle,date?kCFDateFormatterNoStyle:kCFDateFormatterShortStyle);
                CFDateFormatterSetProperty(fresh,kCFDateFormatterTimeZone,zone);
                CFStringRef expected=CFDateFormatterCreateStringWithAbsoluteTime(nullptr,fresh,when),actual=mak4_clock_format(&formats,when,date,locale,zone);
                same&=CFEqual(expected,actual);
                CFRelease(actual);CFRelease(expected);CFRelease(fresh);
            }
            CFRelease(zone);
        }
        CFRelease(locale);
    }
    check::that(same,"Cached clock formatting matches fresh formatters across locales, time zones and DST transitions");
    CFDateFormatterRef previous=formats.formatters[0];CFRetain(previous);
    CFStringRef text=mak4_clock_format(&formats,0,0,formats.locale,formats.timezone);CFRelease(text);
    check::that(formats.formatters[0]==previous,"Unchanged locale and time zone reuse the clock formatter");CFRelease(previous);
    mak4_clock_formats_clear(&formats);
    check::that(!formats.locale && !formats.timezone && !formats.formatters[0] && !formats.formatters[1],"Clock preference events can release both cached formats before rebuilding");
}

void clockRendering() {
    check::section("Clock rendering");

    panelClock::Renderer clock;
    panelClock::Renderer other;
    other.enabled=true;other.contentHeight=22;other.build(0);
    CFDateFormatterRef independent=other.formats.formatters[0];
    clock.enabled=true;clock.contentHeight=22;clock.build(0);
    clock.clearFormats();
    check::that(other.formats.formatters[0]==independent && other.timeText,
        "Clearing one renderer preserves another renderer's formatters and text");
    clock.enabled = true;
    clock.setFont((__bridge CTFontRef)[NSFont menuBarFontOfSize:14]);
    clock.setForeground(NSColor.whiteColor.CGColor);
    clock.contentHeight = 22;
    clock.contentBottom = 1;
    double newYear2026 = 1767225600;
    clock.build(newYear2026);

    check::that(clock.oneLine, "a 22 pt panel uses KDE's single-line clock");
    check::that(clock.content.width > 0, "the clock reserves width");
    check::that(clock.timeText && CFStringGetLength(clock.timeText), "time text is present");
    check::that(clock.dateText && CFStringGetLength(clock.dateText), "date text is present");

    NSData *normal = paint(clock);
    check::that([normal isEqual:paint(clock, {.flippedText = true})], "text stays upright with a flipped text matrix");

    CGAffineTransform after;
    paint(clock, {.flippedText = true}, &after);
    check::that(CGAffineTransformEqualToTransform(after, CGAffineTransformMakeScale(1, -1)), "the caller's text matrix is restored");

    check::that([normal isEqual:paint(clock, {.dimmed = true})], "a dimmed context does not dim the clock");

    unsigned marker = leftColumnAlpha(paint(clock, {.dimmed = true, .markerAfter = true}));
    check::that(marker > 60 && marker < 100, "the caller's dimmed alpha is restored after drawing");

    check::that(allTransparent(paint(clock, {.dirtyWholeRow = false})), "nothing is drawn outside the dirty area");

    clock.build(newYear2026);
    check::that([normal isEqual:paint(clock)], "rebuilding gives identical pixels");

    clock.contentHeight = 44;
    clock.build(newYear2026);
    check::that(!clock.oneLine && clock.content.height > 22, "a 44 pt panel stacks time over date");

    clock.enabled = false;
    clock.build(newYear2026);
    check::that(!clock.time && !clock.date && clock.content.width == 0, "a disabled clock releases its text and width");
}

int main() {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        rowLayout();
        auto tray=tray_grid_metrics(48,6);
        check::that(tray.rows==1 && tray.cellWidth==30 && tray.cellHeight==48 && (tray.columns*tray.cellWidth)==180,"48 pt tray uses six 30x48 KDE cells");
        tray=tray_grid_metrics(56,6);
        check::that(tray.rows==2 && tray.columns==3 && tray.cellHeight==28 && (tray.columns*tray.cellWidth)==90,"56 pt tray uses KDE's two-row threshold");
        tray=tray_grid_metrics(20,6);
        check::that(tray.cellWidth==22 && tray.rows==1,"thin tray omits icon spacing below 22 pt");
        clockFormatting();clockRendering();
        return check::finish("Panel row");
    }
}
