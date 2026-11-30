/* Requires stdint.h. */
struct mak4_menu_context_ops;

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
	const struct mak4_menu_context_ops *context_ops;
};

void mak4_menu_status_rebuild(struct mak4_menu_status *state, void *space);
