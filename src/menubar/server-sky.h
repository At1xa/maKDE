/* WindowServer SkyLight hooks, output gate, companions, visibility, status,
 * tracking and window-drag exclusion. Requires CGGeometry/stddef/stdint/stdio.
 */
struct mkd_menu_context_ops {
	void *queue;
	void (*debounce)(void *, double);
	void (*deschedule)(void *, void (*)(void *, double), void *);
};
struct mkd_menu_status {
	uint32_t appearance;
	unsigned reserved, contexts;
	const struct mkd_menu_context_ops *context_ops;
};
typedef void (*MkdServerPatch)(uint32_t *, const uint32_t *, size_t);
extern char mkd_server_pmsg[128];
#define mkd_server_patch_clear() (mkd_server_pmsg[0] = 0)
#define mkd_server_patch_error() (mkd_server_pmsg[0] ? mkd_server_pmsg : 0)
unsigned mkd_menu_context_count(void (*)(void (^)(void *)));
int mkd_menu_context_clear_ops(void *, const struct mkd_menu_context_ops *);
void mkd_server_patch(uint32_t *, const uint32_t *, size_t);
void mkd_server_restore_patch(uint32_t *, const uint32_t *, size_t);
int mkd_server_cmd(const char *, FILE *, const char **);
#define mkd_menu_status_hooked(s) mkd_code_is_jump(s)
int mkd_menu_status_hook_owns(const uint32_t *);
const char *mkd_menu_status_hook(uint32_t *, const uint32_t[4],
                                  struct mkd_menu_status *, MkdServerPatch);
int mkd_sky_text(const uint32_t **, size_t *, const char **);
void mkd_sky_prewarm(void);
void (*mkd_sky_space_walk(const char **))(void (^)(void *));
void (*mkd_sky_rebuild_entry(const char **))(void);
int mkd_sky_installed(void);
void mkd_sky_destroy(void);
