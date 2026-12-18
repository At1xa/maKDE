/* Switch, list or inspect KDE Plasma themes and cached runtime assets. */
extern int (*theme_exec_hook)(char *const *av, char *const *ep,
                              const char *lg, int vb);
int mkd_theme_switch(const char *root, const char *self, const char *settings,
                      int argc, char **argv);
