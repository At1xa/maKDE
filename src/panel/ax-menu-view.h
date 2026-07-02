#ifndef MAK4_AX_MENU_VIEW_H
#define MAK4_AX_MENU_VIEW_H

/* Requires AppKit. */
/* The owner's AX menu bar remains authoritative for fallback titles. */
@interface MAK4AXMenuView : NSView
@property(nonatomic,strong) NSFont *font;
@property(nonatomic,strong) NSColor *foreground,*highlightedText;
@property(nonatomic,copy) NSString *panelAssets;
@property(nonatomic) CGFloat contentLeft;
@property(nonatomic,readonly) CGFloat menuEnd;
@property(nonatomic,readonly) NSArray *menuItems;
- (void)showItems:(NSArray *)items;
- (void)showApplication:(pid_t)pid screen:(NSRect)screen;
- (void)showApplication:(pid_t)pid screen:(NSRect)screen
              finished:(void (^)(void))finished;
- (void)showOwnerTitles:(NSArray *)titles port:(NSString *)port
                window:(NSInteger)window open:(NSInteger)open
                offset:(CGFloat)offset;
- (BOOL)showsOwner;
- (void)clear;
- (void)cancelMenu;
- (void)finishMenuWork;
@end

#endif
