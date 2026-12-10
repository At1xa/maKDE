/* Native arm64e Mach loader, launch waiter and deferred reclaimer. */
void mak4_inject_forget(pid_t pid);
int mak4_inject_run(pid_t pid, const char *path, const char *cmd,
                    const char *arg, const char *tok1, const char *tok2,
                    const char *entry, int existing_only, char *rep,
                    size_t rep_cap, char *err, size_t err_cap);
int mak4_inject_run_with_right(pid_t pid, const char *path, const char *cmd,
                               const char *arg, const char *tok,
                               const char *entry, uint32_t task,
                               uint32_t right, int *owned, char *rep,
                               size_t rep_cap, char *err, size_t err_cap);
pid_t mak4_launch_wait(const char *name, pid_t old, int timeout,
                       const char **error);
int mak4_inject_reclaim(pid_t pid, uint64_t birth, uint64_t code,
                        uint64_t code_sz, uint64_t data, uint64_t data_sz,
                        uint32_t offered, uint64_t bootstrap, uint64_t stack,
                        uint64_t stack_sz);
