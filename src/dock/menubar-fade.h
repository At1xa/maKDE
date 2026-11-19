/* Requires stddef.h. */
struct mkd_menubar_fade_stats {
	int active;
	unsigned long fades, clears, applied;
	float last_alpha, min_alpha;
	size_t windows;
};

typedef void (*mkd_menubar_fade_observer)(int active);

int mkd_menubar_fade_active(void);
int mkd_menubar_fade_attached(void);
int mkd_menubar_fade_install(void);
void mkd_menubar_fade_restore(void);
void mkd_menubar_fade_set_observer(mkd_menubar_fade_observer observer);
const char *mkd_menubar_fade_error(void);
void mkd_menubar_fade_stats(struct mkd_menubar_fade_stats *out);
