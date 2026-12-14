/* Requires CoreGraphics and objc/runtime.h. */
struct mak4_popup_anchor;
CGFloat mak4_popup_menu_top_padding(id menu);
void mak4_popup_menu_prepare(id menu);
CGPoint mak4_popup_menu_location(id menu, CGFloat x, CGFloat edge,
                                 int toppanel);
int mak4_popup_menu_present(id menu, CGFloat x, CGFloat edge, int toppanel);
int mak4_popup_menu_present_anchored(id menu,
                                     const struct mak4_popup_anchor *a);
int mak4_popup_anchor_clear(void);
