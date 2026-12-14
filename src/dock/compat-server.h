typedef void (*MkdDockServerEventFn)(const char *event, void *ctx);
typedef void (*MkdDockServerBadgeFn)(int pid, const char *label, int ver,
                                      void *ctx);
struct mkd_dock_server;
struct mkd_dock_server *mkd_dock_server_start(const char *service_name,
                                                MkdDockServerEventFn event_cb,
                                                MkdDockServerBadgeFn badge_cb,
                                                void *ctx, int *out_errno);
void mkd_dock_server_stop(struct mkd_dock_server *srv);
