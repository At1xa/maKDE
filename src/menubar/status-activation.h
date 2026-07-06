#ifndef MAK4_STATUS_ACTIVATION_H
#define MAK4_STATUS_ACTIVATION_H

/* Requires stddef.h, stdint.h and objc/runtime.h.
 * Zero-initialize the bridge. */
struct mak4_status_activation {
	uintptr_t base;
	ptrdiff_t module_offset;
	void *(*weak_init)(void *, void *);
	void (*weak_destroy)(void *);
	void (*activate)(void *, void *);
	Class item_class;
};

#ifdef __cplusplus
extern "C" {
#endif

int mak4_status_activation_admit(struct mak4_status_activation *bridge);
int mak4_status_activation_ready(struct mak4_status_activation *bridge,
    id item);
int mak4_status_activation_press(struct mak4_status_activation *bridge,
    id item);

#ifdef __cplusplus
}
#endif
#endif
