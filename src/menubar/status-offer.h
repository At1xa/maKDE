#ifndef MAK4_STATUS_OFFER_H
#define MAK4_STATUS_OFFER_H

/* Requires mach/mach.h, sys/types.h and Blocks. */
#ifdef __cplusplus
extern "C" {
#endif
/* Negative callback results leave the right for possibly unfinished work. */
kern_return_t mak4_status_offer(pid_t pid, const char *service,
    int (^bind)(mach_port_t));
#ifdef __cplusplus
}
#endif
#endif
