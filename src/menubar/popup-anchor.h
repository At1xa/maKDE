/* Requires CoreGraphics and objc/runtime.h. */
CGFloat mak4_popup_menu_top_padding(id menu);
void mak4_popup_menu_prepare(id menu);
CGPoint mak4_popup_menu_location(id menu, CGFloat x, CGFloat edge,
                                 int toppanel);
int mak4_popup_menu_present(id menu, CGFloat x, CGFloat edge, int toppanel);
int mak4_popup_anchor_clear(void);
