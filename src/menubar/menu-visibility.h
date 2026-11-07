#ifndef MAK4_MENU_VISIBILITY_H
#define MAK4_MENU_VISIBILITY_H

struct mak4_menu_visibility {
	void **session;
	int (*stationary)(void *);
	unsigned answers, visible;
};

#ifdef __cplusplus
extern "C" {
#endif
int mak4_menu_visibility_answer(struct mak4_menu_visibility *state,
    void *space);
#ifdef __cplusplus
}
#endif

#endif
