// Own menu-title renderer in the menu owner's process. AppKit still owns the menu
// model, geometry, tracking, accessibility and actions: there is no AX proxy or
// IPC on the input path. No native title drawing runs beneath this renderer.
#import <AppKit/AppKit.h>
#import <CoreText/CoreText.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include <dlfcn.h>
#include <fstream>
#include <string>
#include <stdexcept>

@interface NSView (Mak4MenuInternals)
- (NSString *)_applicableTitle;
- (NSFont *)_effectiveFont;
- (NSRect)_titleFieldFrameRect;
- (NSMenuItem *)menuItem;
@end

namespace {
struct TitleCache {
    CTLineRef line = nullptr;
    NSString *title;
    NSFont *font;
    NSAttributedString *attributed;
    NSRect frame;
    BOOL enabled;
    ~TitleCache() { if (line) CFRelease(line); }
};
Class cacheClass;
ptrdiff_t cacheOffset;
TitleCache *state(__unsafe_unretained id object) { return *reinterpret_cast<TitleCache **>((char *)(__bridge void *)object + cacheOffset); }
void destroyCache(__unsafe_unretained id object, SEL selector) {
    delete state(object);
    struct objc_super parent = {object, class_getSuperclass(object_getClass(object))};
    ((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&parent, selector);
}
void prepareCacheClass() {
    if (cacheClass) return;
    char name[96]; snprintf(name, sizeof name, "MAK4MenuTitleCache_%llx", (unsigned long long)(uintptr_t)&prepareCacheClass);
    cacheClass = objc_allocateClassPair(NSObject.class, name, 0);
    if (!cacheClass || !class_addIvar(cacheClass, "state", sizeof(void *), 3, "^v"))
        throw std::runtime_error("cannot allocate menu-title cache class");
    class_addMethod(cacheClass, sel_registerName("dealloc"), (IMP)destroyCache, "v@:");
    objc_registerClassPair(cacheClass);
    cacheOffset = ivar_getOffset(class_getInstanceVariable(cacheClass, "state"));
}
char cacheKey;
Method drawMethod;
IMP stockDraw;
bool installed = false;
NSColor *foreground;
NSHashTable<NSView *> *views;
unsigned long builds = 0, draws = 0;

void draw(NSView *view, SEL selector, NSRect rectangle) {
    if (!installed) { ((void (*)(id, SEL, NSRect))stockDraw)(view, selector, rectangle); return; }
    // AppKit's title bounds already include native condensing and RTL layout.
    // CoreText uses the same baseline/coordinate transform as stock AppKit.
    id owner = objc_getAssociatedObject(view, &cacheKey);
    TitleCache *cache = owner ? state(owner) : nullptr;
    NSString *title = [view _applicableTitle] ?: @"";
    NSFont *font = [view _effectiveFont] ?: [NSFont menuBarFontOfSize:0];
    NSRect frame = [view _titleFieldFrameRect];
    NSMenuItem *item = view.menuItem;
    BOOL enabled = item.enabled;
    NSAttributedString *attributed = item.attributedTitle;
    if (!cache || ![cache->title isEqualToString:title] || ![cache->font isEqual:font] ||
        !NSEqualRects(cache->frame, frame) || cache->enabled != enabled ||
        (cache->attributed != attributed && ![cache->attributed isEqualToAttributedString:attributed])) {
        owner = [cacheClass new];
        cache = new TitleCache;
        *reinterpret_cast<TitleCache **>((char *)(__bridge void *)owner + cacheOffset) = cache;
        cache->title = [title copy]; cache->font = font; cache->frame = frame; cache->enabled = enabled; cache->attributed = [attributed copy];
        NSColor *color = enabled ? foreground : [foreground colorWithAlphaComponent:0.5];
        NSAttributedString *text = [[NSAttributedString alloc] initWithString:title attributes:@{
            NSFontAttributeName:font, NSForegroundColorAttributeName:color
        }];
        if (attributed.length && [attributed.string isEqualToString:title]) {
            NSMutableAttributedString *styled = [attributed mutableCopy];
            [styled addAttribute:NSForegroundColorAttributeName value:color range:NSMakeRange(0,styled.length)];
            text = styled;
        }
        CTLineRef line = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)text);
        double width = CTLineGetTypographicBounds(line, nullptr, nullptr, nullptr);
        if (width > frame.size.width && frame.size.width > 0) {
            NSAttributedString *ellipsis = [[NSAttributedString alloc] initWithString:@"…" attributes:text.length ? [text attributesAtIndex:0 effectiveRange:nullptr] : @{}];
            CTLineRef token = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)ellipsis);
            CTLineRef shortened = CTLineCreateTruncatedLine(line, frame.size.width, kCTLineTruncationEnd, token);
            CFRelease(token);
            if (shortened) { CFRelease(line); line = shortened; }
        }
        cache->line = line;
        objc_setAssociatedObject(view, &cacheKey, owner, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        [views addObject:view]; ++builds;
    }
    CGContextRef context = NSGraphicsContext.currentContext.CGContext;
    if (!context) return;
    CGContextSaveGState(context);
    CGAffineTransform matrix = CGContextGetTextMatrix(context);
    CGContextSetTextMatrix(context, CGAffineTransformConcat(matrix, CGAffineTransformMakeTranslation(frame.origin.x, frame.origin.y)));
    CTLineDraw(cache->line, context);
    CGContextRestoreGState(context);
    ++draws;
}
void redraw() {
    // The menu bar can be hosted outside NSApp.windows. Views seen by the hook
    // and the current backing representation cover both existing and new bars.
    for (NSView *view in views.allObjects) {
        objc_setAssociatedObject(view, &cacheKey, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        [view setNeedsDisplay:YES];
    }
    id menu = NSApp.mainMenu;
    SEL implSelector = sel_registerName("_menuImpl");
    if (![menu respondsToSelector:implSelector]) return;
    id impl = ((id (*)(id, SEL))[menu methodForSelector:implSelector])(menu, implSelector);
    SEL enumerate = sel_registerName("forEachRepresentationViewDo:");
    if ([impl respondsToSelector:enumerate]) {
        void (^block)(id) = ^(id representation) {
            SEL selector = sel_registerName("backingView");
            if (![representation respondsToSelector:selector]) return;
            NSView *backing = ((id (*)(id, SEL))[representation methodForSelector:selector])(representation, selector);
            [backing setNeedsDisplay:YES]; for (NSView *view in backing.subviews) [view setNeedsDisplay:YES];
        };
        ((void (*)(id, SEL, id))[impl methodForSelector:enumerate])(impl, enumerate, block);
    }

}
void restore() {
    if (!installed) return;
    if (method_getImplementation(drawMethod) == (IMP)draw) method_setImplementation(drawMethod, stockDraw);
    installed = false; redraw(); [views removeAllObjects]; foreground = nil;
}
void install(NSColor *color) {
    if (installed) {
        if (![foreground isEqual:color]) { foreground = color; redraw(); }
        return;
    }
    Class type = objc_getClass("NSMenuBarItemView");
    drawMethod = class_getInstanceMethod(type, @selector(drawRect:));
    if (!type || !drawMethod ||
        !class_getInstanceMethod(type, @selector(_applicableTitle)) ||
        !class_getInstanceMethod(type, @selector(_effectiveFont)) ||
        !class_getInstanceMethod(type, @selector(_titleFieldFrameRect)))
        throw std::runtime_error("unsupported AppKit menu-title renderer");
    // Hand a previous build back to stock before capturing originals.
    IMP previous = method_getImplementation(drawMethod);
    Dl_info image{};
    if (dladdr((void *)previous, &image) && image.dli_fname) {
        void *old = dlopen(image.dli_fname, RTLD_NOW | RTLD_NOLOAD);
        if (old) {
            auto retire = (const char *(*)(const char *, const char *))dlsym(old, "mak4_menubar_titles_call");
            if (retire) retire("release", "");
            dlclose(old);
            if (retire && method_getImplementation(drawMethod) == previous)
                throw std::runtime_error("previous menu-title renderer did not release its hook");
        }
    }
    prepareCacheClass();
    views = [NSHashTable weakObjectsHashTable];
    foreground = color;
    stockDraw = method_setImplementation(drawMethod, (IMP)draw);
    installed = true; redraw();
}
NSColor *themeColor(const char *path) {
    int r = 230, g = 231, b = 232;
    if (path && *path) {
        std::ifstream input(std::string(path) + "/colors");
        if (!input) throw std::runtime_error("menu-title theme colors are missing");
        bool found = false;
        for (std::string line; std::getline(input,line);) {
            char extra;
            if (sscanf(line.c_str(),"text=%d,%d,%d %c",&r,&g,&b,&extra) == 3) { found = true; break; }
        }
        if (!found || r<0 || r>255 || g<0 || g>255 || b<0 || b>255)
            throw std::runtime_error("invalid menu-title text color");
    }
    return [NSColor colorWithSRGBRed:r/255.0 green:g/255.0 blue:b/255.0 alpha:1];
}
std::string execute(const char *command, const char *path) {
    std::string cmd = command ?: "";
    if (cmd == "set") { install(themeColor(path)); return "PASS: mak4 renders app menu titles in process.\n"; }
    if (cmd == "restore" || cmd == "release") { restore(); return "PASS: native app menu title renderer restored.\n"; }
    if (cmd == "verify") {
        if (!installed || method_getImplementation(drawMethod) != (IMP)draw)
            throw std::runtime_error("mak4 menu-title renderer is not active");
        return "PASS: mak4 menu-title renderer active; " + std::to_string(draws) + " draws, " + std::to_string(builds) + " text builds.\n";
    }
    throw std::runtime_error("unknown menu-title command");
}
}
extern "C" __attribute__((visibility("default"))) const char *mak4_menubar_titles_call(const char *command, const char *path) {
    thread_local std::string reply;
    auto *result = &reply;
    auto perform = ^{
        @autoreleasepool {
            try { *result = execute(command, path); }
            catch (const std::exception &error) { *result = std::string("ERROR: ") + error.what() + "\n"; }
        }
    };
    if (pthread_main_np()) perform(); else dispatch_sync(dispatch_get_main_queue(), perform);
    return reply.c_str();
}
#define MAK4_MENU_CONTROL_CALL mak4_menubar_titles_call
#include "control-port.hpp"
