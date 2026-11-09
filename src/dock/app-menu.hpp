// App Dock menus without the Dock (mak4-dock(7), App Dock menus).
#pragma once
#import <Foundation/Foundation.h>
#include <map>
#include "app-menu.h"

namespace appMenu {
constexpr mach_msg_id_t copyAppMenu = MAK4_APP_MENU_COPY_MSG;
constexpr mach_msg_id_t doMenuCommand = MAK4_APP_MENU_DO_COMMAND_MSG;
using MenuCommand = mak4_app_menu_command;
static_assert(sizeof(MenuCommand) == 56, "DoMenuCommandWithDisplay request");

inline const mach_port_t *clientPortSlot() { return mak4_app_menu_client_port_slot(); }
inline mach_port_t takePort(pid_t pid) { return mak4_app_menu_take_port(pid); }

class Registry {
    std::map<pid_t, mach_port_t> ports;
    void drop(pid_t pid) {
        auto found = ports.find(pid);
        if (found == ports.end()) return;
        mach_port_deallocate(mach_task_self(), found->second);
        ports.erase(found);
    }
public:
    mach_port_t port(pid_t pid) {
        auto found = ports.find(pid);
        mach_port_type_t type = 0;
        if (found != ports.end() &&
            (mach_port_type(mach_task_self(), found->second, &type) ||
             (type & MACH_PORT_TYPE_DEAD_NAME)))
            drop(pid);
        found = ports.find(pid);
        if (found != ports.end()) return found->second;
        mach_port_t taken = takePort(pid);
        if (taken) ports[pid] = taken;
        return taken;
    }
    size_t count() const { return ports.size(); }
};
inline Registry &registry() { static Registry shared; return shared; }

inline NSArray *copy(mach_port_t port, mach_msg_timeout_t timeout) {
    return CFBridgingRelease(mak4_app_menu_copy(port, timeout));
}
inline bool perform(mach_port_t port, uint32_t command, uint64_t tag) {
    return mak4_app_menu_perform(port, command, tag) != 0;
}
}
