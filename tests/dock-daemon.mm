#define TEST_FOUNDATION
#define TEST_MACH
#include "helpers.h"
#include <mach/mig_errors.h>
#include <mach/ndr.h>
#include <mach/notify.h>
#include <servers/bootstrap.h>
#include <ApplicationServices/ApplicationServices.h>
#include <poll.h>
#include <dlfcn.h>
#include <stdexcept>
#include <initializer_list>
#include "../src/dock/preference-protocol.h"
#include "../src/dock/registration-protocol.h"
#include "../src/dock/native-spaces.h"
#include "../src/dock/spring-preferences.h"

namespace dockCompatibility {
constexpr mach_msg_id_t booleanPreferenceMessage = MAK4_DOCK_BOOL_PREF_MSG;
constexpr mach_msg_id_t setBooleanPreferenceMessage = MAK4_DOCK_SET_BOOL_PREF_MSG;
constexpr mach_msg_id_t floatPreferenceMessage = MAK4_DOCK_FLOAT_PREF_MSG;
constexpr mach_msg_id_t setFloatPreferenceMessage = MAK4_DOCK_SET_FLOAT_PREF_MSG;
constexpr mach_msg_id_t orientationPreferenceMessage = MAK4_DOCK_ORIENTATION_PREF_MSG;
constexpr mach_msg_id_t workspaceCountMessage = MAK4_DOCK_WORKSPACE_COUNT_MSG;
constexpr mach_msg_id_t registerClientMessage = MAK4_DOCK_REGISTER_CLIENT_MSG;
using BooleanPreferenceRequest = mak4_dock_bool_pref_req;
using BooleanPreferenceReply = mak4_dock_bool_pref_reply;
using SetBooleanPreferenceRequest = mak4_dock_set_bool_pref_req;
using SetBooleanPreferenceReply = mak4_dock_set_bool_pref_reply;
using FloatPreferenceRequest = mak4_dock_bool_pref_req;
using FloatPreferenceReply = mak4_dock_float_pref_reply;
using SetFloatPreferenceRequest = mak4_dock_set_float_pref_req;
using SetFloatPreferenceReply = mak4_dock_set_bool_pref_reply;
using OrientationPreferenceReply = mak4_dock_orientation_pref_reply;
using WorkspaceCountReply = mak4_dock_workspace_count_reply;
using ClientRegistration = mak4_dock_client_registration;
using ClientGeometry = mak4_dock_client_geometry;
inline ClientRegistration clientRegistration(mach_port_t s, mach_port_t c, uint64_t id) {
	ClientRegistration r; mak4_dock_client_registration_init(&r, s, c, id); return r;
}
inline bool clientGeometry(const mach_msg_header_t *m, size_t n, ClientGeometry &o) {
	return mak4_dock_client_geometry_decode(m, n, &o) != 0;
}
}

static void need(bool ok, const char *msg) { if (!ok) throw std::runtime_error(msg); }

static void springSnapshots() {
	mak4_spring_preferences state;
	mak4_spring_init(&state);
	mak4_spring_update(&state, nullptr, nullptr);
	need(state.enabled && state.delay == 0.668f, "absent global spring preferences use native initializer defaults");
	mak4_spring_update(&state, kCFBooleanFalse, (__bridge CFTypeRef)@0.5);
	need(!state.enabled && state.delay == 1, "global spring delay is doubled, not copied verbatim");
	mak4_spring_update(&state, (__bridge CFTypeRef)@"true", (__bridge CFTypeRef)@"0.8");
	need(!state.enabled && state.delay == 0.668f, "invalid enabled retains previous state; invalid delay restores native fallback");
	for (NSNumber *delay in @[@-3, @0, @0.05, @0.1, @0.25, @1.5]) {
		mak4_spring_update(&state, kCFBooleanTrue, (__bridge CFTypeRef)delay);
		need(state.enabled && state.delay == fmaxf(0.2f, delay.floatValue * 2),
		    "spring delay uses native minimum and single-precision doubling");
	}
	puts("PASS: spring settings defaults, shared-source conversion, clamp and invalid-type refresh behavior.");
	NSString *name = [NSString stringWithFormat:@"org.mak4.dockd.test.spring.%d", getpid()];
	need(mak4_spring_start(&state, (__bridge CFStringRef)name), "start spring observer on an isolated notification name");
	float expected = state.delay;
	state.delay = -1;
	CFNotificationCenterPostNotification(CFNotificationCenterGetDistributedCenter(), (__bridge CFStringRef)name, nullptr, nullptr, true);
	test_pump_runloop_until(^BOOL{ return state.delay >= 0; }, 3);
	need(state.available && state.delay == expected, "real distributed notification refreshes shared settings without writing user preferences");
	mak4_spring_stop(&state);
	state.delay = -1;
	CFNotificationCenterPostNotification(CFNotificationCenterGetDistributedCenter(), (__bridge CFStringRef)name, nullptr, nullptr, true);
	test_pump_runloop_until(nil, 0.1);
	need(!state.available && state.delay == -1, "stop removes spring observer before its owner is released");
	puts("PASS: isolated distributed spring notification refresh and observer teardown; user settings untouched.");
}

static void workspaceSnapshots() {
	int32_t count = -1;
	auto parse = [&](NSArray *displays) { return mak4_dock_workspace_count((__bridge CFArrayRef)displays, &count) != 0; };
	NSArray *mixed = @[@{@"Spaces": @[@{@"type": @0, @"id64": @1}, @{@"type": @4, @"id64": @2, @"WallSpace": @{@"type": @6, @"id64": @3}}]},
	    @{@"Spaces": @[@{@"type": @0, @"id64": @4}, @{@"type": @0, @"id64": @5}]}];
	need(parse(mixed) && count == 3, "workspace count spans displays and excludes fullscreen/wall spaces");
	need(parse(@[@{@"Spaces": @[@{@"type": @0, @"id64": @6}]}]) && count == 1, "fresh snapshot removes departed workspaces without a stale cache");
	for (NSArray *bad in @[@[], @[@{}], @[@{@"Spaces": @[]}], @[@{@"Spaces": @[@{}]}], @[@{@"Spaces": @[@{@"type": @"0", @"id64": @1}]}],
	    @[@{@"Spaces": @[@{@"type": @0, @"id64": @0}]}], @[@{@"Spaces": @[@{@"type": @0, @"id64": @1}, @{@"type": @0, @"id64": @1}]}],
	    @[@{@"Spaces": @[@{@"type": @4, @"id64": @2}]}]])
		need(!parse(bad) && count == 0, "malformed, duplicate or unavailable workspace state clears the count");
	puts("PASS: workspace snapshots cover multiple displays, fullscreen exclusion, changes and malformed state.");
}

struct Port {
	mach_port_t name = MACH_PORT_NULL;
	explicit Port(bool send = true) : name(test_mach_alloc_recv(send)) {}
	Port(const Port &) = delete;
	~Port() { mach_port_destroy(mach_task_self(), name); }
};

static void noSenders(const Port &callback, const Port &notification) {
	mach_port_t prev = MACH_PORT_NULL;
	need(mach_port_request_notification(mach_task_self(), callback.name, MACH_NOTIFY_NO_SENDERS,
	    0, notification.name, MACH_MSG_TYPE_MAKE_SEND_ONCE, &prev) == KERN_SUCCESS, "request kernel callback-right release notification");
	if (MACH_PORT_VALID(prev)) mach_port_deallocate(mach_task_self(), prev);
}

static void released(const Port &notification, bool expected) {
	mach_no_senders_notification_t msg{};
	auto r = mach_msg(&msg.not_header, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, sizeof msg, notification.name, expected ? 3000 : 0, MACH_PORT_NULL);
	need(expected ? (r == MACH_MSG_SUCCESS && msg.not_header.msgh_id == MACH_NOTIFY_NO_SENDERS) : r == MACH_RCV_TIMED_OUT,
	    expected ? "kernel confirms callback send rights released" : "callback retained while client is registered");
}

static void workspaceContract(mach_port_t service, int32_t enabled, int32_t count) {
	static const mach_msg_size_t sizes[] = {24, 28, 36, 28};
	for (unsigned v = 0; v < 4; ++v) {
		alignas(8) unsigned char bytes[1024]{};
		auto h = (mach_msg_header_t *)bytes;
		h->msgh_id = dockCompatibility::workspaceCountMessage;
		if (v == 3) h->msgh_bits = MACH_MSGH_BITS_COMPLEX;
		auto kr = test_mach_rpc(service, bytes, sizes[v], bytes, sizeof bytes, 2000);
		auto r = (dockCompatibility::WorkspaceCountReply *)bytes;
		need(kr == MACH_MSG_SUCCESS && h->msgh_id == dockCompatibility::workspaceCountMessage + 100, "workspace RPC replies promptly with native id");
		if (v == 0) need(h->msgh_size == 44 && !r->result && !memcmp(&r->ndr, &NDR_record, sizeof NDR_record) && r->enabled == enabled && r->count == count,
		    "workspace reply matches independent native HIServices reference");
		else need(h->msgh_size == sizeof(mig_reply_error_t) && r->result == MIG_BAD_ARGUMENTS, "workspace getter rejects extra fields and complex messages");
	}
	puts("PASS: isolated workspace RPC matches native count, wire sizes, reply id and malformed-message handling.");
}

static void registration(mach_port_t service, mach_port_t callback, uint64_t serial, unsigned v = 0, kern_return_t want = KERN_SUCCESS) {
	alignas(8) unsigned char bytes[1024]{};
	auto req = (dockCompatibility::ClientRegistration *)bytes;
	*req = dockCompatibility::clientRegistration(service, callback, serial);
	mach_msg_size_t size = sizeof *req + (v == 1 ? -4 : v == 2 ? 4 : 0);
	if (v == 3) req->header.msgh_bits &= ~MACH_MSGH_BITS_COMPLEX;
	if (v == 4) req->ndr.int_rep ^= 1;
	if (v == 5) req->body.msgh_descriptor_count = 0;
	if (v == 6) req->processSerial = UINT64_MAX;
	if (v == 7) req->callback.name = MACH_PORT_NULL;
	auto kr = test_mach_rpc(service, bytes, size, bytes, sizeof bytes, 3000);
	auto r = (mig_reply_error_t *)bytes;
	need(kr == MACH_MSG_SUCCESS && r->Head.msgh_id == dockCompatibility::registerClientMessage + 100 &&
	    r->Head.msgh_size == sizeof *r && r->RetCode == want, "registration acknowledgment or rejection matches native MIG shape");
}

static dockCompatibility::ClientGeometry geometry(const Port &callback) {
	alignas(8) unsigned char bytes[1024]{};
	auto h = (mach_msg_header_t *)bytes;
	need(mach_msg(h, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, sizeof bytes, callback.name, 3000, MACH_PORT_NULL) == MACH_MSG_SUCCESS, "initial geometry callback arrives");
	dockCompatibility::ClientGeometry out{};
	bool ok = dockCompatibility::clientGeometry(h, sizeof bytes, out);
	mach_msg_destroy(h);
	need(ok, "initial geometry uses the native 76-byte callback and NDR");
	return out;
}

static bool sameGeometry(const dockCompatibility::ClientGeometry &a, const dockCompatibility::ClientGeometry &b) {
	auto close = [](double x, double y) { return fabs(x - y) < .001; };
	return close(a.x, b.x) && close(a.y, b.y) && close(a.width, b.width) && close(a.height, b.height) &&
	    a.reason == b.reason && a.orientation == b.orientation && a.reserved == b.reserved;
}

static void registrationContract(mach_port_t service, const Port &persistent, const Port &death) {
	ProcessSerialNumber psn{}, foreign{}; pid_t fpid = 0;
	need(GetCurrentProcess(&psn) == noErr, "resolve this client's native PSN");
	uint64_t serial, fserial; static_assert(sizeof serial == sizeof psn, "opaque native serial");
	memcpy(&serial, &psn, sizeof serial);
	Port first, firstDeath(false), reference; noSenders(first, firstDeath);
	mach_port_t native = MACH_PORT_NULL;
	need(bootstrap_look_up(bootstrap_port, "com.apple.dock.server", &native) == KERN_SUCCESS, "find native Dock for independent reference");
	auto req = dockCompatibility::clientRegistration(native, reference.name, serial);
	need(mach_msg(&req.header, MACH_SEND_MSG | MACH_SEND_TIMEOUT, sizeof req, 0, MACH_PORT_NULL, 2000, MACH_PORT_NULL) == MACH_MSG_SUCCESS,
	    "register only this test client's PSN with native Dock");
	auto expected = geometry(reference); mach_port_deallocate(mach_task_self(), native);
	registration(service, first.name, serial);
	need(sameGeometry(expected, geometry(first)), "independent registration matches native Dock's rectangle, reason and orientation");
	for (unsigned v = 1; v <= 7; ++v) registration(service, first.name, serial, v, v == 6 ? KERN_NO_ACCESS : MIG_BAD_ARGUMENTS);
	need(GetFrontProcess(&foreign) == noErr && GetProcessPID(&foreign, &fpid) == noErr && fpid != getpid(),
	    "resolve another application's valid PSN without activating it");
	memcpy(&fserial, &foreign, sizeof fserial);
	registration(service, first.name, fserial, 0, KERN_NO_ACCESS);
	for (mach_msg_size_t size : {24u, 28u, 36u}) {
		alignas(8) unsigned char bytes[1024]{};
		auto h = (mach_msg_header_t *)bytes; h->msgh_id = dockCompatibility::orientationPreferenceMessage;
		auto kr = test_mach_rpc(service, bytes, size, bytes, sizeof bytes, 3000);
		auto r = (dockCompatibility::OrientationPreferenceReply *)bytes;
		need(kr == MACH_MSG_SUCCESS && h->msgh_id == dockCompatibility::orientationPreferenceMessage + 100, "orientation RPC replies with native id");
		if (size == 24) need(h->msgh_size == sizeof *r && !r->result && r->orientation == expected.orientation && r->pinning == 2 && !r->status,
		    "orientation reply matches native field order and system state");
		else need(h->msgh_size == sizeof(mig_reply_error_t) && r->result == MIG_BAD_ARGUMENTS, "orientation rejects extra fields without a misleading success");
	}
	mach_port_deallocate(mach_task_self(), first.name); released(firstDeath, false);
	noSenders(persistent, death);
	registration(service, persistent.name, serial);
	need(sameGeometry(expected, geometry(persistent)), "re-registration delivers initial geometry to the new callback");
	released(firstDeath, true);
	mach_port_deallocate(mach_task_self(), persistent.name); released(death, false);
	puts("PASS: native registration geometry, malformed requests, PSN ownership and callback replacement/right lifetime.");
}

static void malformedNdrRpc(mach_port_t service, mach_msg_id_t op, mach_msg_size_t baseSize, unsigned nvariants, const char *errMsg) {
	for (unsigned v = 0; v < nvariants; ++v) {
		alignas(8) unsigned char bytes[1024]{};
		auto req = (dockCompatibility::SetFloatPreferenceRequest *)bytes;
		req->header.msgh_id = op; req->ndr = NDR_record; req->key = 1; req->value = 1;
		mach_msg_size_t size = baseSize + (v == 0 ? -4 : v == 1 ? 4 : 0);
		if (v == 2) req->ndr.int_rep ^= 1;
		if (v == 3) { req->header.msgh_bits = MACH_MSGH_BITS_COMPLEX; ((mach_msg_body_t *)(bytes + 24))->msgh_descriptor_count = 0; }
		auto kr = test_mach_rpc(service, bytes, size, bytes, sizeof bytes, 2000);
		auto err = (mig_reply_error_t *)bytes;
		need(kr == MACH_MSG_SUCCESS && err->Head.msgh_id == op + 100 && err->Head.msgh_size == 36 && err->RetCode == MIG_BAD_ARGUMENTS, errMsg);
	}
}

static void booleanAndSpringContracts(mach_port_t service, float expected, bool enabled) {
	using namespace dockCompatibility;
	for (uint32_t key : {1u, 5u, 6u, 7u, 8u, UINT32_MAX, 0u, 2u, 3u, 4u})
		for (int32_t val : {0, 1, -1, INT32_MAX}) {
			alignas(8) unsigned char bytes[1024]{};
			auto req = (SetBooleanPreferenceRequest *)bytes;
			req->header.msgh_id = setBooleanPreferenceMessage; req->ndr = NDR_record; req->key = key; req->value = val;
			auto kr = test_mach_rpc(service, bytes, sizeof *req, bytes, sizeof bytes, 2000);
			auto r = (SetBooleanPreferenceReply *)bytes;
			need(kr == MACH_MSG_SUCCESS && r->header.msgh_id == setBooleanPreferenceMessage + 100, "setter replies promptly using native message id");
			if (key == 0 || key == 2 || key == 3 || key == 4)
				need(r->header.msgh_size == 36 && r->result == KERN_NOT_SUPPORTED, "stateful setter explicitly rejected without claiming a mutation");
			else
				need(r->header.msgh_size == 40 && !r->result && !memcmp(&r->ndr, &NDR_record, sizeof NDR_record) &&
				    r->status == (key >= 8 ? -50 : 0), "no-op setter and invalid key use native OSStatus and field order");
		}
	malformedNdrRpc(service, setBooleanPreferenceMessage, sizeof(SetBooleanPreferenceRequest), 4,
	    "setter rejects short, long, foreign-byte-order and complex requests");
	puts("PASS: native no-op boolean setters, arbitrary values, invalid keys, unsupported state and malformed messages.");

	for (auto op : {floatPreferenceMessage, setFloatPreferenceMessage, booleanPreferenceMessage}) {
		for (uint32_t key : (op == booleanPreferenceMessage ? std::initializer_list<uint32_t>{6} : std::initializer_list<uint32_t>{2, 3, UINT32_MAX, 0, 1})) {
			alignas(8) unsigned char bytes[1024]{};
			auto req = (SetFloatPreferenceRequest *)bytes;
			req->header.msgh_id = op; req->ndr = NDR_record; req->key = key; req->value = 9.5f; req->persist = -1;
			mach_msg_size_t size = op == setFloatPreferenceMessage ? 44 : 36;
			auto kr = test_mach_rpc(service, bytes, size, bytes, sizeof bytes, 2000);
			auto h = (mach_msg_header_t *)bytes; auto err = (mig_reply_error_t *)bytes;
			need(kr == MACH_MSG_SUCCESS && h->msgh_id == op + 100, "spring RPC uses native response id without timeout");
			if (key < 2) { need(h->msgh_size == 36 && err->RetCode == KERN_NOT_SUPPORTED, "unimplemented magnification and tile-size state rejected explicitly"); continue; }
			need(!err->RetCode, "spring RPC has successful native MIG result");
			if (op == setFloatPreferenceMessage) need(h->msgh_size == 40 && !((SetFloatPreferenceReply *)bytes)->status, "native float no-op setter and out-of-range keys reply noErr");
			else if (op == booleanPreferenceMessage) need(h->msgh_size == 44 && ((BooleanPreferenceReply *)bytes)->value == enabled && !((BooleanPreferenceReply *)bytes)->status, "boolean key 6 reports native shared spring setting");
			else need(h->msgh_size == 44 && ((FloatPreferenceReply *)bytes)->value == (key == 2 ? expected : 0) && !((FloatPreferenceReply *)bytes)->status,
			    "float getter matches native delay; out-of-range returns zero without paramErr");
		}
		if (op != booleanPreferenceMessage)
			malformedNdrRpc(service, op, op == setFloatPreferenceMessage ? 44 : 36, 4,
			    "float getter/setter reject malformed sizes, NDR and complex envelopes");
	}
	puts("PASS: native spring boolean/float getters and no-op setter, unsupported state, bounds and malformed messages.");
}

static NSString *readLine(NSFileHandle *file) {
	NSMutableData *data = [NSMutableData data]; NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:5];
	while (data.length < 4 * 1024 * 1024) {
		int rem = (int)(deadline.timeIntervalSinceNow * 1000); need(rem > 0, "daemon event deadline");
		pollfd in{file.fileDescriptor, POLLIN, 0}; need(poll(&in, 1, rem) > 0, "daemon output readiness");
		char byte; need(read(file.fileDescriptor, &byte, 1) == 1, "daemon output ended unexpectedly");
		if (byte == '\n') return [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
		[data appendBytes:&byte length:1];
	}
	throw std::runtime_error("oversized daemon event");
}

static NSDictionary *readEvent(NSPipe *out) {
	id v = [NSJSONSerialization JSONObjectWithData:[readLine(out.fileHandleForReading) dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil];
	need([v isKindOfClass:NSDictionary.class], "valid daemon JSON event"); return v;
}

static void runClient(NSString *exe, NSDictionary *env, NSArray<NSString *> *args, const char *errMsg) {
	NSTask *t = [NSTask new]; t.executableURL = [NSURL fileURLWithPath:exe]; t.arguments = args; t.environment = env;
	need([t launchAndReturnError:nil], errMsg); [t waitUntilExit]; need(t.terminationStatus == 0, errMsg);
}

int main(int argc, char **argv) { @autoreleasepool { try {
	if (argc != 4) return 2;
	if (!strcmp(argv[1], "--exit-parent")) {
		NSTask *orphan = [NSTask new]; orphan.executableURL = [NSURL fileURLWithPath:@(argv[2])]; orphan.arguments = @[@(argv[3])];
		NSMutableDictionary *env = [NSProcessInfo.processInfo.environment mutableCopy];
		env[@"MAK4_DOCK_PARENT_PID"] = [NSString stringWithFormat:@"%d", getpid()]; orphan.environment = env;
		NSPipe *ready = [NSPipe pipe]; orphan.standardError = ready; orphan.standardOutput = [NSFileHandle fileHandleWithNullDevice];
		need([orphan launchAndReturnError:nil], "start parent-exit fixture");
		need([readLine(ready.fileHandleForReading) containsString:@"listening on"], "parent-exit daemon ready");
		return 0;
	}
	NSString *name = [NSString stringWithFormat:@"org.mak4.dockd.test.%d", getpid()];
	workspaceSnapshots(); springSnapshots();
	auto nativeSpring = (float (*)())dlsym(RTLD_DEFAULT, "CoreDockGetSpringLoadingTime");
	auto nativeSpringEnabled = (bool (*)())dlsym(RTLD_DEFAULT, "CoreDockIsSpringLoadingEnabled");
	need(nativeSpring && nativeSpringEnabled, "find native spring-setting reference clients");
	float springDelay = nativeSpring(); bool springEnabled = nativeSpringEnabled();
	auto nativeWorkspaces = (int32_t (*)(int32_t *, int32_t *))dlsym(RTLD_DEFAULT, "CoreDockGetWorkspacesCount");
	int32_t wsEnabled = -1, wsTotal = -1;
	need(nativeWorkspaces && !nativeWorkspaces(&wsEnabled, &wsTotal) && wsEnabled == 1 && wsTotal > 0,
	    "read native HIServices workspace reference without redirecting it");
	NSTask *server = [NSTask new]; server.executableURL = [NSURL fileURLWithPath:@(argv[1])]; server.arguments = @[name];
	NSPipe *output = [NSPipe pipe], *diagnostic = [NSPipe pipe]; server.standardOutput = output; server.standardError = diagnostic;
	NSMutableDictionary *serverEnv = [NSProcessInfo.processInfo.environment mutableCopy];
	serverEnv[@"MAK4_DOCK_PARENT_PID"] = [NSString stringWithFormat:@"%d", getpid()]; server.environment = serverEnv;
	@try {
		need([server launchAndReturnError:nil], "start isolated daemon");
		need([readLine(diagnostic.fileHandleForReading) containsString:@"listening on"], "daemon service ready");
		need([readEvent(output)[@"event"] isEqual:@"listening"], "daemon publishes readiness before client events");
		mach_port_t service = MACH_PORT_NULL;
		need(bootstrap_look_up(bootstrap_port, name.UTF8String, &service) == KERN_SUCCESS, "find isolated daemon");
		Port registeredCallback, callbackDeath(false);
		@try {
			registrationContract(service, registeredCallback, callbackDeath);
			workspaceContract(service, wsEnabled, wsTotal);
			booleanAndSpringContracts(service, springDelay, springEnabled);
			for (uint32_t key : {1u, 5u, 7u, 8u, UINT32_MAX, 0u, 4u}) {
				alignas(8) unsigned char bytes[1024]{};
				auto req = (dockCompatibility::BooleanPreferenceRequest *)bytes;
				req->header.msgh_id = 0x17908; req->ndr = NDR_record; req->key = key;
				auto kr = test_mach_rpc(service, bytes, sizeof *req, bytes, sizeof bytes, 2000);
				auto r = (dockCompatibility::BooleanPreferenceReply *)bytes;
				need(kr == MACH_MSG_SUCCESS && r->header.msgh_id == 0x1796c, "getter reply uses native message id without timing out");
				if (key == 0 || key == 4) need(r->header.msgh_size == 36 && r->result == KERN_NOT_SUPPORTED, "unimplemented preference state returns an explicit error");
				else need(r->header.msgh_size == 44 && !r->result && r->value == (key == 7 ? 1 : 0) && r->status == (key >= 8 ? -50 : 0),
				    "constant getter remains unchanged after setters; invalid keys match native value/OSStatus fields");
			}
			puts("PASS: isolated native boolean RPC sizes, reply ids, values, invalid keys and unsupported state.");
			malformedNdrRpc(service, 0x17908, sizeof(dockCompatibility::BooleanPreferenceRequest), 3,
			    "short, long and foreign-byte-order getters rejected without stale success");
			alignas(8) unsigned char bytes[1024]{}; auto req = (mig_reply_error_t *)bytes; req->Head.msgh_id = INT32_MAX;
			need(test_mach_rpc(service, bytes, sizeof(mach_msg_header_t), bytes, sizeof bytes, 2000) == MACH_MSG_SUCCESS &&
			    req->RetCode == MIG_BAD_ID, "unknown daemon RPC explicitly rejected");
		} @finally { mach_port_deallocate(mach_task_self(), service); }
		NSMutableDictionary *cenv = [NSProcessInfo.processInfo.environment mutableCopy];
		cenv[@"DYLD_INSERT_LIBRARIES"] = @(argv[3]); cenv[@"MAK4_DOCK_TEST_SERVICE"] = name;
		NSString *probe = @(argv[2]);
		runClient(probe, cenv, @[@"--get-compat-booleans"], "real HIServices getters accept independent replies");
		runClient(probe, cenv, @[@"--set-compat-booleans"], "real HIServices setters accept independent reply and keep constant getters unchanged");
		runClient(probe, cenv, @[@"--spring-compat", [NSString stringWithFormat:@"%a", (double)springDelay], springEnabled ? @"1" : @"0"],
		    "real HIServices spring clients reach isolated receiver and preserve settings");
		runClient(probe, cenv, @[@"--get-compat-orientation"], "real HIServices orientation getter accepts independent reply");
		runClient(probe, cenv, @[@"--get-compat-workspaces", [@(wsEnabled) stringValue], [@(wsTotal) stringValue]],
		    "real HIServices workspace getter accepts independent reply");
		runClient(probe, cenv, @[@"--register-compat-client"], "real HIServices producer accepts independent registration");
		for (NSNumber *withoutClear in @[@NO, @YES]) {
			NSString *label = @"7 • Küçük 🐧"; NSTask *client = [NSTask new]; client.executableURL = [NSURL fileURLWithPath:probe];
			NSMutableArray *args = [NSMutableArray arrayWithArray:@[@"--label-base64",
			    [[label dataUsingEncoding:NSUTF8StringEncoding] base64EncodedStringWithOptions:0], @"--hold"]];
			if (withoutClear.boolValue) [args addObject:@"--exit-with-badge"];
			client.arguments = args; client.environment = cenv; NSPipe *input = [NSPipe pipe]; client.standardInput = input;
			@try {
				need([client launchAndReturnError:nil], "launch native badge client");
				NSDictionary *set = readEvent(output);
				need([set[@"event"] isEqual:@"set"] && [set[@"pid"] intValue] == client.processIdentifier && [set[@"label"] isEqual:label],
				    "daemon stores exact label under audited sender");
				if (withoutClear.boolValue) [input.fileHandleForWriting closeFile];
				else [input.fileHandleForWriting writeData:[@"c" dataUsingEncoding:NSUTF8StringEncoding]];
				NSDictionary *rem = readEvent(output);
				need([rem[@"event"] isEqual:(withoutClear.boolValue ? @"exit" : @"clear")] && [rem[@"pid"] isEqual:set[@"pid"]] &&
				    [rem[@"pidVersion"] isEqual:set[@"pidVersion"]] && rem[@"label"] == NSNull.null,
				    "badge removed by native clear or owner exit, retaining incarnation identity");
				if (!withoutClear.boolValue) [input.fileHandleForWriting closeFile];
				[client waitUntilExit]; need(client.terminationStatus == 0, "native client exits cleanly");
			} @finally { if (client.running) [client terminate]; }
		}
		[server terminate]; [server waitUntilExit]; need(server.terminationStatus == 0, "daemon stops on SIGTERM");
		released(callbackDeath, true);
		mach_port_t dead = MACH_PORT_NULL; auto result = bootstrap_look_up(bootstrap_port, name.UTF8String, &dead);
		if (result == KERN_SUCCESS) mach_port_deallocate(mach_task_self(), dead);
		need(result != KERN_SUCCESS, "daemon service removed on stop");
		NSString *orphanName = [name stringByAppendingString:@".parent-exit"];
		runClient(@(argv[0]), NSProcessInfo.processInfo.environment, @[@"--exit-parent", @(argv[1]), orphanName], "parent-exit fixture completed");
		NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:5];
		do {
			dead = MACH_PORT_NULL; result = bootstrap_look_up(bootstrap_port, orphanName.UTF8String, &dead);
			if (result == KERN_SUCCESS) { mach_port_deallocate(mach_task_self(), dead); usleep(10000); }
		} while (result == KERN_SUCCESS && deadline.timeIntervalSinceNow > 0);
		need(result != KERN_SUCCESS, "temporary daemon stops when its test parent exits");
		puts("PASS: independent daemon stores/clears native Unicode badges, expires exited owners, rejects unsupported RPC and releases its service.");
	} @finally { if (server.running) { [server terminate]; [server waitUntilExit]; } }
	return 0;
} catch (const std::exception &error) { fprintf(stderr, "FAIL: %s\n", error.what()); return 1; } } }
