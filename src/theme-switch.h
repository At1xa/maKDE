/* Switch, list or inspect KDE Plasma themes and cached runtime assets. */
enum {
	MKD_RELOAD_PANEL = 1U << 0,
	MKD_RELOAD_MENUBAR = 1U << 1,
	MKD_RELOAD_DOCK_BG = 1U << 2,
	MKD_RELOAD_DOCK_FINDER = 1U << 3,
	MKD_RELOAD_DOCK_TRASH = 1U << 4,
	MKD_RELOAD_FINDER_PREVIEWS = 1U << 5,
	MKD_RELOAD_BUTTONS = 1U << 6,
	MKD_RELOAD_ICONS = 1U << 7,
	MKD_RELOAD_ALL = 0xFFU
};

extern int (*theme_exec_hook)(char *const *av, char *const *ep, const char *lg,
                              int vb);
int mkd_reload_active(const char *self, const char *dock_state,
                      const char *settings, unsigned mask, int stop_first,
                      const char *log_path, int verbose, int *reloaded);
int mkd_theme_switch(const char *root, const char *self, const char *settings,
                     int argc, char **argv);
