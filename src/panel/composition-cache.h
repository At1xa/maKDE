#ifndef MAK4_COMPOSITION_CACHE_H
#define MAK4_COMPOSITION_CACHE_H

/* Requires AppKit/AppKit.h. Main thread only. */
#ifdef __cplusplus
extern "C" {
#endif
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
#ifdef __cplusplus
}
#endif
#endif
