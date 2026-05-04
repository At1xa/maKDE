#ifndef MAK4_MENU_CONTEXT_H
#define MAK4_MENU_CONTEXT_H

#ifdef __cplusplus
extern "C" {
#endif
unsigned mak4_menu_context_count(void (*walk)(void (^)(void *)));
int mak4_menu_context_clear(void *space, void (*destroy)(void *));
#ifdef __cplusplus
}
#endif

#endif
