#ifndef MAK4_MENU_SIGNAL_H
#define MAK4_MENU_SIGNAL_H

/* Requires CoreFoundation/CoreFoundation.h and stdint.h. Main thread only. */
struct Mak4MenuSignal {
	CFMessagePortRef port;
	CFStringRef service;
	CFMutableDataRef bytes;
};

struct Mak4MenuWake {
	uint64_t space;
	int32_t pid;
	uint32_t reserved;
};

#ifdef __cplusplus
extern "C" {
#endif
int mak4_menu_signal_send(struct Mak4MenuSignal *state, CFStringRef service,
    uint64_t space);
void mak4_menu_signal_clear(struct Mak4MenuSignal *state);
int mak4_menu_signal_read(CFDataRef data, struct Mak4MenuWake *wake);
#ifdef __cplusplus
}
#endif
#endif
