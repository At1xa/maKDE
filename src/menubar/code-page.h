#ifndef MAK4_CODE_PAGE_H
#define MAK4_CODE_PAGE_H

/* Requires stddef.h and stdint.h. */
#ifdef __cplusplus
extern "C" {
#endif
const char *mak4_code_page_patch(uint32_t *target, const uint32_t *words,
    size_t count, int *kernel_error);
#ifdef __cplusplus
}
#endif

#endif
