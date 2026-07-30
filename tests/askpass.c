#include <CoreFoundation/CoreFoundation.h>
#include <Security/AuthSession.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static OSStatus session(SecuritySessionId, SecuritySessionId *,
    SessionAttributeBits *);
static CFUserNotificationRef create(CFAllocatorRef, CFTimeInterval,
    CFOptionFlags, SInt32 *, CFDictionaryRef);
static SInt32 receive(CFUserNotificationRef, CFTimeInterval, CFOptionFlags *);
static CFStringRef response_value(CFUserNotificationRef, CFStringRef, CFIndex);
static SInt32 cancel(CFUserNotificationRef);
static ssize_t output(int, const void *, size_t);
static void *allocate(size_t);
static void release(void *);

#define SessionGetInfo session
#define CFUserNotificationCreate create
#define CFUserNotificationReceiveResponse receive
#define CFUserNotificationGetResponseValue response_value
#define CFUserNotificationCancel cancel
#define write output
#define malloc allocate
#define free release
#define main askpass_main
#include "../src/askpass.c"
#undef main
#undef SessionGetInfo
#undef CFUserNotificationCreate
#undef CFUserNotificationReceiveResponse
#undef CFUserNotificationGetResponseValue
#undef CFUserNotificationCancel
#undef write
#undef malloc
#undef free

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

static CFStringRef answer;
static CFOptionFlags response_flags;
static int no_gui, session_error, create_error, wait_error, allocation_error;
static int write_error, interrupted, live, live_created;
static unsigned created, cancelled;
static char captured[4096];
static size_t captured_count, allocation_size;
static void *allocation;

static OSStatus
session(SecuritySessionId id, SecuritySessionId *actual,
    SessionAttributeBits *attributes)
{
	CHECK(id == callerSecuritySession && !actual);
	if (live)
		return SessionGetInfo(id, actual, attributes);
	*attributes = no_gui ? 0 : sessionHasGraphicAccess;
	return session_error;
}

static CFUserNotificationRef
create(CFAllocatorRef allocator, CFTimeInterval timeout, CFOptionFlags flags,
    SInt32 *error, CFDictionaryRef options)
{
	CFArrayRef fields;
	CFMutableDictionaryRef fixture;
	CFUserNotificationRef dialog;

	CHECK(!allocator && timeout == 0);
	CHECK(flags == (kCFUserNotificationCautionAlertLevel |
	    CFUserNotificationSecureTextField(0)));
	CHECK(CFEqual(CFDictionaryGetValue(options,
	    kCFUserNotificationDefaultButtonTitleKey), CFSTR("OK")));
	CHECK(CFEqual(CFDictionaryGetValue(options,
	    kCFUserNotificationAlternateButtonTitleKey), CFSTR("Cancel")));
	fields = CFDictionaryGetValue(options,
	    kCFUserNotificationTextFieldTitlesKey);
	CHECK(CFArrayGetCount(fields) == 1);
	++created;
	*error = create_error;
	if (create_error)
		return NULL;
	if (!live)
		return (CFUserNotificationRef)CFRetain(
		    CFSTR("fixture dialog"));
	fixture = CFDictionaryCreateMutableCopy(NULL, 0, options);
	CFDictionarySetValue(fixture, kCFUserNotificationAlertHeaderKey,
	    CFSTR("mak4 dialog test"));
	CFDictionarySetValue(fixture, kCFUserNotificationAlertMessageKey,
	    CFSTR("Testing automatic cancellation. No password is needed."));
	dialog = CFUserNotificationCreate(NULL, .25, flags, error, fixture);
	live_created = dialog != NULL && !*error;
	CFRelease(fixture);
	return dialog;
}

static SInt32
receive(CFUserNotificationRef dialog, CFTimeInterval timeout,
    CFOptionFlags *flags)
{
	CHECK(dialog && timeout == 0);
	if (live)
		return CFUserNotificationReceiveResponse(dialog, 3, flags);
	*flags = response_flags;
	return wait_error;
}

static CFStringRef
response_value(CFUserNotificationRef dialog, CFStringRef key, CFIndex index)
{
	CHECK(dialog && !index);
	CHECK(CFEqual(key, kCFUserNotificationTextFieldValuesKey));
	CHECK(!live);
	return answer;
}

static SInt32
cancel(CFUserNotificationRef dialog)
{
	CHECK(dialog);
	++cancelled;
	return live ? CFUserNotificationCancel(dialog) : 0;
}

static ssize_t
output(int fd, const void *bytes, size_t count)
{
	CHECK(fd == STDOUT_FILENO);
	if (interrupted) {
		interrupted = 0;
		errno = EINTR;
		return -1;
	}
	if (write_error) {
		errno = EPIPE;
		return -1;
	}
	if (count > 2)
		count = 2;
	CHECK(captured_count + count < sizeof(captured));
	memcpy(captured + captured_count, bytes, count);
	captured_count += count;
	return (ssize_t)count;
}

static void *
allocate(size_t size)
{
	CHECK(!allocation);
	if (allocation_error)
		return NULL;
	allocation_size = size;
	return allocation = malloc(size);
}

static void
release(void *value)
{
	size_t i;

	CHECK(value == allocation);
	for (i = 0; i < allocation_size; i++)
		CHECK(((unsigned char *)value)[i] == 0);
	free(value);
	allocation = NULL;
}

int
main(int argc, char **argv)
{
	unsigned i;

	if (argc == 2 && !strcmp(argv[1], "--live-cancel")) {
		live = 1;
		CHECK(askpass_main() == 1);
		CHECK(created == 1 && live_created && captured_count == 0);
		puts("PASS: native secure dialog automatically cancels "
		    "without output");
		return 0;
	}
	answer = CFSTR("fixture é 🔒");
	interrupted = 1;
	CHECK(askpass_main() == 0);
	CHECK(!strcmp(captured, "fixture é 🔒\n"));
	CHECK(!allocation);
	captured_count = 0;
	for (i = 1; i < 4; i++) {
		response_flags = i;
		CHECK(askpass_main() == 1 && !captured_count);
	}
	response_flags = 0;
	answer = NULL;
	CHECK(askpass_main() == 1 && !captured_count);
	answer = CFSTR("");
	CHECK(askpass_main() == 0 && captured_count == 1);
	CHECK(captured[0] == '\n');
	captured_count = 0;
	answer = CFSTR("fixture");
	write_error = 1;
	CHECK(askpass_main() == 1 && !captured_count && !allocation);
	write_error = 0;
	allocation_error = 1;
	CHECK(askpass_main() == 1 && !captured_count);
	allocation_error = 0;
	wait_error = 1;
	CHECK(askpass_main() == 1 && cancelled == 1 && !captured_count);
	wait_error = 0;
	create_error = 1;
	CHECK(askpass_main() == 1 && !captured_count);
	create_error = 0;
	i = created;
	no_gui = 1;
	CHECK(askpass_main() == 1 && created == i && !captured_count);
	no_gui = 0;
	session_error = 1;
	CHECK(askpass_main() == 1 && created == i && !captured_count);
	puts("PASS: secure flags, UTF-8/empty responses, cancellation, "
	    "no-GUI failure, interrupted/partial output and buffer wiping");
	return 0;
}
