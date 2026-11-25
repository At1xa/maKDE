#ifndef MAK4_STATUS_RECORD_H
#define MAK4_STATUS_RECORD_H

#include <stdint.h>
#include <sys/types.h>

uint64_t mak4_status_owner_birth(pid_t pid);
int mak4_status_record_forget(const char *path, pid_t pid);
int mak4_status_record_add(const char *path, pid_t pid);
#endif
