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
	int checked, display_index, desktop_index;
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
