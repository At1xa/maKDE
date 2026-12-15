/* Requires stddef.h. */
int theme_run(const char *root, const char *verb, int argc, char **argv);
int theme_active(void);
int theme_active_in(const char *root);
char *mkd_resolve_icon_table(const char *root, const char *icon_theme,
                             const char *const *search_dirs, size_t nsearch);
int mkd_kde_resolve_setting(const char *env_name, const char *lnf_section,
                            const char *lnf_key, const char *default_value,
                            char *out, size_t size);
int elevate_run(char *const argv[], int quiet_stdout);
