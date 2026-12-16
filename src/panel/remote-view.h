struct mkd_popup_anchor;
Class mkd_remote_surface_view_class(void);
id mkd_panel_tray_applet(id);
int mkd_remote_view_is_local_keyboard(id);
id mkd_remote_view_keyboard_popup(id, struct mkd_popup_anchor *);
void mkd_remote_view_trim_caches(void);
void mkd_remote_view_mirror_to_layer(id rv, id dst, CGRect frame);
