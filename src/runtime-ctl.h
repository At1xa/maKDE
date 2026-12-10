/* Requires sys/types.h. */
int mak4_rt_load(const char *, const char *, int, char *const *, const char *,
                 const char *, pid_t);
int mak4_rt_run(const char *, const char *, const char *, int, int,
                char *const *);
void mak4_rt_tidy(const char *, const char *);
int mak4_rt_cli(int, char **);
