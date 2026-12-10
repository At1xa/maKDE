typedef void (*Mak4DockBadgesChangedFn)(id, void *);
typedef void (*Mak4DockBadgesDiedFn)(int, void *);
id mak4_dock_badges_create(const char *, const char *);
void mak4_dock_badges_set_changed(id, Mak4DockBadgesChangedFn, void *);
void mak4_dock_badges_set_died(id, Mak4DockBadgesDiedFn, void *);
int mak4_dock_badges_running(id);
int mak4_dock_badges_start(id, id *);
void mak4_dock_badges_stop(id);
