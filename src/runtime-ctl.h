/* Requires sys/types.h. */
int mkd_rt_load(const char *, const char *, int, char *const *, const char *,
                 const char *, pid_t);
int mkd_rt_run(const char *, const char *, const char *, int, int,
                char *const *);
void mkd_rt_tidy(const char *, const char *);
int mkd_rt_cli(int, char **);
