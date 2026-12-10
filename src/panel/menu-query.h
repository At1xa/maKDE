typedef AXError (*mak4_menu_attribute)(AXUIElementRef, CFStringRef,
                                       CFTypeRef *);
struct mak4_menu_query;
struct mak4_menu_query *mak4_menu_query_start(pid_t, mak4_menu_attribute,
                                              void (^)(CFArrayRef));
void mak4_menu_query_stop(struct mak4_menu_query *);
