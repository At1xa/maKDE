/* Requires objc/runtime.h. */
struct mak4_popup_anchor;
Class mak4_task_applet_class(void);
Class mak4_task_button_class(void);
id mak4_task_button_popup(id btn, struct mak4_popup_anchor *anchor_out);
void mak4_task_button_activate(id btn, unsigned long mods);
