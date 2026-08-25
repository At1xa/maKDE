#ifndef MAK4_MENU_QUERY_H
#define MAK4_MENU_QUERY_H

/* Requires ApplicationServices. Completion runs on the main queue. */
#ifdef __cplusplus
extern "C" {
#endif
typedef AXError (*mak4_menu_attribute)(AXUIElementRef, CFStringRef,
    CFTypeRef *);
struct mak4_menu_query;
/* Caller releases the array. The reader permits own-process fixtures. */
CFArrayRef mak4_menu_query_items(AXUIElementRef, mak4_menu_attribute);
struct mak4_menu_query *mak4_menu_query_start(pid_t, mak4_menu_attribute,
    void (^finished)(CFArrayRef));
void mak4_menu_query_stop(struct mak4_menu_query *);
#ifdef __cplusplus
}
#endif
#endif
