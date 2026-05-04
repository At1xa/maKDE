#ifndef MAK4_MENU_STATUS_H
#define MAK4_MENU_STATUS_H

/* Requires stdint.h. */
struct mak4_menu_status {
	uint32_t (*front)(void *);
	void *(*info)(uint32_t, void *);
	void (*update)(uint32_t, void *, void *, double);
	void (*assign)(void *);
	void **session;
	uint32_t appearance;
	unsigned updates;
	void (*destroy_context)(void *);
	unsigned contexts;
};

#ifdef __cplusplus
extern "C" {
#endif
void mak4_menu_status_rebuild(struct mak4_menu_status *state, void *space);
#ifdef __cplusplus
}
#endif

#endif
