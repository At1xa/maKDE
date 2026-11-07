#ifndef MAK4_MENU_OUTPUT_H
#define MAK4_MENU_OUTPUT_H

#ifdef __cplusplus
extern "C" {
#endif
unsigned mak4_menu_output_count(void (*walk)(void (^)(void *)));
void mak4_menu_output_recreate(void (*walk)(void (^)(void *)));
#ifdef __cplusplus
}
#endif

#endif
