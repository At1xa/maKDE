/* Requires CoreFoundation/CoreFoundation.h. */
CFStringRef mak4_control_name(const char *path, int pid);
/* 0: no endpoint; 1: delivered; negative: delivery error, never replay. */
int mak4_control_send(const char *endpoint, const char *command,
                      const char *argument, CFDataRef *reply);
int mak4_control_send_image(const char *path, int pid, const char *command,
                            const char *argument, CFDataRef *reply);
CFMessagePortRef mak4_menu_control_listen(const void *image,
                                          const char *(*call)(const char *,
                                                              const char *));
const char *mak4_command_reply(const char *name, const char *text);
