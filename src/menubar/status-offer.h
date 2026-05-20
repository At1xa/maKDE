#ifndef MAK4_STATUS_OFFER_H
#define MAK4_STATUS_OFFER_H

/* Requires mach/mach.h, sys/types.h and Blocks. */
#ifdef __cplusplus
extern "C" {
#endif
/* TASK is borrowed for the callback; set *owned on completion ownership. */
/* A negative result without transfer retains the right for pending work. */
kern_return_t mak4_status_offer(pid_t pid, const char *service,
    int (^bind)(mach_port_t, task_t task, int *owned));
#ifdef __cplusplus
}
#endif
#endif
