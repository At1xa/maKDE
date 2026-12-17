id mkd_panel_child(id, id, id (^)(void));
void mkd_panel_transfer_children(id, id, const char *);
void mkd_panel_remove_children(id, id);
int mkd_panel_tray_changed(id, id, CGRect, id);
void mkd_panel_popup_set(id, CGFloat, CGFloat);
CGFloat mkd_panel_popup_edge(id);
CGFloat mkd_panel_popup_spacing(id);
