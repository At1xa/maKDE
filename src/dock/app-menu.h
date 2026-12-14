/* Requires CoreFoundation.h, mach/mach.h, stdint.h, and sys/types.h. */

enum {
	MKD_APP_MENU_COPY_MSG = 0x17aed,
	MKD_APP_MENU_DO_COMMAND_MSG = 0x17af6
};

const mach_port_t *mkd_app_menu_client_port_slot(void);
uint64_t mkd_app_menu_adjust_slot(uint64_t slot, uint64_t self_slide,
                                   uint64_t target_slide);
uint32_t mkd_app_menu_decode_dynamic_modifiers(uint32_t dynamic);
mach_port_t mkd_app_menu_take_port(pid_t pid);
mach_port_t mkd_app_menu_port_for_pid(pid_t pid);
void mkd_app_menu_invalidate_pid(pid_t pid);
size_t mkd_app_menu_port_count(void);
CFArrayRef mkd_app_menu_copy(mach_port_t port, mach_msg_timeout_t timeout);
int mkd_app_menu_perform_with_display(mach_port_t port, uint32_t command,
                                       uint64_t tag, uint32_t modifiers,
                                       int32_t display);
