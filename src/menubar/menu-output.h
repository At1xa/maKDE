/* Requires stdint.h. */
typedef unsigned char (^Mak4MenuOutputTest)(void *);
unsigned mak4_menu_output_count(void (*walk)(void (^)(void *)));
void mak4_menu_output_recreate(void (*walk)(void (^)(void *)));
void mak4_menu_output_rebuild(void (*walk)(void (^)(void *)),
                              void (*rebuild)(int, Mak4MenuOutputTest));
int mak4_menu_output_prepare(void (*walk)(void (^)(void *)),
                             void (*set_needs)(void *, uint64_t),
                             uint64_t flags);
