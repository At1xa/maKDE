#ifndef MAK4_SERVER_SKYLIGHT_H
#define MAK4_SERVER_SKYLIGHT_H

/* Requires stddef.h and stdint.h. */
struct mak4_skylight_routine {
	uint64_t address;
	uint32_t words[4];
};

#ifdef __cplusplus
extern "C" {
#endif
intptr_t mak4_skylight_slide(void);
int mak4_skylight_text(const uint32_t **start, size_t *count);
void *mak4_skylight_sign_fn(const void *code);
void *mak4_skylight_resolve(const struct mak4_skylight_routine *routine,
    const char **error);
#ifdef __cplusplus
}
#endif

#endif
