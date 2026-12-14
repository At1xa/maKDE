/* Requires stddef.h. */
int theme_run(const char *root, const char *verb, int argc, char **argv);
int theme_active(void);
char *mak4_resolve_icon_table(const char *root, const char *icon_theme,
                              const char *const *search_dirs, size_t nsearch);
