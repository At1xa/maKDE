/* Requires status-pixels.h and Blocks. */
struct mak4_status_host;
struct mak4_status_owner;
struct mak4_status_retry {
	unsigned long generation;
	int pending;
};

void mak4_status_retry_cancel(struct mak4_status_retry *);
void mak4_status_retry_schedule(struct mak4_status_retry *, void (*)(void));
struct mak4_status_host *mak4_status_host_start(const char *, mach_port_t,
                                                void (^)(pid_t, const char *),
                                                void (^)(pid_t, const char *,
                                                         const char *));
void mak4_status_host_stop(struct mak4_status_host *);
void mak4_status_host_forget(struct mak4_status_host *, pid_t);
int mak4_status_host_has(struct mak4_status_host *, const char *);
int mak4_status_host_has_pid(struct mak4_status_host *, pid_t);
int mak4_status_host_command(struct mak4_status_host *, const char *,
                             const char *, const char *);
int mak4_status_host_command_pid(struct mak4_status_host *, pid_t,
                                 const char *, const char *);
int mak4_status_host_accepts(struct mak4_status_host *, pid_t, mach_port_t);
int mak4_status_host_retry(struct mak4_status_host *, pid_t, mach_port_t,
                           uint64_t);
struct mak4_status_owner *mak4_status_owner_bind(mach_port_t, const char *,
                                                 void (^)(const char *,
                                                          const char *));
int mak4_status_owner_replace(struct mak4_status_owner **, const char *,
                              const char *,
                              void (^)(const char *, const char *));
void mak4_status_owner_stop(struct mak4_status_owner *);
int mak4_status_owner_live(struct mak4_status_owner *);
int mak4_status_transport_available(struct mak4_status_owner *, const char *,
                                    const char *);
int mak4_status_owner_receiving(struct mak4_status_owner *);
kern_return_t mak4_status_owner_message(struct mak4_status_owner *,
                                        const char *, const char *);
kern_return_t mak4_status_owner_publish(struct mak4_status_owner *, uint64_t,
                                        IOSurfaceRef, IOSurfaceRef *, int *);
