#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>

static unsigned calls;
static SInt32 delivery;

static SInt32 sendrequest(CFMessagePortRef p, SInt32 m, CFDataRef req, CFTimeInterval s, CFTimeInterval r, CFStringRef mode, CFDataRef *rep) {
	(void)p; (void)m; (void)s; (void)r; (void)mode;
	++calls; *rep = CFDataCreateCopy(NULL, req); return delivery;
}
#define CFMessagePortSendRequest sendrequest
#include "../src/menubar/control-client.c"
#undef CFMessagePortSendRequest

static CFDataRef receive(CFMessagePortRef p, SInt32 m, CFDataRef d, void *c) { (void)p; (void)m; (void)d; (void)c; abort(); }

int main(void) {
	const char expected[] = "remote-capability\0" "123\0";
	char endpoint[128];
	CFStringRef name;
	CFMessagePortRef local;
	CFDataRef reply;

	snprintf(endpoint, sizeof(endpoint), "org.mak4.control-test.%d", getpid());
	CHECK(!mak4_control_send(endpoint, "set", "", &reply) && !reply && !calls);
	name = CFStringCreateWithCString(NULL, endpoint, kCFStringEncodingUTF8);
	local = CFMessagePortCreateLocal(NULL, name, receive, NULL, NULL);
	CFRelease(name);
	CHECK(local && mak4_control_send(endpoint, "remote-capability", "123", &reply) == 1 && calls == 1 && reply &&
	    CFDataGetLength(reply) == sizeof(expected) - 1 && !memcmp(CFDataGetBytePtr(reply), expected, sizeof(expected) - 1));
	CFRelease(reply);
	delivery = kCFMessagePortReceiveTimeout;
	CHECK(mak4_control_send(endpoint, "set", "", &reply) == delivery && !reply && calls == 2);
	delivery = kCFMessagePortSuccess;
	CHECK(mak4_control_send(endpoint, "restore", "", &reply) == 1 && reply && calls == 3);
	CFRelease(reply);
	CFMessagePortInvalidate(local); CFRelease(local);
	CHECK(!mak4_control_send(endpoint, "set", "", &reply) && !reply && calls == 3);
	puts("PASS: absent endpoint, capability framing, timeout without replay, recovery and owner removal");
	return 0;
}
