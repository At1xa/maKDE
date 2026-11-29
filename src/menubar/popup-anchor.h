/*
 * Requires CoreGraphics and objc/runtime.h.
 *
 * Menus that open from the panel meet it at the host's popup edge
 * (mak4_panel_geometry_popup_edge), which the host publishes with every
 * source layout.
 */

/* A nil positioning item anchors the first item's top; this is the padding
 * between it and the window's top. */
CGFloat mak4_popup_menu_top_padding(id menu);
/* Runs the delegate's update callbacks and updates, as AppKit does before
 * layout, so the measured menu is the one shown. */
void mak4_popup_menu_prepare(id menu);
/* Screen location for popUpMenuPositioningItem:nil atLocation:inView:nil
 * that puts the menu window's panel-side edge on edge (Cocoa y). */
CGPoint mak4_popup_menu_location(id menu, CGFloat x, CGFloat edge,
    int toppanel);
/* Prepares menu, ensures owned popup material is active, anchors at the
 * panel edge, and presents popUpMenuPositioningItem:nil:atLocation:inView:nil.
 */
int mak4_popup_menu_present(id menu, CGFloat x, CGFloat edge, int toppanel);
