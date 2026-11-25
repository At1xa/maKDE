#ifndef MAK4_MENU_OUTPUT_H
#define MAK4_MENU_OUTPUT_H

typedef _Bool (^Mak4MenuOutputTest)(void *);
unsigned mak4_menu_output_count(void (*walk)(void (^)(void *)));
void mak4_menu_output_recreate(void (*walk)(void (^)(void *)));
void mak4_menu_output_rebuild(void (*walk)(void (^)(void *)),
    void (*rebuild)(int, Mak4MenuOutputTest));

#endif
