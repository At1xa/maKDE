/* Observe menu-bar overrides to drive the overview wallpaper blur. */
#ifndef MAK4_DOCK_MENUBAR_FADE_H
#define MAK4_DOCK_MENUBAR_FADE_H

#ifdef __cplusplus
extern "C" {
#endif

struct mak4_menubar_fade_stats {
	int active;
	unsigned long fades, clears;
};

int mak4_menubar_fade_active(void);
int mak4_menubar_fade_install(void);
void mak4_menubar_fade_restore(void);
const char *mak4_menubar_fade_error(void);
void mak4_menubar_fade_stats(struct mak4_menubar_fade_stats *out);

#ifdef __cplusplus
}
#endif

#endif
