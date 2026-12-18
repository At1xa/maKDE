typedef void (*MkdDockBadgesChangedFn)(id, void *);
id mkd_dock_badges_create(const char *);
void mkd_dock_badges_set_changed(id, MkdDockBadgesChangedFn, void *);
int mkd_dock_badges_running(id);
int mkd_dock_badges_start(id, id *);
void mkd_dock_badges_stop(id);
