#ifndef MAK4_INJECT_API_H
#define MAK4_INJECT_API_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Empty command loads only; restore/verify never load a missing runtime. */
void mak4_inject_forget(pid_t pid);

int mak4_inject_run(pid_t pid, const char *path, const char *command,
    const char *argument, const char *token1, const char *token2,
    const char *entry, int existing_only, char *reply, size_t reply_cap,
    char *err, size_t err_cap);

/* Sets *owned before executing; cleanup then owns one target send reference. */
int mak4_inject_run_with_right(pid_t pid, const char *path,
    const char *command, const char *argument, const char *token,
    const char *entry, uint32_t task, uint32_t right, int *owned,
    char *reply, size_t reply_cap, char *err, size_t err_cap);

#ifdef __cplusplus
}
#endif
#endif
