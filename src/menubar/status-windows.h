struct mak4_banner_slot {
	double x, y, w, h, edge, spacing;
	int valid;
};
typedef int (*mak4_banner_local_fn)(void *, struct mak4_banner_slot *);
typedef void (*mak4_banner_emit_fn)(const char *, const char *, const char *,
                                    const struct mak4_banner_slot *, void *);
typedef void (*mak4_banner_walk_fn)(mak4_banner_emit_fn, void *);
void mak4_status_banner_install(mak4_banner_local_fn, mak4_banner_walk_fn);
void mak4_status_banner_uninstall(int);
void mak4_status_banner_retire_guard(int);
void mak4_status_banner_publish_slots(void);
void mak4_status_banner_clear_slots(void);
const char *mak4_status_banner_state(void);
unsigned long mak4_status_banner_placements(void);
int mak4_status_banner_ready(void);
void *mak4_status_scene_windows(int *);
void *mak4_status_scene_representative(void *);
void mak4_status_scene_retire_window(void *);
void mak4_status_scene_restore_window(void *);
int mak4_status_scene_retired(void *);
void mak4_status_scene_set_retire(int, void (*)(void));
void mak4_status_agent_retire(void);
void mak4_status_agent_restore(void);
int mak4_status_agent_ready(void);
unsigned long mak4_status_agent_sky_hits(void);
void mak4_status_compact_memory(int);
void mak4_status_compact_cancel(void);
void *mak4_status_scene_item(void *);
int mak4_status_scene_window(void *);
int mak4_status_scene_press(void *, int);
int mak4_status_scene_builtin(const char *);
const char *mak4_status_scene_applet(const char *);
#ifdef _OBJC_RUNTIME_H
struct mak4_addhook {
	Class type;
	IMP orig;
	int added, hooked;
};
int mak4_addhook_set(struct mak4_addhook *, Class, const char *, const char *,
                     IMP);
IMP mak4_addhook_next(const struct mak4_addhook *, SEL);
void mak4_addhook_rm(struct mak4_addhook *, const char *, IMP, int);
id mak4_obj_getter(id, const char *);
#endif
