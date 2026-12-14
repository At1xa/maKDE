typedef AXError (*mkd_menu_attribute)(AXUIElementRef, CFStringRef,
                                       CFTypeRef *);
struct mkd_menu_query;
struct mkd_menu_query *mkd_menu_query_start(pid_t, mkd_menu_attribute,
                                              void (^)(CFArrayRef));
void mkd_menu_query_stop(struct mkd_menu_query *);
