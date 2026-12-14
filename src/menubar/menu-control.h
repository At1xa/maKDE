/* Requires CoreFoundation. */
CFMessagePortRef mkd_menu_control_listen(const void *image,
                                          const char *(*call)(const char *,
                                                              const char *));
