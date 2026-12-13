typedef void (*Mak4DockServerEventFn)(const char *event, void *ctx);
typedef void (*Mak4DockServerBadgeFn)(int pid, const char *label, int ver,
                                      void *ctx);
struct mak4_dock_server;
struct mak4_dock_server *mak4_dock_server_start(const char *service_name,
                                                Mak4DockServerEventFn event_cb,
                                                Mak4DockServerBadgeFn badge_cb,
                                                void *ctx, int *out_errno);
void mak4_dock_server_stop(struct mak4_dock_server *srv);
int mak4_dock_server_serving(const struct mak4_dock_server *srv);
