#ifndef MAK4_COMPOSITION_CACHE_H
#define MAK4_COMPOSITION_CACHE_H

/* Requires AppKit/AppKit.h in Objective-C, or CoreGraphics + objc/runtime.h
 * in C. Main thread only. */
#ifdef __OBJC__
NSView *mak4_panel_child(NSView *parent, NSString *key,
    NSView *(^create)(void));
void mak4_panel_remove_children(NSView *parent, NSSet *wanted);
int mak4_panel_tray_changed(NSView *parent, NSArray *items, NSRect area,
    NSColor *color);
void mak4_panel_popup_set(NSWindow *window, CGFloat edge, CGFloat spacing);
CGFloat mak4_panel_popup_edge(NSWindow *window);
CGFloat mak4_panel_popup_spacing(NSWindow *window);
int mak4_panel_reveal(NSWindow *window, NSRect base, double amount,
    double height);
#else
#ifdef __BLOCKS__
id mak4_panel_child(id parent, id key, id (^create)(void));
#endif
void mak4_panel_remove_children(id parent, id wanted);
int mak4_panel_tray_changed(id parent, id items, CGRect area, id color);
void mak4_panel_popup_set(id window, CGFloat edge, CGFloat spacing);
CGFloat mak4_panel_popup_edge(id window);
CGFloat mak4_panel_popup_spacing(id window);
int mak4_panel_reveal(id window, CGRect base, double amount, double height);
#endif
#endif
