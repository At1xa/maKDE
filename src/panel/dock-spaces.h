/* Requires CoreFoundation.h, stddef.h, stdint.h, and sys/types.h. */

enum mak4_space_choice_kind {
	MAK4_SPACE_CHOICE_ALL = 1,
	MAK4_SPACE_CHOICE_THIS_DESKTOP = 2,
	MAK4_SPACE_CHOICE_DISPLAY_DESKTOP = 3,
	MAK4_SPACE_CHOICE_OTHER_DESKTOP = 4,
	MAK4_SPACE_CHOICE_NONE = 5
};

struct mak4_space_choice {
	enum mak4_space_choice_kind kind;
	int checked;
	int display_index;
	int desktop_index;
	uint64_t space_id;
	char space_uuid[128];
	char title[128];
};

CFArrayRef mak4_dock_copy_display_spaces(void);
uint64_t mak4_dock_space_id_for_uuid(CFArrayRef display_spaces,
                                     CFStringRef space_uuid);
size_t mak4_dock_space_menu_build(CFArrayRef display_spaces,
                                  CFStringRef bound_uuid,
                                  struct mak4_space_choice *out, size_t cap,
                                  int *visible_out);
CFDictionaryRef mak4_dock_ws_bindings_build(CFDictionaryRef app_bindings,
                                            CFArrayRef display_spaces);
int mak4_dock_spaces_push_live(CFDictionaryRef app_bindings,
                               CFStringRef new_value, const pid_t *pids,
                               size_t pid_count);
