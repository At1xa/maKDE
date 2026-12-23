typedef enum {
	MKDDockActionOpen = 0,
	MKDDockActionReveal = 1,
	MKDDockActionNewInstance = 2,
	MKDDockActionClose = 3,
	MKDDockActionToggleMinimized = 4
} MKDDockAction;
Class mkd_dock_items_class(void);
id mkd_dock_items_create(void);
void mkd_dock_items_trim_caches(void);
void mkd_dock_items_prewarm_running_async(void);
void mkd_dock_items_set_paused(id model, int paused);

enum mkd_space_choice_kind {
	MKD_SPACE_CHOICE_ALL = 1,
	MKD_SPACE_CHOICE_THIS_DESKTOP = 2,
	MKD_SPACE_CHOICE_DISPLAY_DESKTOP = 3,
	MKD_SPACE_CHOICE_OTHER_DESKTOP = 4,
	MKD_SPACE_CHOICE_NONE = 5
};
struct mkd_app_window {
	uint32_t wid;
	uint64_t space_id;
	int minimized, active;
	char title[256];
};
struct mkd_space_choice {
	enum mkd_space_choice_kind kind;
	int checked;
	uint64_t space_id;
	char space_uuid[128], title[128];
};
size_t mkd_app_windows_from_cg(pid_t, CFArrayRef,
                               CFStringRef (*)(uint32_t, void *),
                               uint64_t (*)(uint32_t, void *), void *,
                               struct mkd_app_window *, size_t);
size_t mkd_dock_space_menu_build(CFArrayRef, CFStringRef,
                                 struct mkd_space_choice *, size_t, int *);
CFDictionaryRef mkd_dock_ws_bindings_build(CFDictionaryRef, CFArrayRef);
id mkd_dock_update_other_rows(id rows, id target, id k, id v, int rem);
