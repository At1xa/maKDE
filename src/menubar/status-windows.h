struct mkd_banner_slot {
	double x, y, w, h, edge, spacing;
	int valid;
};
typedef int (*mkd_banner_local_fn)(void *, struct mkd_banner_slot *);
typedef void (*mkd_banner_emit_fn)(const char *, const char *, const char *,
                                    const struct mkd_banner_slot *, void *);
typedef void (*mkd_banner_walk_fn)(mkd_banner_emit_fn, void *);
typedef void (*mkd_banner_pub_fn)(const char *);
void mkd_status_banner_install(mkd_banner_local_fn, mkd_banner_walk_fn,
                               mkd_banner_pub_fn);
void mkd_status_banner_uninstall(int);
void mkd_status_banner_retire_guard(int);
void mkd_status_banner_publish_slots(void);
void mkd_status_banner_republish(void);
void mkd_status_banner_clear_slots(void);
void mkd_status_banner_apply_slots(const char *);
const char *mkd_status_banner_state(void);
unsigned long mkd_status_banner_placements(void);
int mkd_status_banner_ready(void);
void *mkd_status_scene_windows(int *);
void *mkd_status_scene_representative(void *);
void mkd_status_scene_retire_window(void *);
void mkd_status_scene_restore_window(void *);
int mkd_status_scene_retired(void *);
void mkd_status_scene_set_retire(int, void (*)(void));
void mkd_status_agent_retire(void);
void mkd_status_agent_restore(void);
int mkd_status_agent_ready(void);
unsigned long mkd_status_agent_sky_hits(void);
void mkd_status_compact_memory(int);
void mkd_status_compact_cancel(void);
void *mkd_status_scene_item(void *);
int mkd_status_scene_window(void *);
int mkd_status_scene_press(void *, int);
int mkd_status_scene_builtin(const char *);
const char *mkd_status_scene_applet(const char *);
const char *mkd_status_scene_applet_labeled(const char *, const char *);
#ifdef _OBJC_RUNTIME_H
id mkd_obj_getter(id, const char *);
void *mkd_status_mbc_env_find(void *wc, ptrdiff_t env_off, ptrdiff_t end_off,
                              Class cls, size_t min_sz, void **next_out);
#endif
