#ifndef MAK4_PANEL_PROCESS_H
#define MAK4_PANEL_PROCESS_H

#include <sys/types.h>

/*
 * A panel process record holds "PID START": the supervisor's PID and its
 * start time as "%a %b %e %H:%M:%S %Y" with runs of spaces collapsed.
 */
int mak4_panel_alive(const char *path);
int mak4_panel_stop(const char *path, int drain_ms);
int mak4_mach_service_alive(const char *name);
int mak4_panel_stop_matching(const char *exe_name, const char *arg_match,
                             int drain_ms);
pid_t mak4_panel_spawn(const char *path, const char *log, char *const argv[],
                       int timeout_ms, int serving);

#endif
