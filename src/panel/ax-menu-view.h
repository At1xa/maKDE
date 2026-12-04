/*
 * Requires AppKit/AppKit.h in Objective-C, or objc/runtime.h in C.
 * The owner's AX menu bar remains authoritative for fallback titles.
 */
#ifdef __OBJC__
__attribute__((objc_subclassing_restricted, objc_class_stub))
@interface MAK4AXMenuView : NSView
@property(nonatomic, strong) NSFont *font;
@property(nonatomic, strong) NSColor *foreground, *highlightedText;
@property(nonatomic, copy) NSString *panelAssets;
@property(nonatomic) CGFloat contentLeft;
@property(nonatomic, readonly) CGFloat menuEnd;
@property(nonatomic, readonly) NSArray *menuItems;
- (void)showItems:(NSArray *)items;
- (void)showOwnerTitles:(NSArray *)titles port:(NSString *)port
                 window:(NSInteger)window open:(NSInteger)open
                 offset:(CGFloat)offset;
- (BOOL)showsOwner;
- (void)clear;
- (void)cancelMenu;
- (void)finishMenuWork;
@end
#else
Class mak4_ax_menu_view_class(void);
#endif
