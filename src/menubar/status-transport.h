#ifndef MAK4_STATUS_TRANSPORT_H
#define MAK4_STATUS_TRANSPORT_H

/* Requires status-pixels.h and Blocks. Owner commands run on the main
 * CFRunLoop in default, event-tracking and modal modes. Host callbacks run
 * on the main queue. */
struct mak4_status_host;
struct mak4_status_owner;
struct mak4_status_retry {
	unsigned long generation;
	int pending;
};

#ifdef __cplusplus
extern "C" {
#endif
/* State outlives queued work; cancel before retiring a session. */
void mak4_status_retry_cancel(struct mak4_status_retry *retry);
void mak4_status_retry_schedule(struct mak4_status_retry *retry,
    void (*changed)(void));
struct mak4_status_host *mak4_status_host_start(const char *service,
    mach_port_t pixels, void (^connected)(pid_t, const char *),
    void (^message)(pid_t, const char *, const char *));
void mak4_status_host_stop(struct mak4_status_host *host);
void mak4_status_host_forget(struct mak4_status_host *host, pid_t pid);
int mak4_status_host_has(struct mak4_status_host *host, const char *name);
int mak4_status_host_has_pid(struct mak4_status_host *host, pid_t pid);
int mak4_status_owner_replace(struct mak4_status_owner **owner,
    const char *offered, const char *name,
    void (^command)(const char *, const char *));
/* Minus one: no capability. Zero: a known endpoint failed delivery. */
int mak4_status_host_command(struct mak4_status_host *host, const char *name,
    const char *command, const char *argument);
int mak4_status_host_command_pid(struct mak4_status_host *host, pid_t pid,
    const char *command, const char *argument);
int mak4_status_host_accepts(struct mak4_status_host *host, pid_t pid,
    mach_port_t control);
int mak4_status_host_retry(struct mak4_status_host *host, pid_t pid,
    mach_port_t control, uint64_t identity);
/* offered is borrowed; a successful session holds its own send reference. */
struct mak4_status_owner *mak4_status_owner_bind(mach_port_t offered,
    const char *name, void (^command)(const char *, const char *));
void mak4_status_owner_stop(struct mak4_status_owner *owner);
int mak4_status_owner_live(struct mak4_status_owner *owner);
int mak4_status_transport_available(struct mak4_status_owner *owner,
    const char *local, const char *service);
int mak4_status_owner_receiving(struct mak4_status_owner *owner);
kern_return_t mak4_status_owner_message(struct mak4_status_owner *owner,
    const char *command, const char *argument);
kern_return_t mak4_status_owner_publish(struct mak4_status_owner *owner,
    uint64_t identity, IOSurfaceRef candidate, IOSurfaceRef *current,
    int *published);
#ifdef __cplusplus
}
#endif
#endif
