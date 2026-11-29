/* Requires CoreFoundation.h, stddef.h, stdint.h, and sys/types.h. */

struct mak4_app_window {
	uint32_t wid;
	uint64_t space_id;
	int minimized;
	int active;
	char title[256];
};

size_t
mak4_app_windows_from_cg(pid_t pid, CFArrayRef cg_windows,
                         CFStringRef (*copy_title)(uint32_t wid, void *ctx),
                         uint64_t (*space_fn)(uint32_t wid, void *ctx),
                         void *ctx, struct mak4_app_window *out, size_t cap);
size_t mak4_app_window_list(pid_t pid, int app_is_frontmost,
                            struct mak4_app_window *out, size_t cap);
int mak4_app_focus_window(pid_t pid, uint32_t wid);
int mak4_app_focus_window_by_title(pid_t pid, const char *title);
int mak4_app_is_unresponsive(pid_t pid);
int mak4_app_trigger_expose_hotkey(void);
