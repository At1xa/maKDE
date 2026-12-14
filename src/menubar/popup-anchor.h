/* Requires CoreGraphics and objc/runtime.h. */
struct mkd_popup_anchor;
CGFloat mkd_popup_menu_top_padding(id menu);
void mkd_popup_menu_prepare(id menu);
CGPoint mkd_popup_menu_location(id menu, CGFloat x, CGFloat edge,
                                 int toppanel);
int mkd_popup_menu_present(id menu, CGFloat x, CGFloat edge, int toppanel);
int mkd_popup_menu_present_anchored(id menu,
                                     const struct mkd_popup_anchor *a);
int mkd_popup_anchor_clear(void);
