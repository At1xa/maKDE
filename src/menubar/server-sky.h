/* WindowServer SkyLight hooks, output gate, companions, visibility, status,
 * tracking and window-drag exclusion. Requires CGGeometry/stddef/stdint/stdio.
 */
struct mak4_menu_context_ops {
	void *queue;
	void (*debounce)(void *, double);
	void (*deschedule)(void *, void (*)(void *, double), void *);
};
struct mak4_menu_status {
	uint32_t appearance;
	unsigned updates, contexts;
	const struct mak4_menu_context_ops *context_ops;
};
typedef void (*Mak4ServerPatch)(uint32_t *, const uint32_t *, size_t);
extern char mak4_server_pmsg[128];
#define mak4_server_patch_clear() (mak4_server_pmsg[0] = 0)
#define mak4_server_patch_error() (mak4_server_pmsg[0] ? mak4_server_pmsg : 0)
unsigned mak4_menu_context_count(void (*)(void (^)(void *)));
int mak4_menu_context_clear_ops(void *, const struct mak4_menu_context_ops *);
void mak4_server_patch(uint32_t *, const uint32_t *, size_t);
int mak4_server_cmd(const char *, FILE *, const char **);
int mak4_window_drag_installed(void);
#define mak4_menu_status_hooked(s) mak4_code_is_jump(s)
int mak4_menu_status_hook_owns(const uint32_t *);
const char *mak4_menu_status_hook(uint32_t *, const uint32_t[4],
                                  struct mak4_menu_status *, Mak4ServerPatch);
int mak4_sky_text(const uint32_t **, size_t *, const char **);
void (*mak4_sky_space_walk(const char **))(void (^)(void *));
void (*mak4_sky_rebuild_entry(const char **))(void);
