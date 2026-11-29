/*
 * System banner placement and agent visibility across MenuBarAgent and
 * ControlCenter.
 */

struct mak4_banner_slot {
	double x, y, w, h;
	double edge;
	double spacing;
	int valid;
};

typedef int (*mak4_banner_local_fn)(void *window,
                                    struct mak4_banner_slot *out);
typedef void (*mak4_banner_emit_fn)(const char *applet, const char *scene,
                                    const char *autosave,
                                    const struct mak4_banner_slot *slot,
                                    void *ctx);
typedef void (*mak4_banner_walk_fn)(mak4_banner_emit_fn emit, void *ctx);

/* Hooks system banner windows and enables cross-process tray slot sync. */
void mak4_status_banner_install(mak4_banner_local_fn local_lookup,
                                mak4_banner_walk_fn walk_slots);
/* Removes observers, restores banner windows, and detaches hooks on final. */
void mak4_status_banner_uninstall(int final);
/* Guards active banner windows from orderOut and term during agent retire. */
void mak4_status_banner_retire_guard(int active);
/* Collects current tray slots and broadcasts updates across processes. */
void mak4_status_banner_publish_slots(void);
/* Clears published local tray slots before status restoration. */
void mak4_status_banner_clear_slots(void);
/* Returns "on", "off", or "unavailable". */
const char *mak4_status_banner_state(void);
/* Returns count of anchored banner placements since the last install. */
unsigned long mak4_status_banner_placements(void);
/* Nonzero once all banner hooks, observers, and retained state are clear. */
int mak4_status_banner_ready(void);
