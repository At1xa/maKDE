#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "../src/menubar/menu-signal.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

static unsigned received;

static CFDataRef
receive(CFMessagePortRef port, SInt32 message, CFDataRef data, void *context)
{
	struct Mak4MenuWake wake;

	(void)port;
	(void)context;
	CHECK(message == 7 && mak4_menu_signal_read(data, &wake));
	CHECK(wake.pid == getpid() &&
	    wake.space == (received % 2 ? 717 : 716));
	++received;
	return NULL;
}

static void
pump(unsigned expected)
{
	unsigned i;

	for (i = 0; i < 100 && received < expected; ++i)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
	CHECK(received == expected);
}

int
main(void)
{
	struct Mak4MenuSignal state = {0};
	struct Mak4MenuWake bad = {716, 1, 1}, wake = {99, 2, 0};
	CFStringRef name;
	CFMessagePortRef local;
	CFRunLoopSourceRef source;
	CFDataRef data;
	CFMutableDataRef buffer;
	unsigned i;

	name = CFStringCreateWithFormat(NULL, NULL,
	    CFSTR("org.mak4.test.menu-signal.%d"), getpid());
	CHECK(!mak4_menu_signal_send(&state, name, 716));
	for (i = 0; i < 2; ++i) {
		local = CFMessagePortCreateLocal(NULL, name, receive,
		    NULL, NULL);
		CHECK(local);
		source = CFMessagePortCreateRunLoopSource(NULL, local, 0);
		CHECK(source);
		CFRunLoopAddSource(CFRunLoopGetMain(), source,
		    kCFRunLoopCommonModes);
		CHECK(mak4_menu_signal_send(&state, name, 716));
		buffer = state.bytes;
		CHECK(mak4_menu_signal_send(&state, name, 717));
		CHECK(state.bytes == buffer);
		pump(i * 2 + 2);
		CFRunLoopRemoveSource(CFRunLoopGetMain(), source,
		    kCFRunLoopCommonModes);
		CFRelease(source);
		CFMessagePortInvalidate(local);
		CFRelease(local);
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
		CHECK(!mak4_menu_signal_send(&state, name, 716));
	}
	data = CFDataCreate(NULL, (const UInt8 *)&bad, sizeof(bad));
	CHECK(!mak4_menu_signal_read(data, &wake) && wake.space == 99);
	CFRelease(data);
	data = CFDataCreate(NULL, (const UInt8 *)&bad, sizeof(bad) - 1);
	CHECK(!mak4_menu_signal_read(data, &wake));
	CFRelease(data);
	mak4_menu_signal_clear(&state);
	mak4_menu_signal_clear(&state);
	CHECK(!state.port && !state.service && !state.bytes);
	CFRelease(name);
	puts("PASS: binary reveal wake-up, absent endpoint recovery, restart, "
	    "malformed packet rejection and repeated cleanup");
	return 0;
}
