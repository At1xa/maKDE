#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static unsigned calls;
static SInt32 delivery;

static SInt32
sendrequest(CFMessagePortRef port, SInt32 message, CFDataRef request,
    CFTimeInterval send, CFTimeInterval receive, CFStringRef mode,
    CFDataRef *reply)
{
	(void)port;
	(void)message;
	(void)send;
	(void)receive;
	(void)mode;
	++calls;
	*reply = CFDataCreateCopy(NULL, request);
	return delivery;
}

#define CFMessagePortSendRequest sendrequest
#include "../src/menubar/control-client.c"
#undef CFMessagePortSendRequest

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: failed %s\n", \
                    __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

static CFDataRef
receive(CFMessagePortRef port, SInt32 message, CFDataRef data, void *context)
{
	(void)port;
	(void)message;
	(void)data;
	(void)context;
	abort();
}

int
main(void)
{
	const char expected[] = "remote-capability\0" "123\0";
	char endpoint[128];
	CFStringRef name;
	CFMessagePortRef local;
	CFDataRef reply;

	snprintf(endpoint, sizeof(endpoint), "org.mak4.control-test.%d",
	    getpid());
	CHECK(!mak4_control_send(endpoint, "set", "", &reply));
	CHECK(!reply && !calls);
	name = CFStringCreateWithCString(NULL, endpoint,
	    kCFStringEncodingUTF8);
	local = CFMessagePortCreateLocal(NULL, name, receive, NULL, NULL);
	CFRelease(name);
	CHECK(local);
	CHECK(mak4_control_send(endpoint, "remote-capability", "123",
	    &reply) == 1);
	CHECK(calls == 1 && reply);
	CHECK(CFDataGetLength(reply) == sizeof(expected) - 1);
	CHECK(!memcmp(CFDataGetBytePtr(reply), expected,
	    sizeof(expected) - 1));
	CFRelease(reply);
	delivery = kCFMessagePortReceiveTimeout;
	CHECK(mak4_control_send(endpoint, "set", "", &reply) == delivery);
	CHECK(!reply && calls == 2);
	delivery = kCFMessagePortSuccess;
	CHECK(mak4_control_send(endpoint, "restore", "", &reply) == 1);
	CHECK(reply && calls == 3);
	CFRelease(reply);
	CFMessagePortInvalidate(local);
	CFRelease(local);
	CHECK(!mak4_control_send(endpoint, "set", "", &reply));
	CHECK(!reply && calls == 3);
	puts("PASS: absent endpoint, capability framing, "
	    "timeout without replay, recovery and owner removal");
	return 0;
}
