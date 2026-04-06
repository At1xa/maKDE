/* App Dock menus without the Dock (mak4-dock(7), App Dock menus). */
#ifndef MAK4_DOCK_APP_MENU_H
#define MAK4_DOCK_APP_MENU_H

#include <CoreFoundation/CoreFoundation.h>
#include <mach/mach.h>
#include <mach/ndr.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	MAK4_APP_MENU_COPY_MSG = 0x17aed,
	MAK4_APP_MENU_DO_COMMAND_MSG = 0x17af6
};

#pragma pack(push, 4)
struct mak4_app_menu_command {
	mach_msg_header_t header;
	NDR_record_t ndr;
	uint32_t command;
	uint64_t tag;
	uint32_t unused[2];
	int32_t display;
};
#pragma pack(pop)

const mach_port_t *mak4_app_menu_client_port_slot(void);
mach_port_t mak4_app_menu_take_port(pid_t pid);
mach_port_t mak4_app_menu_port_for_pid(pid_t pid);
size_t mak4_app_menu_port_count(void);
CFArrayRef mak4_app_menu_copy(mach_port_t port, mach_msg_timeout_t timeout);
int mak4_app_menu_perform(mach_port_t port, uint32_t command, uint64_t tag);

#ifdef __cplusplus
}
#endif

#endif
