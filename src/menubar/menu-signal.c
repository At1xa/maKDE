#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#include "menu-signal.h"

void
mak4_menu_signal_clear(struct Mak4MenuSignal *state)
{
	if (state->port)
		CFRelease(state->port);
	if (state->service)
		CFRelease(state->service);
	if (state->bytes)
		CFRelease(state->bytes);
	state->port = NULL;
	state->service = NULL;
	state->bytes = NULL;
}

int
mak4_menu_signal_send(struct Mak4MenuSignal *state, CFStringRef service,
    uint64_t space)
{
	struct Mak4MenuWake wake = {space, (int32_t)getpid(), 0};
	SInt32 result;

	if (!state || !service || !space)
		return 0;
	if (!state->port || !CFMessagePortIsValid(state->port) ||
	    !state->service || !CFEqual(state->service, service)) {
		mak4_menu_signal_clear(state);
		state->port = CFMessagePortCreateRemote(NULL, service);
		if (!state->port)
			return 0;
		state->service = CFStringCreateCopy(NULL, service);
		if (!state->service) {
			mak4_menu_signal_clear(state);
			return 0;
		}
	}
	if (!state->bytes) {
		state->bytes = CFDataCreateMutable(NULL, sizeof(wake));
		if (!state->bytes)
			return 0;
		CFDataSetLength(state->bytes, sizeof(wake));
	}
	memcpy(CFDataGetMutableBytePtr(state->bytes), &wake, sizeof(wake));
	result = CFMessagePortSendRequest(state->port, 7, state->bytes, 0, 0,
	    NULL, NULL);
	if (result != kCFMessagePortSuccess)
		mak4_menu_signal_clear(state);
	return result == kCFMessagePortSuccess;
}

int
mak4_menu_signal_read(CFDataRef data, struct Mak4MenuWake *wake)
{
	struct Mak4MenuWake next;

	if (!data || !wake || CFDataGetLength(data) != sizeof(next))
		return 0;
	memcpy(&next, CFDataGetBytePtr(data), sizeof(next));
	if (!next.space || next.pid <= 0 || next.reserved)
		return 0;
	*wake = next;
	return 1;
}
