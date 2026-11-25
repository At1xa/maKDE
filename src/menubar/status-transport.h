/* Requires status-pixels.h and Blocks. */
struct mkd_status_host;
struct mkd_status_owner;
struct mkd_status_retry {
	unsigned long generation;
	int pending;
};

void mkd_status_retry_cancel(struct mkd_status_retry *);
void mkd_status_retry_schedule(struct mkd_status_retry *, void (*)(void));
struct mkd_status_host *mkd_status_host_start(const char *, mach_port_t,
                                                void (^)(pid_t, const char *),
                                                void (^)(pid_t, const char *,
                                                         const char *));
void mkd_status_host_stop(struct mkd_status_host *);
void mkd_status_host_forget(struct mkd_status_host *, pid_t);
int mkd_status_host_has(struct mkd_status_host *, const char *);
int mkd_status_host_has_pid(struct mkd_status_host *, pid_t);
int mkd_status_host_command(struct mkd_status_host *, const char *,
                             const char *, const char *);
int mkd_status_host_command_pid(struct mkd_status_host *, pid_t,
                                 const char *, const char *);
int mkd_status_host_accepts(struct mkd_status_host *, pid_t, mach_port_t);
int mkd_status_host_retry(struct mkd_status_host *, pid_t, mach_port_t,
                           uint64_t);
struct mkd_status_owner *mkd_status_owner_bind(mach_port_t, const char *,
                                                 void (^)(const char *,
                                                          const char *));
int mkd_status_owner_replace(struct mkd_status_owner **, const char *,
                              const char *,
                              void (^)(const char *, const char *));
void mkd_status_owner_stop(struct mkd_status_owner *);
int mkd_status_owner_live(struct mkd_status_owner *);
int mkd_status_transport_available(struct mkd_status_owner *, const char *,
                                    const char *);
int mkd_status_owner_receiving(struct mkd_status_owner *);
kern_return_t mkd_status_owner_message(struct mkd_status_owner *,
                                        const char *, const char *);
kern_return_t mkd_status_owner_publish(struct mkd_status_owner *, uint64_t,
                                        IOSurfaceRef, IOSurfaceRef *, int *);
