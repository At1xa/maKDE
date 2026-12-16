/* Requires objc/runtime.h. */
struct mkd_popup_anchor;
Class mkd_task_applet_class(void);
Class mkd_task_button_class(void);
id mkd_task_button_popup(id btn, struct mkd_popup_anchor *anchor_out);
void mkd_task_button_activate(id btn, unsigned long mods);
void mkd_task_applet_trim_caches(void);
void mkd_task_applet_mirror_to_layer(id applet, id container,
                                     pid_t active_pid);
