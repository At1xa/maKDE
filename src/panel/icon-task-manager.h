/* Requires objc/runtime.h. */
struct mkd_popup_anchor;
Class mkd_icon_task_manager_class(void);
Class mkd_icon_task_button_class(void);
id mkd_icon_task_button_popup(id btn, struct mkd_popup_anchor *anchor_out);
void mkd_icon_task_button_activate(id btn, unsigned long mods);
void mkd_icon_task_manager_trim_caches(void);
void mkd_icon_task_manager_mirror_to_layer(id widget, id container,
                                           pid_t active_pid);
uint64_t mkd_icon_task_manager_mirror_rev(id widget);
