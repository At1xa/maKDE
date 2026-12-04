/*
 * Requires AppKit/AppKit.h in Objective-C, or objc/runtime.h in C.
 *
 * A panel slot for an owner's item. A source window draws itself at the slot
 * and takes its own clicks, so the view only holds the slot's geometry. A
 * raster item has no window: the view shows its pixels and sends the slot's
 * input to the owner, which delivers it to the item's own view.
 */
#ifdef __OBJC__
__attribute__((objc_subclassing_restricted, objc_class_stub))
@interface MAK4RemoteSurfaceView : NSView
@property(nonatomic, copy) BOOL (^trayPress)(void);
@property(nonatomic, copy) BOOL (^trayControlRequest)(NSString *identity);
@property(nonatomic, copy) NSArray *trayControls;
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

NSString *mak4_panel_tray_applet(NSDictionary *item);
#else
Class mak4_remote_surface_view_class(void);
id mak4_panel_tray_applet(id item);
#endif
