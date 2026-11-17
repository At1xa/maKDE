/* Requires stddef.h and stdint.h. */

enum {
	MKD_CONTINUATION_ALLOC = 1,
	MKD_CONTINUATION_EXEC
};

const char *mkd_code_page_patch(uint32_t *target, const uint32_t *words,
                                 size_t count, int *kernel_error);
int mkd_code_page_continuation(const uint32_t original[4], uintptr_t next,
                                void **page);
void *mkd_code_sign_fn(const void *fn);
void mkd_code_jump_words(uint32_t out[4], const void *fn);
int mkd_code_is_jump(const uint32_t *site);
int mkd_code_jumps_to(const uint32_t *site, const void *fn);
const char *mkd_code_continuation_err(const uint32_t orig[4], uintptr_t next,
                                      void **page, const char *who);
void mkd_code_page_free(void **page);
