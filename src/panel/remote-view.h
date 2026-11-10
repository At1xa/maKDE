#ifndef MAK4_PANEL_REMOTE_VIEW_H
#define MAK4_PANEL_REMOTE_VIEW_H

#import <AppKit/AppKit.h>
#include <sys/types.h>

#include "tray-accessibility.h"

/*
 * A panel slot for an owner's item. A source window draws itself at the slot
 * and takes its own clicks, so the view only holds the slot's geometry. A
 * raster item has no window: the view shows its pixels and sends the slot's
 * input to the owner, which delivers it to the item's own view.
 */
@interface MAK4RemoteSurfaceView : MAK4TrayAccessibleView
@property(nonatomic) pid_t owner;
@property(nonatomic) NSInteger sourceWindow;
@property(nonatomic, copy) NSString *port;
@property(nonatomic, copy) BOOL (^statusCommand)(const char *, NSString *);
- (BOOL)sendStatusCommand:(const char *)verb argument:(NSString *)argument;
@property(nonatomic, strong) id pixels;
@property(nonatomic) CGFloat pixelsScale;
@property(nonatomic) BOOL raster;
@property(nonatomic) BOOL interactive;
@property(nonatomic, copy) CGFloat (^popupEdge)(void);
/*
 * A system applet the panel draws (tray-applets.c) instead of the owner's
 * pixels: from the panel's own state, or from appletIcon and appletLabel the
 * owner sends.
 */
@property(nonatomic, copy) NSString *applet;
@property(nonatomic, copy) NSString *appletIcon;
@property(nonatomic, copy) NSString *appletLabel;
@property(nonatomic, strong) NSColor *appletColor;
@property(nonatomic) BOOL appletHovered;
@property(nonatomic, readonly) const char *appletShown;
- (void)configureTrayItem:(NSDictionary *)item pixels:(id)pixels;
- (BOOL)hasAppletLayer;
- (void)drawApplet;
@end

#ifdef __cplusplus
extern "C" {
#endif
NSString *mak4_panel_tray_applet(NSDictionary *item);
#ifdef __cplusplus
}
#endif

#endif
