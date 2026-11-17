/* Requires CoreFoundation/CoreFoundation.h. */
CFStringRef mkd_control_name(const char *path, int pid);
/* 0: no endpoint; 1: delivered; negative: delivery error, never replay. */
int mkd_control_send_image(const char *path, int pid, const char *command,
                            const char *argument, CFDataRef *reply);
CFMessagePortRef mkd_menu_control_listen(const void *image,
                                          const char *(*call)(const char *,
                                                              const char *));
const char *mkd_command_reply(const char *name, const char *text);

static inline void
mkd_rl_add_source_all(CFRunLoopSourceRef s)
{
	CFRunLoopRef rl = CFRunLoopGetMain();
	CFRunLoopAddSource(rl, s, kCFRunLoopCommonModes);
	CFRunLoopAddSource(rl, s, CFSTR("NSEventTrackingRunLoopMode"));
	CFRunLoopAddSource(rl, s, CFSTR("NSModalPanelRunLoopMode"));
}
