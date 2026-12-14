/*
 * Requires ApplicationServices, objc/runtime.h and stdint.h.
 */
extern AXError (*mak4_panel_host_ax_copy)(AXUIElementRef, CFStringRef,
                                          CFTypeRef *);
Class mak4_panel_host_class(void);
void *mak4_panel_host_field(id host, const char *name);
