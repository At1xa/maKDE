#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/panel/status-notice.h"

#define CHECK(x) do { if (!(x)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
        exit(1); } } while (0)

static unsigned added, removed;
static int fail_registration, supported = 1;
static void (*native)(uint32_t, void *, uint32_t, void *);
static void *lasttoken;
static struct {
	struct mach_header_64 header;
	struct uuid_command uuid;
} image;

static int
registration(uint32_t connection,
    void (*callback)(uint32_t, void *, uint32_t, void *), uint32_t type,
    void *context)
{
	CHECK(connection == 17 && type == 0x335 && context);
	native = callback;
	lasttoken = context;
	++added;
	if (fail_registration) {
		callback(type, NULL, 0, context);
		return 1;
	}
	return 0;
}

static int
unregister(uint32_t connection,
    void (*callback)(uint32_t, void *, uint32_t, void *), uint32_t type,
    void *context)
{
	CHECK(connection == 17 && type == 0x335);
	CHECK(callback == native && context);
	++removed;
	/* Even a callback concurrent with removal must be harmless. */
	callback(type, NULL, 0, context);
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
	if (!supported)
		return NULL;
	if (!strcmp(name, "SLSRegisterConnectionNotifyProc"))
		return registration;
	if (!strcmp(name, "SLSRemoveConnectionNotifyProc"))
		return unregister;
	if (!strcmp(name, "SLSMainConnectionID"))
		return connection;
	return NULL;
}

static int
imageinfo(const void *symbol, Dl_info *info)
{
	(void)symbol;
	memset(info, 0, sizeof(*info));
	info->dli_fname =
	    "/System/Library/PrivateFrameworks/SkyLight.framework/Versions/A/SkyLight";
	info->dli_fbase = &image;
	return 1;
}

#define dlsym lookup
#define dladdr imageinfo
#include "../src/panel/status-notice.c"
#undef dladdr
#undef dlsym

static void
sendnotice(struct mak4_status_notice *notice)
{
	native(0x335, NULL, 0, (void *)notice->token);
}

static void
drain(void)
{
	dispatch_async(dispatch_get_main_queue(), ^{
		dispatch_async(dispatch_get_main_queue(), ^{
			CFRunLoopStop(CFRunLoopGetMain());
		});
	});
	CFRunLoopRun();
}

int
main(void)
{
	struct mak4_status_notice *old, *next;
	__block struct mak4_status_notice *self;
	__block unsigned calls = 0;
	unsigned i;
	void *oldtoken;
	dispatch_group_t callbacks;

	image.header.magic = MH_MAGIC_64;
	image.header.ncmds = 1;
	image.header.sizeofcmds = sizeof(image.uuid);
	image.uuid.cmd = LC_UUID;
	image.uuid.cmdsize = sizeof(image.uuid);
	memcpy(image.uuid.uuid, (uint8_t[]){0x99, 0x5b, 0xcb, 0xdd, 0x56,
	    0x56, 0x3d, 0x16, 0xbf, 0xa1, 0x0a, 0xb3, 0x57, 0xc2, 0xa1,
	    0x3e}, 16);
	CHECK(!mak4_status_notice_start(NULL));
	supported = 0;
	CHECK(!mak4_status_notice_start(^{ ++calls; }));
	supported = 1;
	image.header.magic = 0;
	CHECK(!mak4_status_notice_start(^{ ++calls; }));
	image.header.magic = MH_MAGIC_64;
	CHECK(!added);
	fail_registration = 1;
	CHECK(!mak4_status_notice_start(^{ ++calls; }));
	native(0x335, NULL, 0, lasttoken);
	drain();
	CHECK(!calls && added == 1 && !removed);
	fail_registration = 0;
	old = mak4_status_notice_start(^{ ++calls; });
	CHECK(old);
	for (i = 0; i < 1000; i++)
		sendnotice(old);
	drain();
	CHECK(calls == 1);
	sendnotice(old);
	oldtoken = (void *)old->token;
	mak4_status_notice_stop(old);
	native(0x335, NULL, 0, oldtoken);
	next = mak4_status_notice_start(^{ calls += 10; });
	CHECK(next);
	CHECK((void *)next->token != oldtoken);
	native(0x335, NULL, 0, oldtoken);
	native(0x334, NULL, 0, (void *)next->token);
	sendnotice(next);
	drain();
	CHECK(calls == 11);
	mak4_status_notice_stop(next);

	old = mak4_status_notice_start(^{ ++calls; });
	CHECK(old);
	sendnotice(old);
	dispatch_async(dispatch_get_main_queue(), ^{
		mak4_status_notice_stop(old);
	});
	drain();
	CHECK(calls == 11);

	self = mak4_status_notice_start(^{
		++calls;
		mak4_status_notice_stop(self);
		self = NULL;
	});
	CHECK(self);
	sendnotice(self);
	drain();
	CHECK(!self && calls == 12);
	old = mak4_status_notice_start(^{ ++calls; });
	CHECK(old);
	dispatch_apply(1000, dispatch_get_global_queue(0, 0), ^(size_t i) {
		(void)i;
		sendnotice(old);
	});
	drain();
	CHECK(calls == 13);
	mak4_status_notice_stop(old);
	old = mak4_status_notice_start(^{ ++calls; });
	CHECK(old);
	oldtoken = (void *)old->token;
	callbacks = dispatch_group_create();
	dispatch_group_async(callbacks, dispatch_get_global_queue(0, 0), ^{
		unsigned j;

		for (j = 0; j < 10000; j++)
			native(0x335, NULL, 0, oldtoken);
	});
	mak4_status_notice_stop(old);
	dispatch_group_wait(callbacks, DISPATCH_TIME_FOREVER);
	dispatch_release(callbacks);
	drain();
	CHECK(calls == 13);
	CHECK(added == removed + 1);
	mak4_status_notice_stop(NULL);
	puts("PASS: notification bursts, stopped queued delivery, restart "
	    "and callback-owned cancellation");
	return 0;
}
