/*
 * Requires ApplicationServices, objc/runtime.h and stdint.h.
 */
extern AXError (*mkd_panel_host_ax_copy)(AXUIElementRef, CFStringRef,
                                          CFTypeRef *);
Class mkd_panel_host_class(void);
void *mkd_panel_host_field(id host, const char *name);
