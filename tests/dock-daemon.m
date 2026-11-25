#define TEST_FOUNDATION
#define TEST_MACH
#include "helpers.h"
#include <ApplicationServices/ApplicationServices.h>
#include <dlfcn.h>
#include <mach/mig_errors.h>
#include <mach/ndr.h>
#include <mach/notify.h>
#include <math.h>
#include <poll.h>
#include <servers/bootstrap.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "../src/dock/native-spaces.h"
#include "../src/dock/preference-protocol.h"
#include "../src/dock/registration-protocol.h"
#include "../src/dock/spring-preferences.h"

static void
need(int ok, const char *msg)
{
	if (!ok)
		@throw [NSException exceptionWithName:@"DockDaemonContract"
		    reason:@(msg) userInfo:nil];
}

static void
springSnapshots(void)
{
	struct mak4_spring_preferences state;
	NSArray *delays = @[@-3, @0, @0.05, @0.1, @0.25, @1.5];
	NSNumber *delay;
	NSString *name;
	float expected;

	mak4_spring_init(&state);
	mak4_spring_update(&state, NULL, NULL);
	need(state.enabled && state.delay == 0.668f,
	    "absent global spring preferences use native initializer defaults");
	mak4_spring_update(&state, kCFBooleanFalse, (__bridge CFTypeRef)@0.5);
	need(!state.enabled && state.delay == 1,
	    "global spring delay is doubled, not copied verbatim");
	mak4_spring_update(&state, (__bridge CFTypeRef)@"true",
	    (__bridge CFTypeRef)@"0.8");
	need(!state.enabled && state.delay == 0.668f,
	    "invalid enabled retains previous state; invalid delay restores "
	    "native fallback");
	for (delay in delays) {
		mak4_spring_update(&state, kCFBooleanTrue,
		    (__bridge CFTypeRef)delay);
		need(state.enabled &&
		    state.delay == fmaxf(0.2f, delay.floatValue * 2),
		    "spring delay uses native minimum and single-precision "
		    "doubling");
	}
	puts("PASS: spring settings defaults, shared-source conversion, clamp "
	    "and invalid-type refresh behavior.");
	name = [NSString stringWithFormat:@"org.mak4.dockd.test.spring.%d",
	    getpid()];
	need(mak4_spring_start(&state, (__bridge CFStringRef)name),
	    "start spring observer on an isolated notification name");
	expected = state.delay;
	state.delay = -1;
	CFNotificationCenterPostNotification(
	    CFNotificationCenterGetDistributedCenter(),
	    (__bridge CFStringRef)name, NULL, NULL, 1);
	test_pump_runloop_until(^BOOL { return state.delay >= 0; }, 3);
	need(state.available && state.delay == expected,
	    "real distributed notification refreshes shared settings without "
	    "writing user preferences");
	mak4_spring_stop(&state);
	state.delay = -1;
	CFNotificationCenterPostNotification(
	    CFNotificationCenterGetDistributedCenter(),
	    (__bridge CFStringRef)name, NULL, NULL, 1);
	test_pump_runloop_until(nil, 0.1);
	need(!state.available && state.delay == -1,
	    "stop removes spring observer before its owner is released");
	puts("PASS: isolated distributed spring notification refresh and "
	    "observer teardown; user settings untouched.");
}

static void
workspaceSnapshots(void)
{
	int32_t count = -1;
	NSArray *mixed = @[
		@{@"Spaces": @[
			@{@"type": @0, @"id64": @1},
			@{@"type": @4, @"id64": @2,
			    @"WallSpace": @{@"type": @6, @"id64": @3}}
		]},
		@{@"Spaces": @[
			@{@"type": @0, @"id64": @4},
			@{@"type": @0, @"id64": @5}
		]}
	];
	NSArray *badList = @[
		@[],
		@[@{}],
		@[@{@"Spaces": @[]}],
		@[@{@"Spaces": @[@{}]}],
		@[@{@"Spaces": @[@{@"type": @"0", @"id64": @1}]}],
		@[@{@"Spaces": @[@{@"type": @0, @"id64": @0}]}],
		@[@{@"Spaces": @[
			@{@"type": @0, @"id64": @1},
			@{@"type": @0, @"id64": @1}
		]}],
		@[@{@"Spaces": @[@{@"type": @4, @"id64": @2}]}]
	];
	NSArray *bad;

	need(mak4_dock_workspace_count((__bridge CFArrayRef)mixed, &count) != 0 &&
	    count == 3,
	    "workspace count spans displays and excludes fullscreen/wall "
	    "spaces");
	need(mak4_dock_workspace_count((__bridge CFArrayRef)@[
	    @{@"Spaces": @[@{@"type": @0, @"id64": @6}]}], &count) != 0 &&
	    count == 1,
	    "fresh snapshot removes departed workspaces without a stale cache");
	for (bad in badList)
		need(mak4_dock_workspace_count((__bridge CFArrayRef)bad,
		    &count) == 0 && count == 0,
		    "malformed, duplicate or unavailable workspace state clears "
		    "the count");
	puts("PASS: workspace snapshots cover multiple displays, fullscreen "
	    "exclusion, changes and malformed state.");
}

static void
noSenders(mach_port_t callback, mach_port_t notification)
{
	mach_port_t prev = MACH_PORT_NULL;

	need(mach_port_request_notification(mach_task_self(), callback,
	    MACH_NOTIFY_NO_SENDERS, 0, notification,
	    MACH_MSG_TYPE_MAKE_SEND_ONCE, &prev) == KERN_SUCCESS,
	    "request kernel callback-right release notification");
	if (MACH_PORT_VALID(prev))
		mach_port_deallocate(mach_task_self(), prev);
}

static void
released(mach_port_t notification, int expected)
{
	mach_no_senders_notification_t msg = {0};
	kern_return_t r = mach_msg(&msg.not_header,
	    MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, sizeof(msg), notification,
	    expected ? 3000 : 0, MACH_PORT_NULL);

	need(expected ?
	    (r == MACH_MSG_SUCCESS &&
	    msg.not_header.msgh_id == MACH_NOTIFY_NO_SENDERS) :
	    r == MACH_RCV_TIMED_OUT,
	    expected ? "kernel confirms callback send rights released" :
	    "callback retained while client is registered");
}

static void
workspaceContract(mach_port_t service, int32_t enabled, int32_t count)
{
	static const mach_msg_size_t sizes[] = {24, 28, 36, 28};
	unsigned v;

	for (v = 0; v < 4; ++v) {
		_Alignas(8) unsigned char bytes[1024] = {0};
		mach_msg_header_t *h = (mach_msg_header_t *)bytes;
		struct mak4_dock_workspace_count_reply *r;
		kern_return_t kr;

		h->msgh_id = MAK4_DOCK_WORKSPACE_COUNT_MSG;
		if (v == 3)
			h->msgh_bits = MACH_MSGH_BITS_COMPLEX;
		kr = test_mach_rpc(service, bytes, sizes[v], bytes,
		    sizeof(bytes), 2000);
		r = (struct mak4_dock_workspace_count_reply *)bytes;
		need(kr == MACH_MSG_SUCCESS &&
		    h->msgh_id == MAK4_DOCK_WORKSPACE_COUNT_MSG + 100,
		    "workspace RPC replies promptly with native id");
		if (v == 0)
			need(h->msgh_size == 44 && !r->result &&
			    !memcmp(&r->ndr, &NDR_record, sizeof(NDR_record)) &&
			    r->enabled == enabled && r->count == count,
			    "workspace reply matches independent native "
			    "HIServices reference");
		else
			need(h->msgh_size == sizeof(mig_reply_error_t) &&
			    r->result == MIG_BAD_ARGUMENTS,
			    "workspace getter rejects extra fields and "
			    "complex messages");
	}
	puts("PASS: isolated workspace RPC matches native count, wire sizes, "
	    "reply id and malformed-message handling.");
}

static void
registration(mach_port_t service, mach_port_t callback, uint64_t serial,
    unsigned v, kern_return_t want)
{
	_Alignas(8) unsigned char bytes[1024] = {0};
	struct mak4_dock_client_registration *req =
	    (struct mak4_dock_client_registration *)bytes;
	mach_msg_size_t size;
	kern_return_t kr;
	mig_reply_error_t *r;

	mak4_dock_client_registration_init(req, service, callback, serial);
	size = (mach_msg_size_t)(sizeof(*req) +
	    (v == 1 ? -4 : v == 2 ? 4 : 0));
	if (v == 3)
		req->header.msgh_bits &= ~MACH_MSGH_BITS_COMPLEX;
	if (v == 4)
		req->ndr.int_rep ^= 1;
	if (v == 5)
		req->body.msgh_descriptor_count = 0;
	if (v == 6)
		req->processSerial = UINT64_MAX;
	if (v == 7)
		req->callback.name = MACH_PORT_NULL;
	kr = test_mach_rpc(service, bytes, size, bytes, sizeof(bytes), 3000);
	r = (mig_reply_error_t *)bytes;
	need(kr == MACH_MSG_SUCCESS &&
	    r->Head.msgh_id == MAK4_DOCK_REGISTER_CLIENT_MSG + 100 &&
	    r->Head.msgh_size == sizeof(*r) && r->RetCode == want,
	    "registration acknowledgment or rejection matches native MIG shape");
}

static struct mak4_dock_client_geometry
geometry(mach_port_t callback)
{
	_Alignas(8) unsigned char bytes[1024] = {0};
	mach_msg_header_t *h = (mach_msg_header_t *)bytes;
	struct mak4_dock_client_geometry out = {0};
	int ok;

	need(mach_msg(h, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, sizeof(bytes),
	    callback, 3000, MACH_PORT_NULL) == MACH_MSG_SUCCESS,
	    "initial geometry callback arrives");
	ok = mak4_dock_client_geometry_decode(h, sizeof(bytes), &out) != 0;
	mach_msg_destroy(h);
	need(ok, "initial geometry uses the native 76-byte callback and NDR");
	return out;
}

static int
close_val(double x, double y)
{
	return fabs(x - y) < 0.001;
}

static int
sameGeometry(const struct mak4_dock_client_geometry *a,
    const struct mak4_dock_client_geometry *b)
{
	return close_val(a->x, b->x) && close_val(a->y, b->y) &&
	    close_val(a->width, b->width) && close_val(a->height, b->height) &&
	    a->reason == b->reason && a->orientation == b->orientation &&
	    a->reserved == b->reserved;
}

static void
registrationContract(mach_port_t service, mach_port_t persistent,
    mach_port_t death)
{
	static const mach_msg_size_t sizes[] = {24u, 28u, 36u};
	ProcessSerialNumber psn = {0}, foreign = {0};
	pid_t fpid = 0;
	uint64_t serial, fserial;
	mach_port_t first = MACH_PORT_NULL, firstDeath = MACH_PORT_NULL;
	mach_port_t reference = MACH_PORT_NULL, native = MACH_PORT_NULL;
	struct mak4_dock_client_registration req;
	struct mak4_dock_client_geometry expected, got;
	unsigned v;
	size_t i;

	_Static_assert(sizeof(serial) == sizeof(psn), "opaque native serial");
	need(GetCurrentProcess(&psn) == noErr,
	    "resolve this client's native PSN");
	memcpy(&serial, &psn, sizeof(serial));
	first = test_mach_alloc_recv(1);
	firstDeath = test_mach_alloc_recv(0);
	reference = test_mach_alloc_recv(1);
	@try {
		noSenders(first, firstDeath);
		need(bootstrap_look_up(bootstrap_port, "com.apple.dock.server",
		    &native) == KERN_SUCCESS,
		    "find native Dock for independent reference");
		mak4_dock_client_registration_init(&req, native, reference,
		    serial);
		need(mach_msg(&req.header, MACH_SEND_MSG | MACH_SEND_TIMEOUT,
		    sizeof(req), 0, MACH_PORT_NULL, 2000, MACH_PORT_NULL) ==
		    MACH_MSG_SUCCESS,
		    "register only this test client's PSN with native Dock");
		expected = geometry(reference);
		mach_port_deallocate(mach_task_self(), native);
		native = MACH_PORT_NULL;
		registration(service, first, serial, 0, KERN_SUCCESS);
		got = geometry(first);
		need(sameGeometry(&expected, &got),
		    "independent registration matches native Dock's "
		    "rectangle, reason and orientation");
		for (v = 1; v <= 7; ++v)
			registration(service, first, serial, v,
			    v == 6 ? KERN_NO_ACCESS : MIG_BAD_ARGUMENTS);
		need(GetFrontProcess(&foreign) == noErr &&
		    GetProcessPID(&foreign, &fpid) == noErr && fpid != getpid(),
		    "resolve another application's valid PSN without "
		    "activating it");
		memcpy(&fserial, &foreign, sizeof(fserial));
		registration(service, first, fserial, 0, KERN_NO_ACCESS);
		for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
			_Alignas(8) unsigned char bytes[1024] = {0};
			mach_msg_header_t *h = (mach_msg_header_t *)bytes;
			kern_return_t kr;
			struct mak4_dock_orientation_pref_reply *r;

			h->msgh_id = MAK4_DOCK_ORIENTATION_PREF_MSG;
			kr = test_mach_rpc(service, bytes, sizes[i], bytes,
			    sizeof(bytes), 3000);
			r = (struct mak4_dock_orientation_pref_reply *)bytes;
			need(kr == MACH_MSG_SUCCESS &&
			    h->msgh_id == MAK4_DOCK_ORIENTATION_PREF_MSG + 100,
			    "orientation RPC replies with native id");
			if (sizes[i] == 24)
				need(h->msgh_size == sizeof(*r) &&
				    !r->result &&
				    r->orientation == expected.orientation &&
				    r->pinning == 2 && !r->status,
				    "orientation reply matches native field "
				    "order and system state");
			else
				need(h->msgh_size ==
				    sizeof(mig_reply_error_t) &&
				    r->result == MIG_BAD_ARGUMENTS,
				    "orientation rejects extra fields without "
				    "a misleading success");
		}
		mach_port_deallocate(mach_task_self(), first);
		released(firstDeath, 0);
		noSenders(persistent, death);
		registration(service, persistent, serial, 0, KERN_SUCCESS);
		got = geometry(persistent);
		need(sameGeometry(&expected, &got),
		    "re-registration delivers initial geometry to the new "
		    "callback");
		released(firstDeath, 1);
		mach_port_deallocate(mach_task_self(), persistent);
		released(death, 0);
		puts("PASS: native registration geometry, malformed requests, "
		    "PSN ownership and callback replacement/right lifetime.");
	} @finally {
		if (MACH_PORT_VALID(native))
			mach_port_deallocate(mach_task_self(), native);
		mach_port_destroy(mach_task_self(), first);
		mach_port_destroy(mach_task_self(), firstDeath);
		mach_port_destroy(mach_task_self(), reference);
	}
}

static void
malformedNdrRpc(mach_port_t service, mach_msg_id_t op,
    mach_msg_size_t baseSize, unsigned nvariants, const char *errMsg)
{
	unsigned v;

	for (v = 0; v < nvariants; ++v) {
		_Alignas(8) unsigned char bytes[1024] = {0};
		struct mak4_dock_set_float_pref_req *req =
		    (struct mak4_dock_set_float_pref_req *)bytes;
		mach_msg_size_t size = (mach_msg_size_t)(baseSize +
		    (v == 0 ? -4 : v == 1 ? 4 : 0));
		kern_return_t kr;
		mig_reply_error_t *err;

		req->header.msgh_id = op;
		req->ndr = NDR_record;
		req->key = 1;
		req->value = 1;
		if (v == 2)
			req->ndr.int_rep ^= 1;
		if (v == 3) {
			req->header.msgh_bits = MACH_MSGH_BITS_COMPLEX;
			((mach_msg_body_t *)(bytes + 24))->
			    msgh_descriptor_count = 0;
		}
		kr = test_mach_rpc(service, bytes, size, bytes, sizeof(bytes),
		    2000);
		err = (mig_reply_error_t *)bytes;
		need(kr == MACH_MSG_SUCCESS && err->Head.msgh_id == op + 100 &&
		    err->Head.msgh_size == 36 &&
		    err->RetCode == MIG_BAD_ARGUMENTS, errMsg);
	}
}

static void
booleanAndSpringContracts(mach_port_t service, float expected, int enabled)
{
	static const uint32_t bkeys[] = {
		1u, 5u, 6u, 7u, 8u, UINT32_MAX, 0u, 2u, 3u, 4u
	};
	static const int32_t bvals[] = {0, 1, -1, INT32_MAX};
	static const mach_msg_id_t sops[] = {
		MAK4_DOCK_FLOAT_PREF_MSG,
		MAK4_DOCK_SET_FLOAT_PREF_MSG,
		MAK4_DOCK_BOOL_PREF_MSG
	};
	static const uint32_t fkeys[] = {2u, 3u, UINT32_MAX, 0u, 1u};
	static const uint32_t b6keys[] = {6u};
	size_t ik, iv, io;

	for (ik = 0; ik < sizeof(bkeys) / sizeof(bkeys[0]); ++ik) {
		uint32_t key = bkeys[ik];

		for (iv = 0; iv < sizeof(bvals) / sizeof(bvals[0]); ++iv) {
			_Alignas(8) unsigned char bytes[1024] = {0};
			struct mak4_dock_set_bool_pref_req *req =
			    (struct mak4_dock_set_bool_pref_req *)bytes;
			struct mak4_dock_set_bool_pref_reply *r;
			kern_return_t kr;

			req->header.msgh_id = MAK4_DOCK_SET_BOOL_PREF_MSG;
			req->ndr = NDR_record;
			req->key = key;
			req->value = bvals[iv];
			kr = test_mach_rpc(service, bytes, sizeof(*req), bytes,
			    sizeof(bytes), 2000);
			r = (struct mak4_dock_set_bool_pref_reply *)bytes;
			need(kr == MACH_MSG_SUCCESS &&
			    r->header.msgh_id ==
			    MAK4_DOCK_SET_BOOL_PREF_MSG + 100,
			    "setter replies promptly using native message id");
			if (key == 0 || key == 2 || key == 3 || key == 4)
				need(r->header.msgh_size == 36 &&
				    r->result == KERN_NOT_SUPPORTED,
				    "stateful setter explicitly rejected "
				    "without claiming a mutation");
			else
				need(r->header.msgh_size == 40 && !r->result &&
				    !memcmp(&r->ndr, &NDR_record,
				    sizeof(NDR_record)) &&
				    r->status == (key >= 8 ? -50 : 0),
				    "no-op setter and invalid key use native "
				    "OSStatus and field order");
		}
	}
	malformedNdrRpc(service, MAK4_DOCK_SET_BOOL_PREF_MSG,
	    sizeof(struct mak4_dock_set_bool_pref_req), 4,
	    "setter rejects short, long, foreign-byte-order and complex "
	    "requests");
	puts("PASS: native no-op boolean setters, arbitrary values, invalid "
	    "keys, unsupported state and malformed messages.");

	for (io = 0; io < sizeof(sops) / sizeof(sops[0]); ++io) {
		mach_msg_id_t op = sops[io];
		const uint32_t *keys = op == MAK4_DOCK_BOOL_PREF_MSG ?
		    b6keys : fkeys;
		size_t nkeys = op == MAK4_DOCK_BOOL_PREF_MSG ?
		    sizeof(b6keys) / sizeof(b6keys[0]) :
		    sizeof(fkeys) / sizeof(fkeys[0]);

		for (ik = 0; ik < nkeys; ++ik) {
			uint32_t key = keys[ik];
			_Alignas(8) unsigned char bytes[1024] = {0};
			struct mak4_dock_set_float_pref_req *req =
			    (struct mak4_dock_set_float_pref_req *)bytes;
			mach_msg_size_t size =
			    op == MAK4_DOCK_SET_FLOAT_PREF_MSG ? 44 : 36;
			kern_return_t kr;
			mach_msg_header_t *h;
			mig_reply_error_t *err;

			req->header.msgh_id = op;
			req->ndr = NDR_record;
			req->key = key;
			req->value = 9.5f;
			req->persist = -1;
			kr = test_mach_rpc(service, bytes, size, bytes,
			    sizeof(bytes), 2000);
			h = (mach_msg_header_t *)bytes;
			err = (mig_reply_error_t *)bytes;
			need(kr == MACH_MSG_SUCCESS && h->msgh_id == op + 100,
			    "spring RPC uses native response id without "
			    "timeout");
			if (key < 2) {
				need(h->msgh_size == 36 &&
				    err->RetCode == KERN_NOT_SUPPORTED,
				    "unimplemented magnification and tile-size "
				    "state rejected explicitly");
				continue;
			}
			need(!err->RetCode,
			    "spring RPC has successful native MIG result");
			if (op == MAK4_DOCK_SET_FLOAT_PREF_MSG)
				need(h->msgh_size == 40 &&
				    !((struct mak4_dock_set_bool_pref_reply *)
				    bytes)->status,
				    "native float no-op setter and "
				    "out-of-range keys reply noErr");
			else if (op == MAK4_DOCK_BOOL_PREF_MSG)
				need(h->msgh_size == 44 &&
				    ((struct mak4_dock_bool_pref_reply *)
				    bytes)->value == enabled &&
				    !((struct mak4_dock_bool_pref_reply *)
				    bytes)->status,
				    "boolean key 6 reports native shared "
				    "spring setting");
			else
				need(h->msgh_size == 44 &&
				    ((struct mak4_dock_float_pref_reply *)
				    bytes)->value == (key == 2 ? expected : 0) &&
				    !((struct mak4_dock_float_pref_reply *)
				    bytes)->status,
				    "float getter matches native delay; "
				    "out-of-range returns zero without "
				    "paramErr");
		}
		if (op != MAK4_DOCK_BOOL_PREF_MSG)
			malformedNdrRpc(service, op,
			    op == MAK4_DOCK_SET_FLOAT_PREF_MSG ? 44 : 36, 4,
			    "float getter/setter reject malformed sizes, NDR "
			    "and complex envelopes");
	}
	puts("PASS: native spring boolean/float getters and no-op setter, "
	    "unsupported state, bounds and malformed messages.");
}

static NSString *
readLine(NSFileHandle *file)
{
	NSMutableData *data = [NSMutableData data];
	NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:5];

	while (data.length < 4 * 1024 * 1024) {
		int rem = (int)(deadline.timeIntervalSinceNow * 1000);
		struct pollfd in = {file.fileDescriptor, POLLIN, 0};
		char byte;

		need(rem > 0, "daemon event deadline");
		need(poll(&in, 1, rem) > 0, "daemon output readiness");
		need(read(file.fileDescriptor, &byte, 1) == 1,
		    "daemon output ended unexpectedly");
		if (byte == '\n')
			return [[NSString alloc] initWithData:data
			    encoding:NSUTF8StringEncoding];
		[data appendBytes:&byte length:1];
	}
	need(0, "oversized daemon event");
	return nil;
}

static NSDictionary *
readEvent(NSPipe *out)
{
	id v = [NSJSONSerialization JSONObjectWithData:
	    [readLine(out.fileHandleForReading)
	    dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil];

	need([v isKindOfClass:NSDictionary.class], "valid daemon JSON event");
	return v;
}

static void
runClient(NSString *exe, NSDictionary *env, NSArray<NSString *> *args,
    const char *errMsg)
{
	NSTask *t = [NSTask new];

	t.executableURL = [NSURL fileURLWithPath:exe];
	t.arguments = args;
	t.environment = env;
	need([t launchAndReturnError:nil], errMsg);
	[t waitUntilExit];
	need(t.terminationStatus == 0, errMsg);
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		@try {
			NSString *name, *probe, *orphanName;
			float (*nativeSpring)(void);
			unsigned char (*nativeSpringEnabled)(void);
			float springDelay;
			int springEnabled;
			int32_t (*nativeWorkspaces)(int32_t *, int32_t *);
			int32_t wsEnabled = -1, wsTotal = -1;
			NSTask *server;
			NSPipe *output, *diagnostic;
			NSMutableDictionary *serverEnv, *cenv;
			mach_port_t service = MACH_PORT_NULL;
			mach_port_t registeredCallback = MACH_PORT_NULL;
			mach_port_t callbackDeath = MACH_PORT_NULL;
			NSNumber *withoutClear;
			mach_port_t dead;
			kern_return_t result;
			NSDate *deadline;

			if (argc != 4)
				return 2;
			if (!strcmp(argv[1], "--exit-parent")) {
				NSTask *orphan = [NSTask new];
				NSMutableDictionary *env;
				NSPipe *ready;

				orphan.executableURL = [NSURL fileURLWithPath:
				    @(argv[2])];
				orphan.arguments = @[@(argv[3])];
				env = [NSProcessInfo.processInfo.environment
				    mutableCopy];
				env[@"MAK4_DOCK_PARENT_PID"] =
				    [NSString stringWithFormat:@"%d", getpid()];
				orphan.environment = env;
				ready = [NSPipe pipe];
				orphan.standardError = ready;
				orphan.standardOutput =
				    [NSFileHandle fileHandleWithNullDevice];
				need([orphan launchAndReturnError:nil],
				    "start parent-exit fixture");
				need([readLine(ready.fileHandleForReading)
				    containsString:@"listening on"],
				    "parent-exit daemon ready");
				return 0;
			}
			name = [NSString stringWithFormat:
			    @"org.mak4.dockd.test.%d", getpid()];
			workspaceSnapshots();
			springSnapshots();
			nativeSpring = (float (*)(void))dlsym(RTLD_DEFAULT,
			    "CoreDockGetSpringLoadingTime");
			nativeSpringEnabled = (unsigned char (*)(void))dlsym(
			    RTLD_DEFAULT, "CoreDockIsSpringLoadingEnabled");
			need(nativeSpring && nativeSpringEnabled,
			    "find native spring-setting reference clients");
			springDelay = nativeSpring();
			springEnabled = nativeSpringEnabled() != 0;
			nativeWorkspaces = (int32_t (*)(int32_t *, int32_t *))
			    dlsym(RTLD_DEFAULT, "CoreDockGetWorkspacesCount");
			need(nativeWorkspaces &&
			    !nativeWorkspaces(&wsEnabled, &wsTotal) &&
			    wsEnabled == 1 && wsTotal > 0,
			    "read native HIServices workspace reference "
			    "without redirecting it");
			server = [NSTask new];
			server.executableURL = [NSURL fileURLWithPath:
			    @(argv[1])];
			server.arguments = @[name];
			output = [NSPipe pipe];
			diagnostic = [NSPipe pipe];
			server.standardOutput = output;
			server.standardError = diagnostic;
			serverEnv = [NSProcessInfo.processInfo.environment
			    mutableCopy];
			serverEnv[@"MAK4_DOCK_PARENT_PID"] =
			    [NSString stringWithFormat:@"%d", getpid()];
			server.environment = serverEnv;
			@try {
				need([server launchAndReturnError:nil],
				    "start isolated daemon");
				need([readLine(diagnostic.fileHandleForReading)
				    containsString:@"listening on"],
				    "daemon service ready");
				need([readEvent(output)[@"event"]
				    isEqual:@"listening"],
				    "daemon publishes readiness before client "
				    "events");
				need(bootstrap_look_up(bootstrap_port,
				    name.UTF8String, &service) == KERN_SUCCESS,
				    "find isolated daemon");
				registeredCallback = test_mach_alloc_recv(1);
				callbackDeath = test_mach_alloc_recv(0);
				@try {
					static const uint32_t gkeys[] = {
						1u, 5u, 7u, 8u, UINT32_MAX,
						0u, 4u
					};
					size_t ig;
					_Alignas(8) unsigned char bytes[1024] = {0};
					mig_reply_error_t *req;

					registrationContract(service,
					    registeredCallback, callbackDeath);
					workspaceContract(service, wsEnabled,
					    wsTotal);
					booleanAndSpringContracts(service,
					    springDelay, springEnabled);
					for (ig = 0;
					    ig < sizeof(gkeys) / sizeof(gkeys[0]);
					    ++ig) {
						uint32_t key = gkeys[ig];
						_Alignas(8) unsigned char
						    gbytes[1024] = {0};
						struct mak4_dock_bool_pref_req *
						    greq = (struct
						    mak4_dock_bool_pref_req *)
						    gbytes;
						struct mak4_dock_bool_pref_reply *
						    r;
						kern_return_t kr;

						greq->header.msgh_id = 0x17908;
						greq->ndr = NDR_record;
						greq->key = key;
						kr = test_mach_rpc(service,
						    gbytes, sizeof(*greq),
						    gbytes, sizeof(gbytes),
						    2000);
						r = (struct
						    mak4_dock_bool_pref_reply *)
						    gbytes;
						need(kr == MACH_MSG_SUCCESS &&
						    r->header.msgh_id ==
						    0x1796c,
						    "getter reply uses native "
						    "message id without "
						    "timing out");
						if (key == 0 || key == 4)
							need(r->header.msgh_size ==
							    36 && r->result ==
							    KERN_NOT_SUPPORTED,
							    "unimplemented "
							    "preference state "
							    "returns an "
							    "explicit error");
						else
							need(r->header.msgh_size ==
							    44 && !r->result &&
							    r->value ==
							    (key == 7 ? 1 : 0) &&
							    r->status ==
							    (key >= 8 ? -50 :
							    0),
							    "constant getter "
							    "remains unchanged "
							    "after setters; "
							    "invalid keys "
							    "match native "
							    "value/OSStatus "
							    "fields");
					}
					puts("PASS: isolated native boolean "
					    "RPC sizes, reply ids, values, "
					    "invalid keys and unsupported "
					    "state.");
					malformedNdrRpc(service, 0x17908,
					    sizeof(struct
					    mak4_dock_bool_pref_req), 3,
					    "short, long and "
					    "foreign-byte-order getters "
					    "rejected without stale success");
					req = (mig_reply_error_t *)bytes;
					req->Head.msgh_id = INT32_MAX;
					need(test_mach_rpc(service, bytes,
					    sizeof(mach_msg_header_t), bytes,
					    sizeof(bytes), 2000) ==
					    MACH_MSG_SUCCESS &&
					    req->RetCode == MIG_BAD_ID,
					    "unknown daemon RPC explicitly "
					    "rejected");
				} @finally {
					mach_port_deallocate(mach_task_self(),
					    service);
				}

				cenv = [NSProcessInfo.processInfo.environment
				    mutableCopy];
				cenv[@"DYLD_INSERT_LIBRARIES"] = @(argv[3]);
				cenv[@"MAK4_DOCK_TEST_SERVICE"] = name;
				probe = @(argv[2]);
				runClient(probe, cenv,
				    @[@"--get-compat-booleans"],
				    "real HIServices getters accept "
				    "independent replies");
				runClient(probe, cenv,
				    @[@"--set-compat-booleans"],
				    "real HIServices setters accept "
				    "independent reply and keep constant "
				    "getters unchanged");
				runClient(probe, cenv, @[@"--spring-compat",
				    [NSString stringWithFormat:@"%a",
				    (double)springDelay],
				    springEnabled ? @"1" : @"0"],
				    "real HIServices spring clients reach "
				    "isolated receiver and preserve settings");
				runClient(probe, cenv,
				    @[@"--get-compat-orientation"],
				    "real HIServices orientation getter "
				    "accepts independent reply");
				runClient(probe, cenv,
				    @[@"--get-compat-workspaces",
				    [@(wsEnabled) stringValue],
				    [@(wsTotal) stringValue]],
				    "real HIServices workspace getter accepts "
				    "independent reply");
				runClient(probe, cenv,
				    @[@"--register-compat-client"],
				    "real HIServices producer accepts "
				    "independent registration");
				for (withoutClear in @[@NO, @YES]) {
					NSString *label = @"7 • Küçük 🐧";
					NSTask *client = [NSTask new];
					NSMutableArray *args;
					NSPipe *input;

					client.executableURL =
					    [NSURL fileURLWithPath:probe];
					args = [NSMutableArray arrayWithArray:@[
					    @"--label-base64",
					    [[label dataUsingEncoding:
					    NSUTF8StringEncoding]
					    base64EncodedStringWithOptions:0],
					    @"--hold"]];
					if (withoutClear.boolValue)
						[args addObject:
						    @"--exit-with-badge"];
					client.arguments = args;
					client.environment = cenv;
					input = [NSPipe pipe];
					client.standardInput = input;
					@try {
						NSDictionary *set, *rem;

						need([client
						    launchAndReturnError:nil],
						    "launch native badge "
						    "client");
						set = readEvent(output);
						need([set[@"event"]
						    isEqual:@"set"] &&
						    [set[@"pid"] intValue] ==
						    client.processIdentifier &&
						    [set[@"label"]
						    isEqual:label],
						    "daemon stores exact "
						    "label under audited "
						    "sender");
						if (withoutClear.boolValue)
							[input.
							    fileHandleForWriting
							    closeFile];
						else
							[input.
							    fileHandleForWriting
							    writeData:[@"c"
							    dataUsingEncoding:
							    NSUTF8StringEncoding]];
						rem = readEvent(output);
						need([rem[@"event"]
						    isEqual:(withoutClear
						    .boolValue ? @"exit" :
						    @"clear")] &&
						    [rem[@"pid"]
						    isEqual:set[@"pid"]] &&
						    [rem[@"pidVersion"]
						    isEqual:set[
						    @"pidVersion"]] &&
						    rem[@"label"] ==
						    NSNull.null,
						    "badge removed by native "
						    "clear or owner exit, "
						    "retaining incarnation "
						    "identity");
						if (!withoutClear.boolValue)
							[input.
							    fileHandleForWriting
							    closeFile];
						[client waitUntilExit];
						need(client.terminationStatus ==
						    0,
						    "native client exits "
						    "cleanly");
					} @finally {
						if (client.running)
							[client terminate];
					}
				}
				[server terminate];
				[server waitUntilExit];
				need(server.terminationStatus == 0,
				    "daemon stops on SIGTERM");
				released(callbackDeath, 1);
				dead = MACH_PORT_NULL;
				result = bootstrap_look_up(bootstrap_port,
				    name.UTF8String, &dead);
				if (result == KERN_SUCCESS)
					mach_port_deallocate(mach_task_self(),
					    dead);
				need(result != KERN_SUCCESS,
				    "daemon service removed on stop");
				orphanName = [name stringByAppendingString:
				    @".parent-exit"];
				runClient(@(argv[0]),
				    NSProcessInfo.processInfo.environment,
				    @[@"--exit-parent", @(argv[1]), orphanName],
				    "parent-exit fixture completed");
				deadline = [NSDate
				    dateWithTimeIntervalSinceNow:5];
				do {
					dead = MACH_PORT_NULL;
					result = bootstrap_look_up(
					    bootstrap_port,
					    orphanName.UTF8String, &dead);
					if (result == KERN_SUCCESS) {
						mach_port_deallocate(
						    mach_task_self(), dead);
						usleep(10000);
					}
				} while (result == KERN_SUCCESS &&
				    deadline.timeIntervalSinceNow > 0);
				need(result != KERN_SUCCESS,
				    "temporary daemon stops when its test "
				    "parent exits");
				puts("PASS: independent daemon stores/clears "
				    "native Unicode badges, expires exited "
				    "owners, rejects unsupported RPC and "
				    "releases its service.");
			} @finally {
				if (MACH_PORT_VALID(registeredCallback))
					mach_port_destroy(mach_task_self(),
					    registeredCallback);
				if (MACH_PORT_VALID(callbackDeath))
					mach_port_destroy(mach_task_self(),
					    callbackDeath);
				if (server.running) {
					[server terminate];
					[server waitUntilExit];
				}
			}
			return 0;
		} @catch (NSException *error) {
			fprintf(stderr, "FAIL: %s\n", error.reason.UTF8String);
			return 1;
		}
	}
}
