struct mkd_popup_anchor;
Class mkd_tray_item_view_class(void);
id mkd_panel_tray_widget(id);
int mkd_tray_item_is_local_keyboard(id);
id mkd_tray_item_keyboard_popup(id, struct mkd_popup_anchor *);
void mkd_tray_item_view_trim_caches(void);
void mkd_tray_item_view_mirror_to_layer(id rv, id dst, CGRect frame);
void mkd_tray_item_step_press_timer(id view, int held);
