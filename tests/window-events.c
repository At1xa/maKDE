#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static int fail_request, fail_allocation, fail_registration;
static unsigned added, removed, requests, delivered;
static uint32_t accepted[16], accepted_count;
static void (*native)(uint32_t, void *, uint32_t, void *);
static void *token;
static struct {
	struct mach_header_64 header;
	struct uuid_command uuid;
} image;

static int
registration(uint32_t connection,
    void (*callback)(uint32_t, void *, uint32_t, void *), uint32_t type,
    void *context)
{
	(void)type;
	CHECK(connection == 17);
	native = callback;
	token = context;
	return ++added == (unsigned)fail_registration;
}

static int
unregister(uint32_t connection,
    void (*callback)(uint32_t, void *, uint32_t, void *), uint32_t type,
    void *context)
{
	(void)type;
	CHECK(connection == 17 && callback == native && context == token);
	++removed;
	return 0;
}

static int
subscription(uint32_t connection, const uint32_t *ids, uint32_t count)
{
	CHECK(connection == 17 && count <= 16);
	++requests;
	if (fail_request)
		return 1;
	accepted_count = count;
	if (count)
		memcpy(accepted, ids, count * sizeof(*ids));
	return 0;
}

static uint32_t
connection(void)
{
	return 17;
}

static void *
lookup(void *scope, const char *name)
{
	(void)scope;
	if (!strcmp(name, "SLSRegisterConnectionNotifyProc"))
		return registration;
	if (!strcmp(name, "SLSRemoveConnectionNotifyProc"))
		return unregister;
	if (!strcmp(name, "SLSRequestNotificationsForWindows"))
		return subscription;
	if (!strcmp(name, "SLSMainConnectionID"))
		return connection;
	return NULL;
}

static int
imageinfo(const void *symbol, Dl_info *info)
{
	(void)symbol;
	memset(info, 0, sizeof(*info));
	info->dli_fbase = &image;
	return 1;
}

static void *
resize(void *old, size_t bytes)
{
	return fail_allocation ? NULL : realloc(old, bytes);
}

#define dlsym lookup
#define dladdr imageinfo
#define realloc resize
#include "../src/panel/window-events.c"
#undef realloc
#undef dladdr
#undef dlsym

static void
drain(void)
{
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, .02, 0);
}

static void
sendnotice(uint32_t type, uint32_t window)
{
	native(type, &window, sizeof(window), token);
}

int
main(void)
{
	struct mak4_window_events *events;
	__block struct mak4_window_events *reentrant;
	uint32_t ids[] = {30, 12, 30, 0};
	uint32_t replacement = 40;
	void (*late)(uint32_t, void *, uint32_t, void *);
	void *oldtoken;
	unsigned before;

	image.header.magic = MH_MAGIC_64;
	image.header.ncmds = 1;
	image.header.sizeofcmds = sizeof(image.uuid);
	image.uuid.cmd = LC_UUID;
	image.uuid.cmdsize = sizeof(image.uuid);
	memcpy(image.uuid.uuid, (uint8_t[]){0x99, 0x5b, 0xcb, 0xdd, 0x56,
	    0x56, 0x3d, 0x16, 0xbf, 0xa1, 0x0a, 0xb3, 0x57, 0xc2, 0xa1,
	    0x3e}, 16);
	image.uuid.uuid[0] = 0;
	CHECK(!mak4_window_events_start(^(uint32_t t, uint32_t w){
		(void)t; (void)w;
	}));
	image.uuid.uuid[0] = 0x99;
	fail_registration = 3;
	CHECK(!mak4_window_events_start(^(uint32_t t, uint32_t w){
		(void)t; (void)w;
	}));
	CHECK(removed == 2);
	fail_registration = 0;
	events = mak4_window_events_start(^(uint32_t type, uint32_t window){
		CHECK(type == 0x326 && window == 30);
		++delivered;
	});
	CHECK(events);
	CHECK(mak4_window_events_watch(events, ids, 4) == 1);
	CHECK(accepted_count == 2 && accepted[0] == 12 && accepted[1] == 30);
	before = requests;
	CHECK(mak4_window_events_watch(events, ids, 4) == 0);
	CHECK(requests == before && ids[0] == 30);
	CHECK(mak4_window_events_watch(events, NULL, 1) < 0);
	CHECK(mak4_window_events_watch(events, ids, SIZE_MAX) < 0);
	fail_allocation = 1;
	CHECK(mak4_window_events_watch(events, ids, 16) < 0);
	fail_allocation = 0;
	fail_request = 1;
	CHECK(mak4_window_events_watch(events, &replacement, 1) < 0);
	fail_request = 0;
	sendnotice(0x326, 30);
	sendnotice(0x326, 40);
	native(0x326, NULL, 4, token);
	native(0x326, ids, 3, token);
	drain();
	CHECK(delivered == 1);
	sendnotice(0x326, 30);
	late = native;
	oldtoken = token;
	mak4_window_events_stop(events);
	CHECK(!accepted_count);
	events = mak4_window_events_start(^(uint32_t type, uint32_t window){
		CHECK(type == 0x32b && window == 40);
		++delivered;
	});
	CHECK(events && token != oldtoken);
	late(0x326, ids, sizeof(uint32_t), oldtoken);
	sendnotice(0x32b, 40);
	drain();
	CHECK(delivered == 2);
	mak4_window_events_stop(events);
	mak4_window_events_stop(NULL);
	reentrant = mak4_window_events_start(^(uint32_t type, uint32_t window){
		CHECK(type == 0x32b && window == 40);
		mak4_window_events_stop(reentrant);
		reentrant = NULL;
		++delivered;
	});
	CHECK(reentrant);
	sendnotice(0x32b, 40);
	drain();
	CHECK(!reentrant && delivered == 3);
	puts("PASS: window subscriptions, recovery, cancellation "
	    "and stale native tokens");
	return 0;
}
