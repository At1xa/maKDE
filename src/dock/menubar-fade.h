/* The KDE panel fades with Apple's menu bar in Mission Control, driven by the Dock. */
#ifndef MAK4_DOCK_MENUBAR_FADE_H
#define MAK4_DOCK_MENUBAR_FADE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

struct mak4_menubar_fade_stats {
	int active;
	unsigned long fades, clears, applied;
	float last_alpha, min_alpha;
	size_t windows;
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
