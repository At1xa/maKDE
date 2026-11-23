/* Requires CoreFoundation, CoreGraphics and objc/runtime.h. Main thread. */

/* MKDSourceLayouts: the layouts the panel publishes to source owners. */
Class mkd_source_layouts_class(void);

CFDictionaryRef mkd_layout_placement(CFTypeRef, CFTypeRef, CFTypeRef,
                                     CFTypeRef, CFTypeRef, CFTypeRef,
                                     CFTypeRef, int, int) CF_RETURNS_RETAINED;
int mkd_layout_has_window(CFArrayRef, CFTypeRef);
CFArrayRef mkd_retired_set_keys(CFDictionaryRef, CFSetRef) CF_RETURNS_RETAINED;

id mkd_panel_child(id, id, id (^)(void));
void mkd_panel_transfer_children(id, id, const char *);
void mkd_panel_remove_children(id, id);
int mkd_panel_tray_changed(id, id, CGRect, id);
void mkd_panel_popup_set(id, CGFloat, CGFloat);
CGFloat mkd_panel_popup_edge(id);
CGFloat mkd_panel_popup_spacing(id);
