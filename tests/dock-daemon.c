#define TEST_FOUNDATION
#define TEST_MACH
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include "helpers.h"
#include "../src/objc.h"
#include <ApplicationServices/ApplicationServices.h>
#include <dlfcn.h>
#include <float.h>
#include <mach/mig_errors.h>
#include <mach/ndr.h>
#include <mach/notify.h>
#include <math.h>
#include <poll.h>
#include <servers/bootstrap.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>

#include "../src/dock/native-state.h"
#include "../src/dock/protocol.h"

extern char **environ;

static pid_t active_server = -1;
static pid_t active_client = -1;
static pid_t active_psn_helper = -1;
static mach_port_t active_service = MACH_PORT_NULL;
static mach_port_t active_reg_cb = MACH_PORT_NULL;
static mach_port_t active_cb_death = MACH_PORT_NULL;
static mach_port_t active_first = MACH_PORT_NULL;
static mach_port_t active_first_death = MACH_PORT_NULL;

static kern_return_t
test_mach_rpc(mach_port_t service, const void *req, mach_msg_size_t req_size,
              void *rep, mach_msg_size_t rep_cap,
              mach_msg_timeout_t timeout_ms)
{
	mach_port_t reply = test_mach_alloc_recv(0);
	mach_msg_header_t *hdr = (mach_msg_header_t *)rep;
	kern_return_t kr;

	CHECK(rep_cap >= req_size);
	if (req != rep)
		memcpy(rep, req, req_size);
	hdr->msgh_bits = (hdr->msgh_bits & MACH_MSGH_BITS_COMPLEX) |
	                 MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,
	                                MACH_MSG_TYPE_MAKE_SEND_ONCE);
	hdr->msgh_remote_port = service;
	hdr->msgh_local_port = reply;
	hdr->msgh_size = req_size;
	kr = mach_msg(hdr, MACH_SEND_MSG | MACH_RCV_MSG | MACH_RCV_TIMEOUT,
	              req_size, rep_cap, reply, timeout_ms, MACH_PORT_NULL);
	mach_port_mod_refs(mach_task_self(), reply, MACH_PORT_RIGHT_RECEIVE,
	                   -1);
	return kr;
}

static void
destroy_port(mach_port_t *port)
{
	if (!MACH_PORT_VALID(*port))
		return;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	mach_port_destroy(mach_task_self(), *port);
#pragma clang diagnostic pop
	*port = MACH_PORT_NULL;
}

static void
cleanup_all(void)
{
	destroy_port(&active_first);
	destroy_port(&active_first_death);
	if (MACH_PORT_VALID(active_service)) {
		mach_port_deallocate(mach_task_self(), active_service);
		active_service = MACH_PORT_NULL;
	}
	destroy_port(&active_reg_cb);
	destroy_port(&active_cb_death);
	if (active_psn_helper > 0) {
		kill(active_psn_helper, SIGTERM);
		test_wait_pid(active_psn_helper);
		active_psn_helper = -1;
	}
	if (active_client > 0) {
		kill(active_client, SIGTERM);
		test_wait_pid(active_client);
		active_client = -1;
	}
	if (active_server > 0) {
		kill(active_server, SIGTERM);
		test_wait_pid(active_server);
		active_server = -1;
	}
}

static void
need(int ok, const char *msg)
{
	if (ok)
		return;
	cleanup_all();
	fprintf(stderr, "FAIL: %s\n", msg);
	exit(1);
}

static id
arr_of(const id *items, unsigned long count)
{
	return MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", const id *,
	            items, unsigned long, count);
}

static id
dict_of(const id *keys, const id *vals, unsigned long count)
{
	return MSG3(id, CLS("NSDictionary"),
	            "dictionaryWithObjects:forKeys:count:", const id *, vals,
	            const id *, keys, unsigned long, count);
}

static id
space_entry(id type, id id64, id wall)
{
	id ks[3], vs[3];
	unsigned long n = 2;

	ks[0] = STR("type");
	vs[0] = type;
	ks[1] = STR("id64");
	vs[1] = id64;
	if (wall) {
		ks[2] = STR("WallSpace");
		vs[2] = wall;
		n = 3;
	}
	return dict_of(ks, vs, n);
}

static id
display_spaces(const id *entries, unsigned long count)
{
	id k[1], v[1];

	k[0] = STR("Spaces");
	v[0] = arr_of(entries, count);
	return dict_of(k, v, 1);
}

static int
spring_delay_ready(void *ctx)
{
	struct mkd_spring_preferences *state = ctx;

	return state->delay >= 0;
}

static void
sentinel_cb(CFNotificationCenterRef center, void *observer, CFStringRef name,
            const void *object, CFDictionaryRef info)
{
	int *seen = observer;

	(void)center;
	(void)name;
	(void)object;
	(void)info;
	*seen = 1;
	CFRunLoopStop(CFRunLoopGetCurrent());
}

static int
sentinel_ready(void *ctx)
{
	return *(int *)ctx != 0;
}

static void
spring_snapshots(void)
{
	static const double edge_delays[] = { -3.0, 0.0, 0.05, 0.1, 0.25,
		                              1.5 };
	struct mkd_spring_preferences state;
	char name_buf[128];
	CFNotificationCenterRef dist;
	CFStringRef name;
	float expected, prev_delay, f, doubled, want;
	int k, sentinel_seen = 0;
	size_t i;

	mkd_spring_init(&state);
	mkd_spring_update(&state, NULL, NULL);
	need(state.enabled && state.delay == 0.668f,
	     "absent global spring preferences use native initializer "
	     "defaults");
	mkd_spring_update(&state, kCFBooleanFalse,
	                   (CFTypeRef)mkd_number(0.5));
	need(!state.enabled && state.delay == 1,
	     "global spring delay is doubled, not copied verbatim");
	mkd_spring_update(&state, (CFTypeRef)STR("true"),
	                   (CFTypeRef)STR("0.8"));
	need(!state.enabled && state.delay == 0.668f,
	     "invalid enabled retains previous state; invalid delay restores "
	     "native fallback");
	for (i = 0; i < TEST_LEN(edge_delays); i++) {
		id num = mkd_number(edge_delays[i]);

		mkd_spring_update(&state, kCFBooleanTrue, (CFTypeRef)num);
		need(state.enabled &&
		             state.delay ==
		                     fmaxf(0.2f, (float)edge_delays[i] * 2),
		     "spring delay uses native minimum and single-precision "
		     "doubling");
	}

	/* Dense monotonicity and boundary-clamp proof across [-1.0, 2.0]. */
	prev_delay = 0.0f;
	for (k = -1000; k <= 2000; k++) {
		double d = (double)k * 0.001;
		id num = mkd_number(d);

		mkd_spring_update(&state, NULL, (CFTypeRef)num);
		f = (float)d;
		doubled = f + f;
		want = (double)doubled < 0.2 ? 0.2f : doubled;
		need(state.delay >= 0.2f && state.delay == want &&
		             state.delay >= prev_delay,
		     "spring delay dense sweep monotonic and clamped at 0.2s");
		prev_delay = state.delay;
	}

	/* Float32 precision boundary around 0.1f and IEEE special values. */
	{
		float bvals[9];

		bvals[0] = -FLT_MAX;
		bvals[1] = -INFINITY;
		bvals[2] = -0.0f;
		bvals[3] = nextafterf(0.1f, 0.0f);
		bvals[4] = 0.1f;
		bvals[5] = nextafterf(0.1f, 1.0f);
		bvals[6] = FLT_MAX * 0.25f;
		bvals[7] = FLT_MAX;
		bvals[8] = INFINITY;
		prev_delay = 0.0f;
		for (i = 0; i < TEST_LEN(bvals); i++) {
			id num = mkd_number((double)bvals[i]);

			mkd_spring_update(&state, NULL, (CFTypeRef)num);
			doubled = bvals[i] + bvals[i];
			want = (double)doubled < 0.2 ? 0.2f : doubled;
			need(state.delay >= 0.2f && state.delay == want &&
			             state.delay >= prev_delay,
			     "spring delay float32 boundary/inf clamp proof");
			prev_delay = state.delay;
		}
		mkd_spring_update(&state, NULL, (CFTypeRef)mkd_number(NAN));
		need(isnan(state.delay), "spring delay preserves NaN input");
		mkd_spring_update(&state, kCFBooleanTrue,
		                   (CFTypeRef)mkd_number(0.334));
	}
	puts("PASS: spring settings defaults, dense monotonicity, boundary "
	     "clamp and invalid-type refresh behavior.");

	snprintf(name_buf, sizeof(name_buf), "org.makde.dockd.test.spring.%d",
	         getpid());
	name = CFStringCreateWithCString(NULL, name_buf,
	                                 kCFStringEncodingUTF8);
	dist = CFNotificationCenterGetDistributedCenter();
	need(mkd_spring_start(&state, name),
	     "start spring observer on an isolated notification name");
	expected = state.delay;
	state.delay = -1;
	CFNotificationCenterPostNotification(dist, name, NULL, NULL, 1);
	test_pump_runloop_until(spring_delay_ready, &state, 3);
	need(state.available && state.delay == expected,
	     "real distributed notification refreshes shared settings without "
	     "writing user preferences");

	/* Stop observer and fence delivery with a sentinel on the same center.
	 */
	mkd_spring_stop(&state);
	state.delay = -1;
	CFNotificationCenterAddObserver(
		dist, &sentinel_seen, sentinel_cb, name, NULL,
		CFNotificationSuspensionBehaviorDeliverImmediately);
	CFNotificationCenterPostNotification(dist, name, NULL, NULL, 1);
	test_pump_runloop_until(sentinel_ready, &sentinel_seen, 3);
	CFNotificationCenterRemoveObserver(dist, &sentinel_seen, name, NULL);
	need(sentinel_seen && !state.available && state.delay == -1,
	     "stop removes spring observer before sentinel notification");
	CFRelease(name);
	puts("PASS: isolated distributed spring notification refresh and "
	     "sentinel-fenced teardown; user settings untouched.");
}

static void
workspace_snapshots(void)
{
	int32_t count = -1;
	id d1s[2], d2s[2], mixed_arr[2], single_s[1], single_d[1];
	id bad_list[8], tmp[2], d_tmp[1];
	size_t i;

	d1s[0] = space_entry(mkd_integer(0), mkd_integer(1), nil);
	d1s[1] = space_entry(
		mkd_integer(4), mkd_integer(2),
		space_entry(mkd_integer(6), mkd_integer(3), nil));
	d2s[0] = space_entry(mkd_integer(0), mkd_integer(4), nil);
	d2s[1] = space_entry(mkd_integer(0), mkd_integer(5), nil);
	mixed_arr[0] = display_spaces(d1s, 2);
	mixed_arr[1] = display_spaces(d2s, 2);
	need(mkd_dock_workspace_count((CFArrayRef)arr_of(mixed_arr, 2),
	                               &count) != 0 &&
	             count == 3,
	     "workspace count spans displays and excludes fullscreen/wall "
	     "spaces");

	single_s[0] = space_entry(mkd_integer(0), mkd_integer(6), nil);
	single_d[0] = display_spaces(single_s, 1);
	need(mkd_dock_workspace_count((CFArrayRef)arr_of(single_d, 1),
	                               &count) != 0 &&
	             count == 1,
	     "fresh snapshot removes departed workspaces without a stale "
	     "cache");

	bad_list[0] = arr_of(NULL, 0);
	d_tmp[0] = dict_of(NULL, NULL, 0);
	bad_list[1] = arr_of(d_tmp, 1);
	d_tmp[0] = display_spaces(NULL, 0);
	bad_list[2] = arr_of(d_tmp, 1);
	tmp[0] = dict_of(NULL, NULL, 0);
	d_tmp[0] = display_spaces(tmp, 1);
	bad_list[3] = arr_of(d_tmp, 1);
	tmp[0] = space_entry(STR("0"), mkd_integer(1), nil);
	d_tmp[0] = display_spaces(tmp, 1);
	bad_list[4] = arr_of(d_tmp, 1);
	tmp[0] = space_entry(mkd_integer(0), mkd_integer(0), nil);
	d_tmp[0] = display_spaces(tmp, 1);
	bad_list[5] = arr_of(d_tmp, 1);
	tmp[0] = space_entry(mkd_integer(0), mkd_integer(1), nil);
	tmp[1] = space_entry(mkd_integer(0), mkd_integer(1), nil);
	d_tmp[0] = display_spaces(tmp, 2);
	bad_list[6] = arr_of(d_tmp, 1);
	tmp[0] = space_entry(mkd_integer(4), mkd_integer(2), nil);
	d_tmp[0] = display_spaces(tmp, 1);
	bad_list[7] = arr_of(d_tmp, 1);

	for (i = 0; i < TEST_LEN(bad_list); i++)
		need(mkd_dock_workspace_count((CFArrayRef)bad_list[i],
		                               &count) == 0 &&
		             count == 0,
		     "malformed, duplicate or unavailable workspace state "
		     "clears the count");
	puts("PASS: workspace snapshots cover multiple displays, fullscreen "
	     "exclusion, changes and malformed state.");
}

static void
no_senders(mach_port_t callback, mach_port_t notification)
{
	mach_port_t prev = MACH_PORT_NULL;

	need(mach_port_request_notification(
		     mach_task_self(), callback, MACH_NOTIFY_NO_SENDERS, 0,
		     notification, MACH_MSG_TYPE_MAKE_SEND_ONCE,
		     &prev) == KERN_SUCCESS,
	     "request kernel callback-right release notification");
	if (MACH_PORT_VALID(prev))
		mach_port_deallocate(mach_task_self(), prev);
}

static void
released(mach_port_t notification, int expected)
{
	mach_no_senders_notification_t msg = { 0 };
	kern_return_t r;

	r = mach_msg(&msg.not_header, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0,
	             sizeof(msg), notification, expected ? 3000 : 0,
	             MACH_PORT_NULL);
	need(expected ? (r == MACH_MSG_SUCCESS &&
	                 msg.not_header.msgh_id == MACH_NOTIFY_NO_SENDERS) :
	                r == MACH_RCV_TIMED_OUT,
	     expected ? "kernel confirms callback send rights released" :
	                "callback retained while client is registered");
}

static void
workspace_contract(mach_port_t service, int32_t enabled, int32_t count)
{
	static const mach_msg_size_t sizes[] = { 24, 28, 36, 28 };
	unsigned v;

	for (v = 0; v < 4; ++v) {
		_Alignas(8) unsigned char bytes[1024] = { 0 };
		mach_msg_header_t *h = (mach_msg_header_t *)bytes;
		struct mkd_dock_workspace_count_reply *r =
			(struct mkd_dock_workspace_count_reply *)bytes;

		h->msgh_id = MKD_DOCK_WORKSPACE_COUNT_MSG;
		if (v == 3)
			h->msgh_bits = MACH_MSGH_BITS_COMPLEX;
		need(test_mach_rpc(service, bytes, sizes[v], bytes,
		                   sizeof(bytes), 2000) == MACH_MSG_SUCCESS &&
		             h->msgh_id == MKD_DOCK_WORKSPACE_COUNT_MSG + 100,
		     "workspace RPC replies promptly with native id");
		if (v == 0)
			need(h->msgh_size == 44 && !r->result &&
			             !memcmp(&r->ndr, &NDR_record,
			                     sizeof(NDR_record)) &&
			             r->enabled == enabled &&
			             r->count == count,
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
	_Alignas(8) unsigned char bytes[1024] = { 0 };
	struct mkd_dock_client_registration *req =
		(struct mkd_dock_client_registration *)bytes;
	mach_msg_size_t size = (mach_msg_size_t)(sizeof(*req) + (v == 1 ? -4 :
	                                                         v == 2 ? 4 :
	                                                                  0));
	mig_reply_error_t *r = (mig_reply_error_t *)bytes;

	mkd_dock_client_registration_init(req, service, callback, serial);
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
	need(test_mach_rpc(service, bytes, size, bytes, sizeof(bytes), 3000) ==
	                     MACH_MSG_SUCCESS &&
	             r->Head.msgh_id == MKD_DOCK_REGISTER_CLIENT_MSG + 100 &&
	             r->Head.msgh_size == sizeof(*r) && r->RetCode == want,
	     "registration acknowledgment or rejection matches native MIG "
	     "shape");
}

static struct mkd_dock_client_geometry
geometry(mach_port_t callback)
{
	_Alignas(8) unsigned char bytes[1024] = { 0 };
	mach_msg_header_t *h = (mach_msg_header_t *)bytes;
	struct mkd_dock_client_geometry out = { 0 };
	int ok;

	need(mach_msg(h, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, sizeof(bytes),
	              callback, 3000, MACH_PORT_NULL) == MACH_MSG_SUCCESS,
	     "initial geometry callback arrives");
	ok = mkd_dock_client_geometry_decode(h, sizeof(bytes), &out) != 0;
	mach_msg_destroy(h);
	need(ok, "initial geometry uses the native 76-byte callback and NDR");
	return out;
}

static int
same_geometry(const struct mkd_dock_client_geometry *a,
              const struct mkd_dock_client_geometry *b)
{
	return fabs(a->x - b->x) < 0.001 && fabs(a->y - b->y) < 0.001 &&
	       fabs(a->width - b->width) < 0.001 &&
	       fabs(a->height - b->height) < 0.001 && a->reason == b->reason &&
	       a->orientation == b->orientation && a->reserved == b->reserved;
}

static pid_t spawn_proc(char *const *args, char *const *env, int in_fd,
                        int out_fd, int err_fd, const int *close_fds,
                        size_t nclose);

static int
geometry_within_displays(const struct mkd_dock_client_geometry *g)
{
	CGDirectDisplayID displays[16];
	uint32_t count = 0, i;
	CGRect uni = CGRectNull;

	if (!isfinite(g->x) || !isfinite(g->y) || !isfinite(g->width) ||
	    !isfinite(g->height) || g->width < 0.0 || g->height < 0.0)
		return 0;
	if (CGGetActiveDisplayList(16, displays, &count) != kCGErrorSuccess ||
	    !count)
		uni = CGDisplayBounds(CGMainDisplayID());
	else
		for (i = 0; i < count; i++)
			uni = CGRectUnion(uni, CGDisplayBounds(displays[i]));
	if (CGRectIsNull(uni) || uni.size.width <= 0.0 ||
	    uni.size.height <= 0.0)
		return 0;
	return g->width <= uni.size.width + 1.0 &&
	       g->height <= uni.size.height + 1.0;
}

static uint64_t
resolve_foreign_psn(const char *self_exe, int *helper_pipe)
{
	ProcessSerialNumber foreign = { 0, 0 };
	pid_t fpid = 0;
	uint64_t fserial = 0;
	int in_p[2], out_p[2], cfds[4];
	char *args[3];

	*helper_pipe = -1;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	if (GetProcessForPID(1, &foreign) == noErr &&
	    GetProcessPID(&foreign, &fpid) == noErr && fpid != getpid()) {
		memcpy(&fserial, &foreign, sizeof(fserial));
		return fserial;
	}
#pragma clang diagnostic pop

	need(pipe(in_p) == 0 && pipe(out_p) == 0, "create PSN helper pipes");
	args[0] = (char *)self_exe;
	args[1] = "--psn-helper";
	args[2] = NULL;
	cfds[0] = in_p[0];
	cfds[1] = in_p[1];
	cfds[2] = out_p[0];
	cfds[3] = out_p[1];
	active_psn_helper =
		spawn_proc(args, NULL, in_p[0], out_p[1], -1, cfds, 4);
	close(in_p[0]);
	close(out_p[1]);
	need(active_psn_helper > 0, "spawn foreign PSN helper");
	test_fd_transfer(out_p[0], &foreign, sizeof(foreign), 0);
	close(out_p[0]);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	need(GetProcessPID(&foreign, &fpid) == noErr &&
	             fpid == active_psn_helper && fpid != getpid(),
	     "verify spawned helper has distinct valid PSN");
#pragma clang diagnostic pop
	memcpy(&fserial, &foreign, sizeof(fserial));
	*helper_pipe = in_p[1];
	return fserial;
}

static void
registration_contract(mach_port_t service, mach_port_t persistent,
                      mach_port_t death, const char *self_exe)
{
	static const mach_msg_size_t sizes[] = { 24u, 28u, 36u };
	ProcessSerialNumber psn = { 0 };
	uint64_t serial, fserial;
	struct mkd_dock_geometry native_state = { 0 };
	struct mkd_dock_client_geometry expected = { 0 }, got;
	int helper_pipe = -1;
	unsigned v;
	size_t i;

	_Static_assert(sizeof(serial) == sizeof(psn), "opaque native serial");
	active_first = test_mach_alloc_recv(1);
	active_first_death = test_mach_alloc_recv(0);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	need(GetCurrentProcess(&psn) == noErr,
	     "resolve this client's native PSN");
#pragma clang diagnostic pop
	memcpy(&serial, &psn, sizeof(serial));

	no_senders(active_first, active_first_death);
	need(mkd_dock_geometry_read(&native_state) != 0,
	     "read native SkyLight Dock geometry");
	expected.x = native_state.frame.origin.x;
	expected.y = native_state.frame.origin.y;
	expected.width = native_state.frame.size.width;
	expected.height = native_state.frame.size.height;
	expected.reason = native_state.reason;
	expected.orientation = native_state.orientation;
	expected.reserved = 0;

	registration(service, active_first, serial, 0, KERN_SUCCESS);
	got = geometry(active_first);
	need(same_geometry(&expected, &got) && geometry_within_displays(&got),
	     "independent registration matches native SkyLight geometry and "
	     "display bounds");

	for (v = 1; v <= 7; ++v)
		registration(service, active_first, serial, v,
		             v == 6 ? KERN_NO_ACCESS : MIG_BAD_ARGUMENTS);
	fserial = resolve_foreign_psn(self_exe, &helper_pipe);
	registration(service, active_first, fserial, 0, KERN_NO_ACCESS);
	if (helper_pipe >= 0) {
		close(helper_pipe);
		need(test_wait_pid(active_psn_helper) == 0,
		     "foreign PSN helper exits cleanly");
		active_psn_helper = -1;
	}
	for (i = 0; i < TEST_LEN(sizes); ++i) {
		_Alignas(8) unsigned char bytes[1024] = { 0 };
		mach_msg_header_t *h = (mach_msg_header_t *)bytes;
		struct mkd_dock_orientation_pref_reply *r =
			(struct mkd_dock_orientation_pref_reply *)bytes;

		h->msgh_id = MKD_DOCK_ORIENTATION_PREF_MSG;
		need(test_mach_rpc(service, bytes, sizes[i], bytes,
		                   sizeof(bytes), 3000) == MACH_MSG_SUCCESS &&
		             h->msgh_id ==
		                     MKD_DOCK_ORIENTATION_PREF_MSG + 100,
		     "orientation RPC replies with native id");
		if (sizes[i] == 24)
			need(h->msgh_size == sizeof(*r) && !r->result &&
			             r->orientation == expected.orientation &&
			             r->pinning == 2 && !r->status,
			     "orientation reply matches native field order "
			     "and system state");
		else
			need(h->msgh_size == sizeof(mig_reply_error_t) &&
			             r->result == MIG_BAD_ARGUMENTS,
			     "orientation rejects extra fields without a "
			     "misleading success");
	}
	mach_port_deallocate(mach_task_self(), active_first);
	released(active_first_death, 0);
	no_senders(persistent, death);
	registration(service, persistent, serial, 0, KERN_SUCCESS);
	got = geometry(persistent);
	need(same_geometry(&expected, &got),
	     "re-registration delivers initial geometry to the new callback");
	released(active_first_death, 1);
	mach_port_deallocate(mach_task_self(), persistent);
	released(death, 0);
	destroy_port(&active_first);
	destroy_port(&active_first_death);
	puts("PASS: native registration geometry, malformed requests, PSN "
	     "ownership and callback replacement/right lifetime.");
}

static void
malformed_ndr_rpc(mach_port_t service, mach_msg_id_t op,
                  mach_msg_size_t base_size, unsigned nvariants,
                  const char *err_msg)
{
	unsigned v;

	for (v = 0; v < nvariants; ++v) {
		_Alignas(8) unsigned char bytes[1024] = { 0 };
		struct mkd_dock_set_float_pref_req *req =
			(struct mkd_dock_set_float_pref_req *)bytes;
		mach_msg_size_t size =
			(mach_msg_size_t)(base_size + (v == 0 ? -4 :
			                               v == 1 ? 4 :
			                                        0));
		mig_reply_error_t *err = (mig_reply_error_t *)bytes;

		req->header.msgh_id = op;
		req->ndr = NDR_record;
		req->key = 1;
		req->value = 1;
		if (v == 2)
			req->ndr.int_rep ^= 1;
		if (v == 3) {
			req->header.msgh_bits = MACH_MSGH_BITS_COMPLEX;
			((mach_msg_body_t *)(bytes + 24))
				->msgh_descriptor_count = 0;
		}
		need(test_mach_rpc(service, bytes, size, bytes, sizeof(bytes),
		                   2000) == MACH_MSG_SUCCESS &&
		             err->Head.msgh_id == op + 100 &&
		             err->Head.msgh_size == 36 &&
		             err->RetCode == MIG_BAD_ARGUMENTS,
		     err_msg);
	}
}

static void
boolean_and_spring_contracts(mach_port_t service, float expected, int enabled)
{
	static const uint32_t bkeys[] = { 1u,         5u, 6u, 7u, 8u,
	                                  UINT32_MAX, 0u, 2u, 3u, 4u };
	static const int32_t bvals[] = { 0, 1, -1, INT32_MAX };
	static const mach_msg_id_t sops[] = { MKD_DOCK_FLOAT_PREF_MSG,
	                                      MKD_DOCK_SET_FLOAT_PREF_MSG,
	                                      MKD_DOCK_BOOL_PREF_MSG };
	static const uint32_t fkeys[] = { 2u, 3u, UINT32_MAX, 0u, 1u };
	static const uint32_t b6keys[] = { 6u };
	size_t ik, iv, io;

	for (ik = 0; ik < TEST_LEN(bkeys); ++ik) {
		uint32_t key = bkeys[ik];

		for (iv = 0; iv < TEST_LEN(bvals); ++iv) {
			_Alignas(8) unsigned char bytes[1024] = { 0 };
			struct mkd_dock_set_bool_pref_req *req =
				(struct mkd_dock_set_bool_pref_req *)bytes;
			struct mkd_dock_set_bool_pref_reply *r =
				(struct mkd_dock_set_bool_pref_reply *)bytes;

			req->header.msgh_id = MKD_DOCK_SET_BOOL_PREF_MSG;
			req->ndr = NDR_record;
			req->key = key;
			req->value = bvals[iv];
			need(test_mach_rpc(service, bytes, sizeof(*req), bytes,
			                   sizeof(bytes),
			                   2000) == MACH_MSG_SUCCESS &&
			             r->header.msgh_id ==
			                     MKD_DOCK_SET_BOOL_PREF_MSG + 100,
			     "setter replies promptly using native message "
			     "id");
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
	malformed_ndr_rpc(service, MKD_DOCK_SET_BOOL_PREF_MSG,
	                  sizeof(struct mkd_dock_set_bool_pref_req), 4,
	                  "setter rejects short, long, foreign-byte-order and "
	                  "complex requests");
	puts("PASS: native no-op boolean setters, arbitrary values, invalid "
	     "keys, unsupported state and malformed messages.");

	for (io = 0; io < TEST_LEN(sops); ++io) {
		mach_msg_id_t op = sops[io];
		const uint32_t *keys =
			op == MKD_DOCK_BOOL_PREF_MSG ? b6keys : fkeys;
		size_t nkeys = op == MKD_DOCK_BOOL_PREF_MSG ?
		                       TEST_LEN(b6keys) :
		                       TEST_LEN(fkeys);

		for (ik = 0; ik < nkeys; ++ik) {
			uint32_t key = keys[ik];
			_Alignas(8) unsigned char bytes[1024] = { 0 };
			struct mkd_dock_set_float_pref_req *req =
				(struct mkd_dock_set_float_pref_req *)bytes;
			mach_msg_size_t size =
				op == MKD_DOCK_SET_FLOAT_PREF_MSG ? 44 : 36;
			mach_msg_header_t *h = (mach_msg_header_t *)bytes;
			mig_reply_error_t *err = (mig_reply_error_t *)bytes;

			req->header.msgh_id = op;
			req->ndr = NDR_record;
			req->key = key;
			req->value = 9.5f;
			req->persist = -1;
			need(test_mach_rpc(service, bytes, size, bytes,
			                   sizeof(bytes),
			                   2000) == MACH_MSG_SUCCESS &&
			             h->msgh_id == op + 100,
			     "spring RPC uses native response id without "
			     "timeout");
			if (key < 2) {
				need(h->msgh_size == 36 &&
				             err->RetCode ==
				                     KERN_NOT_SUPPORTED,
				     "unimplemented magnification and "
				     "tile-size state rejected explicitly");
				continue;
			}
			need(!err->RetCode,
			     "spring RPC has successful native MIG result");
			if (op == MKD_DOCK_SET_FLOAT_PREF_MSG)
				need(h->msgh_size == 40 &&
				             !((struct
				                mkd_dock_set_bool_pref_reply
				                        *)bytes)
				                      ->status,
				     "native float no-op setter and "
				     "out-of-range keys reply noErr");
			else if (op == MKD_DOCK_BOOL_PREF_MSG)
				need(h->msgh_size == 44 &&
				             ((struct mkd_dock_bool_pref_reply
				                       *)bytes)
				                             ->value ==
				                     enabled &&
				             !((struct
				                mkd_dock_bool_pref_reply *)
				                       bytes)
				                      ->status,
				     "boolean key 6 reports native shared "
				     "spring setting");
			else
				need(h->msgh_size == 44 &&
				             ((struct
				               mkd_dock_float_pref_reply *)
				                      bytes)
				                             ->value ==
				                     (key == 2 ? expected :
				                                 0) &&
				             !((struct
				                mkd_dock_float_pref_reply *)
				                       bytes)
				                      ->status,
				     "float getter matches native delay; "
				     "out-of-range returns zero without "
				     "paramErr");
		}
		if (op != MKD_DOCK_BOOL_PREF_MSG)
			malformed_ndr_rpc(
				service, op,
				op == MKD_DOCK_SET_FLOAT_PREF_MSG ? 44 : 36,
				4,
				"float getter/setter reject malformed sizes, "
				"NDR and complex envelopes");
	}
	puts("PASS: native spring boolean/float getters and no-op setter, "
	     "unsupported state, bounds and malformed messages.");
}

static char *
read_line(int fd)
{
	size_t cap = 256, len = 0;
	char *buf;
	CFAbsoluteTime deadline = CFAbsoluteTimeGetCurrent() + 5.0;

	buf = malloc(cap);
	CHECK(buf != NULL);
	while (len < 4 * 1024 * 1024) {
		int rem =
			(int)((deadline - CFAbsoluteTimeGetCurrent()) * 1000);
		struct pollfd in;
		char byte = '\0';

		in.fd = fd;
		in.events = POLLIN;
		in.revents = 0;
		need(rem > 0 && poll(&in, 1, rem) > 0 &&
		             read(fd, &byte, 1) == 1,
		     "daemon output readiness/delivery");
		if (byte == '\n') {
			buf[len] = '\0';
			return buf;
		}
		if (len + 1 >= cap) {
			cap *= 2;
			buf = realloc(buf, cap);
			CHECK(buf != NULL);
		}
		buf[len++] = byte;
	}
	free(buf);
	need(0, "oversized daemon event");
	return NULL;
}

static id
read_event(int fd)
{
	char *line = read_line(fd);
	id data, v;

	data = MSG2(id, CLS("NSData"), "dataWithBytes:length:", const void *,
	            line, unsigned long, strlen(line));
	free(line);
	v = MSG3(id, CLS("NSJSONSerialization"),
	         "JSONObjectWithData:options:error:", id, data, unsigned long,
	         0UL, id *, NULL);
	need(mkd_kind(v, "NSDictionary"), "valid daemon JSON event");
	return v;
}

static char *
base64_encode(const unsigned char *in, size_t len)
{
	static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopq"
				  "rstuvwxyz0123456789+/";
	char *out;
	size_t i, j = 0;

	out = malloc(((len + 2) / 3) * 4 + 1);
	CHECK(out != NULL);
	for (i = 0; i < len; i += 3) {
		unsigned v = (unsigned)in[i] << 16;

		if (i + 1 < len)
			v |= (unsigned)in[i + 1] << 8;
		if (i + 2 < len)
			v |= (unsigned)in[i + 2];
		out[j++] = tbl[(v >> 18) & 63];
		out[j++] = tbl[(v >> 12) & 63];
		out[j++] = (i + 1 < len) ? tbl[(v >> 6) & 63] : '=';
		out[j++] = (i + 2 < len) ? tbl[v & 63] : '=';
	}
	out[j] = '\0';
	return out;
}

static char **
make_env(const char *const *keys, const char *const *vals, size_t nover)
{
	size_t count = 0, out = 0, i, j;
	char **env;

	while (environ && environ[count])
		count++;
	env = calloc(count + nover + 1, sizeof(*env));
	CHECK(env != NULL);
	for (i = 0; i < count; i++) {
		int skip = 0;

		for (j = 0; j < nover; j++) {
			size_t klen = strlen(keys[j]);

			if (!strncmp(environ[i], keys[j], klen) &&
			    environ[i][klen] == '=') {
				skip = 1;
				break;
			}
		}
		if (skip)
			continue;
		env[out++] = strdup(environ[i]);
		CHECK(env[out - 1] != NULL);
	}
	for (j = 0; j < nover; j++)
		env[out++] = test_aprintf("%s=%s", keys[j], vals[j]);
	env[out] = NULL;
	return env;
}

static void
free_env(char **env)
{
	size_t i;

	if (!env)
		return;
	for (i = 0; env[i]; i++)
		free(env[i]);
	free(env);
}

static pid_t
spawn_proc(char *const *args, char *const *env, int in_fd, int out_fd,
           int err_fd, const int *close_fds, size_t nclose)
{
	posix_spawn_file_actions_t actions;
	pid_t pid = -1;
	size_t i;
	int rc;

	posix_spawn_file_actions_init(&actions);
	if (in_fd >= 0)
		posix_spawn_file_actions_adddup2(&actions, in_fd,
		                                 STDIN_FILENO);
	if (out_fd >= 0)
		posix_spawn_file_actions_adddup2(&actions, out_fd,
		                                 STDOUT_FILENO);
	if (err_fd >= 0)
		posix_spawn_file_actions_adddup2(&actions, err_fd,
		                                 STDERR_FILENO);
	for (i = 0; i < nclose; i++)
		if (close_fds[i] >= 0)
			posix_spawn_file_actions_addclose(&actions,
			                                  close_fds[i]);
	rc = posix_spawn(&pid, args[0], &actions, NULL, args,
	                 env ? env : environ);
	posix_spawn_file_actions_destroy(&actions);
	return rc == 0 ? pid : -1;
}

static void
run_client(const char *exe, char *const *env, const char *const *extra,
           size_t nextra, const char *err_msg)
{
	char *args[8];
	pid_t pid;
	size_t i;

	args[0] = (char *)exe;
	for (i = 0; i < nextra; i++)
		args[i + 1] = (char *)extra[i];
	args[nextra + 1] = NULL;
	pid = spawn_proc(args, env, -1, -1, -1, NULL, 0);
	need(pid > 0, err_msg);
	need(test_wait_pid(pid) == 0, err_msg);
}

static void
run_daemon_suite(char **argv)
{
	static const uint32_t gkeys[] = { 1u, 5u, 7u, 8u, UINT32_MAX, 0u, 4u };
	char name[128], orphan_name[160], pid_str[32];
	char delay_str[64], wse_str[32], wst_str[32];
	float (*native_spring)(void);
	unsigned char (*native_spring_enabled)(void);
	int32_t (*native_workspaces)(int32_t *, int32_t *);
	float spring_delay;
	int spring_enabled, out_pipe[2], err_pipe[2], without_clear;
	int close_list[4];
	int32_t ws_enabled = -1, ws_total = -1;
	const char *skeys[1], *svals[1], *ckeys[2], *cvals[2];
	char **server_env, **client_env;
	char *sargs[3];
	char *diag_line;
	mach_port_t dead;
	kern_return_t result;
	CFAbsoluteTime deadline;
	size_t ig;

	snprintf(name, sizeof(name), "org.makde.dockd.test.%d", getpid());
	native_spring = (float (*)(void))dlsym(RTLD_DEFAULT,
	                                       "CoreDockGetSpringLoadingTime");
	native_spring_enabled = (unsigned char (*)(void))dlsym(
		RTLD_DEFAULT, "CoreDockIsSpringLoadingEnabled");
	native_workspaces = (int32_t (*)(int32_t *, int32_t *))dlsym(
		RTLD_DEFAULT, "CoreDockGetWorkspacesCount");

	workspace_snapshots();
	spring_snapshots();
	need(native_spring && native_spring_enabled,
	     "find native spring-setting reference clients");
	spring_delay = native_spring();
	spring_enabled = native_spring_enabled() != 0;
	need(native_workspaces && !native_workspaces(&ws_enabled, &ws_total) &&
	             ws_enabled == 1 && ws_total > 0,
	     "read native HIServices workspace reference without redirecting "
	     "it");

	need(pipe(out_pipe) == 0 && pipe(err_pipe) == 0,
	     "create daemon pipes");
	snprintf(pid_str, sizeof(pid_str), "%d", getpid());
	skeys[0] = "MKD_DOCK_PARENT_PID";
	svals[0] = pid_str;
	server_env = make_env(skeys, svals, 1);
	sargs[0] = argv[1];
	sargs[1] = name;
	sargs[2] = NULL;
	close_list[0] = out_pipe[0];
	close_list[1] = out_pipe[1];
	close_list[2] = err_pipe[0];
	close_list[3] = err_pipe[1];
	active_server = spawn_proc(sargs, server_env, -1, out_pipe[1],
	                           err_pipe[1], close_list, 4);
	free_env(server_env);
	close(out_pipe[1]);
	close(err_pipe[1]);
	need(active_server > 0, "start and find isolated daemon");
	diag_line = read_line(err_pipe[0]);
	need(strstr(diag_line, "listening on") != NULL,
	     "start and find isolated daemon");
	free(diag_line);
	need(MSG1(BOOL, mkd_get(read_event(out_pipe[0]), "event"),
	          "isEqual:", id, STR("listening")) &&
	             bootstrap_look_up(bootstrap_port, name,
	                               &active_service) == KERN_SUCCESS,
	     "start and find isolated daemon");

	active_reg_cb = test_mach_alloc_recv(1);
	active_cb_death = test_mach_alloc_recv(0);
	{
		_Alignas(8) unsigned char bytes[1024] = { 0 };
		mig_reply_error_t *req = (mig_reply_error_t *)bytes;

		registration_contract(active_service, active_reg_cb,
		                      active_cb_death, argv[0]);
		workspace_contract(active_service, ws_enabled, ws_total);
		boolean_and_spring_contracts(active_service, spring_delay,
		                             spring_enabled);
		for (ig = 0; ig < TEST_LEN(gkeys); ++ig) {
			uint32_t key = gkeys[ig];
			_Alignas(8) unsigned char gbytes[1024] = { 0 };
			struct mkd_dock_bool_pref_req *greq =
				(struct mkd_dock_bool_pref_req *)gbytes;
			struct mkd_dock_bool_pref_reply *r =
				(struct mkd_dock_bool_pref_reply *)gbytes;

			greq->header.msgh_id = 0x17908;
			greq->ndr = NDR_record;
			greq->key = key;
			need(test_mach_rpc(active_service, gbytes,
			                   sizeof(*greq), gbytes,
			                   sizeof(gbytes),
			                   2000) == MACH_MSG_SUCCESS &&
			             r->header.msgh_id == 0x1796c,
			     "getter reply uses native message id without "
			     "timing out");
			if (key == 0 || key == 4)
				need(r->header.msgh_size == 36 &&
				             r->result == KERN_NOT_SUPPORTED,
				     "unimplemented preference state returns "
				     "an explicit error");
			else
				need(r->header.msgh_size == 44 && !r->result &&
				             r->value == (key == 7 ? 1 : 0) &&
				             r->status == (key >= 8 ? -50 : 0),
				     "constant getter remains unchanged after "
				     "setters; invalid keys match native "
				     "value/OSStatus fields");
		}
		puts("PASS: isolated native boolean RPC sizes, reply ids, "
		     "values, invalid keys and unsupported state.");
		malformed_ndr_rpc(active_service, 0x17908,
		                  sizeof(struct mkd_dock_bool_pref_req), 3,
		                  "short, long and foreign-byte-order getters "
		                  "rejected without stale success");
		req->Head.msgh_id = INT32_MAX;
		need(test_mach_rpc(active_service, bytes,
		                   sizeof(mach_msg_header_t), bytes,
		                   sizeof(bytes), 2000) == MACH_MSG_SUCCESS &&
		             req->RetCode == MIG_BAD_ID,
		     "unknown daemon RPC explicitly rejected");
	}
	mach_port_deallocate(mach_task_self(), active_service);
	active_service = MACH_PORT_NULL;

	ckeys[0] = "DYLD_INSERT_LIBRARIES";
	ckeys[1] = "MKD_DOCK_TEST_SERVICE";
	cvals[0] = argv[2];
	cvals[1] = name;
	client_env = make_env(ckeys, cvals, 2);

	{
		const char *a1[] = { "--get-compat-booleans" };
		const char *a2[] = { "--set-compat-booleans" };
		const char *a3[3];
		const char *a4[] = { "--get-compat-orientation" };
		const char *a5[3];
		const char *a6[] = { "--register-compat-client" };

		snprintf(delay_str, sizeof(delay_str), "%a",
		         (double)spring_delay);
		a3[0] = "--spring-compat";
		a3[1] = delay_str;
		a3[2] = spring_enabled ? "1" : "0";
		snprintf(wse_str, sizeof(wse_str), "%d", ws_enabled);
		snprintf(wst_str, sizeof(wst_str), "%d", ws_total);
		a5[0] = "--get-compat-workspaces";
		a5[1] = wse_str;
		a5[2] = wst_str;

		run_client(
			argv[0], client_env, a1, 1,
			"real HIServices getters accept independent replies");
		run_client(argv[0], client_env, a2, 1,
		           "real HIServices setters accept independent reply "
		           "and keep constant getters unchanged");
		run_client(argv[0], client_env, a3, 3,
		           "real HIServices spring clients reach isolated "
		           "receiver and preserve settings");
		run_client(argv[0], client_env, a4, 1,
		           "real HIServices orientation getter accepts "
		           "independent reply");
		run_client(argv[0], client_env, a5, 3,
		           "real HIServices workspace getter accepts "
		           "independent reply");
		run_client(argv[0], client_env, a6, 1,
		           "real HIServices producer accepts independent "
		           "registration");
	}

	for (without_clear = 0; without_clear < 2; without_clear++) {
		static const char label_utf8[] =
			"7 \xe2\x80\xa2 K\xc3\xbc\xc3\xa7\xc3\xbck "
			"\xf0\x9f\x90\xa7";
		char *b64;
		int in_pipe[2];
		int cfds[2];
		char *cargs[6];
		id set_ev, rem_ev, nsnull;
		int rc;

		b64 = base64_encode((const unsigned char *)label_utf8,
		                    strlen(label_utf8));
		need(pipe(in_pipe) == 0, "create badge client pipe");
		cargs[0] = argv[0];
		cargs[1] = "--label-base64";
		cargs[2] = b64;
		cargs[3] = "--hold";
		cargs[4] = without_clear ? "--exit-with-badge" : NULL;
		cargs[5] = NULL;
		cfds[0] = in_pipe[0];
		cfds[1] = in_pipe[1];
		active_client = spawn_proc(cargs, client_env, in_pipe[0], -1,
		                           -1, cfds, 2);
		close(in_pipe[0]);
		free(b64);
		need(active_client > 0, "launch native badge client");
		set_ev = read_event(out_pipe[0]);
		need(MSG1(BOOL, mkd_get(set_ev, "event"), "isEqual:", id,
		          STR("set")) &&
		             MSG(int, mkd_get(set_ev, "pid"), "intValue") ==
		                     active_client &&
		             MSG1(BOOL, mkd_get(set_ev, "label"),
		                  "isEqual:", id, STR(label_utf8)),
		     "daemon stores exact label under audited sender");
		if (without_clear) {
			close(in_pipe[1]);
		} else {
			need(write(in_pipe[1], "c", 1) == 1,
			     "signal badge clear");
		}
		rem_ev = read_event(out_pipe[0]);
		nsnull = MSG(id, CLS("NSNull"), "null");
		need(MSG1(BOOL, mkd_get(rem_ev, "event"), "isEqual:", id,
		          STR(without_clear ? "exit" : "clear")) &&
		             MSG1(BOOL, mkd_get(rem_ev, "pid"),
		                  "isEqual:", id, mkd_get(set_ev, "pid")) &&
		             MSG1(BOOL, mkd_get(rem_ev, "pidVersion"),
		                  "isEqual:", id,
		                  mkd_get(set_ev, "pidVersion")) &&
		             mkd_get(rem_ev, "label") == nsnull,
		     "badge removed by native clear or owner exit, retaining "
		     "incarnation identity");
		if (!without_clear)
			close(in_pipe[1]);
		rc = test_wait_pid(active_client);
		active_client = -1;
		need(rc == 0, "native client exits cleanly");
	}
	free_env(client_env);

	kill(active_server, SIGTERM);
	need(test_wait_pid(active_server) == 0, "daemon stops on SIGTERM");
	active_server = -1;
	close(out_pipe[0]);
	close(err_pipe[0]);
	released(active_cb_death, 1);
	destroy_port(&active_reg_cb);
	destroy_port(&active_cb_death);

	dead = MACH_PORT_NULL;
	result = bootstrap_look_up(bootstrap_port, name, &dead);
	if (result == KERN_SUCCESS)
		mach_port_deallocate(mach_task_self(), dead);
	need(result != KERN_SUCCESS, "daemon service removed on stop");

	snprintf(orphan_name, sizeof(orphan_name), "%s.parent-exit", name);
	{
		const char *pargs[3];

		pargs[0] = "--exit-parent";
		pargs[1] = argv[1];
		pargs[2] = orphan_name;
		run_client(argv[0], NULL, pargs, 3,
		           "parent-exit fixture completed");
	}
	deadline = CFAbsoluteTimeGetCurrent() + 5.0;
	do {
		dead = MACH_PORT_NULL;
		result = bootstrap_look_up(bootstrap_port, orphan_name, &dead);
		if (result == KERN_SUCCESS) {
			mach_port_deallocate(mach_task_self(), dead);
			usleep(10000);
		}
	} while (result == KERN_SUCCESS &&
	         CFAbsoluteTimeGetCurrent() < deadline);
	need(result != KERN_SUCCESS,
	     "temporary daemon stops when its test parent exits");
	puts("PASS: independent daemon stores/clears native Unicode badges, "
	     "expires exited owners, rejects unsupported RPC and releases its "
	     "service.");
}

enum {
	POLICY_ACCESSORY = 1L,
	UTF8_ENCODING = 4UL
};

static int
spring_compat(const char *delay_arg, const char *enabled_arg)
{
	static const unsigned char persists[] = { 0, 1 };
	float (*get)(void);
	unsigned char (*enabled)(void);
	int32_t (*set)(float, unsigned char);
	uint32_t (*count)(void);
	float expected;
	int expected_enabled;
	uint32_t before;
	size_t i;

	get = (float (*)(void))dlsym(RTLD_DEFAULT,
	                             "CoreDockGetSpringLoadingTime");
	enabled = (unsigned char (*)(void))dlsym(
		RTLD_DEFAULT, "CoreDockIsSpringLoadingEnabled");
	set = (int32_t (*)(float, unsigned char))dlsym(
		RTLD_DEFAULT, "CoreDockSetSpringLoadingTime");
	count = (uint32_t (*)(void))dlsym(RTLD_DEFAULT,
	                                  "mkd_dock_float_count");
	expected = strtof(delay_arg, NULL);
	expected_enabled = atoi(enabled_arg) != 0;
	if (!getenv("MKD_DOCK_TEST_SERVICE") || !get || !enabled || !set ||
	    !count)
		return 2;
	before = count();
	if (get() != expected || (enabled() != 0) != expected_enabled)
		return 1;
	for (i = 0; i < sizeof(persists); i++)
		if (set(0.125f, persists[i]) || get() != expected)
			return 1;
	if (count() - before != 5)
		return 1;
	printf("PASS: real HIServices spring clients read delay=%g "
	       "enabled=%d; native no-op time setters retain shared "
	       "settings.\n",
	       expected, expected_enabled);
	return 0;
}

static int
set_compat_booleans(void)
{
	static const unsigned char values[] = { 1, 0 };
	int32_t (*minimize)(unsigned char);
	int32_t (*dashboard)(unsigned char);
	unsigned char (*get_minimize)(void);
	unsigned char (*get_dashboard)(void);
	uint32_t (*redirected)(void);
	uint32_t before;
	size_t i;

	minimize = (int32_t (*)(unsigned char))dlsym(
		RTLD_DEFAULT, "CoreDockSetMinimizeInPlace");
	dashboard = (int32_t (*)(unsigned char))dlsym(
		RTLD_DEFAULT, "CoreDockSetDashboardInDock");
	get_minimize = (unsigned char (*)(void))dlsym(
		RTLD_DEFAULT, "CoreDockGetMinimizeInPlace");
	get_dashboard = (unsigned char (*)(void))dlsym(
		RTLD_DEFAULT, "CoreDockGetDashboardInDock");
	redirected = (uint32_t (*)(void))dlsym(RTLD_DEFAULT,
	                                       "mkd_dock_boolean_set_count");
	if (!getenv("MKD_DOCK_TEST_SERVICE") || !minimize || !dashboard ||
	    !get_minimize || !get_dashboard || !redirected)
		return 2;
	before = redirected();
	for (i = 0; i < sizeof(values); i++)
		if (minimize(values[i]) || dashboard(values[i]) ||
		    get_minimize() || get_dashboard())
			return 1;
	if (redirected() - before != 4)
		return 1;
	puts("PASS: real HIServices setters accept independent replies; "
	     "native constant preferences remain false.");
	return 0;
}

static OSStatus
current_psn(ProcessSerialNumber *psn)
{
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	return GetCurrentProcess(psn);
#pragma clang diagnostic pop
}

static int
register_compat_client(void)
{
	kern_return_t (*send_fn)(mach_port_t, uint64_t);
	ProcessSerialNumber psn = { 0, 0 };
	uint64_t serial;
	mach_port_t callback = MACH_PORT_NULL;
	kern_return_t result, received;
	_Alignas(8) unsigned char bytes[1024] = { 0 };
	mach_msg_header_t *header = (mach_msg_header_t *)bytes;
	struct mkd_dock_client_geometry geometry = { 0 };
	int valid;
	_Static_assert(sizeof(serial) == sizeof(psn), "native PSN");

	send_fn = (kern_return_t (*)(mach_port_t, uint64_t))dlsym(
		RTLD_DEFAULT, "mkd_dock_register_probe");
	if (!send_fn || current_psn(&psn))
		return 2;
	memcpy(&serial, &psn, sizeof(serial));
	if (mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
	                       &callback) != KERN_SUCCESS)
		return 2;
	if (mach_port_insert_right(mach_task_self(), callback, callback,
	                           MACH_MSG_TYPE_MAKE_SEND) != KERN_SUCCESS) {
		mach_port_mod_refs(mach_task_self(), callback,
		                   MACH_PORT_RIGHT_RECEIVE, -1);
		return 2;
	}
	result = send_fn(callback, serial);
	received = result ? result :
	                    mach_msg(header, MACH_RCV_MSG | MACH_RCV_TIMEOUT,
	                             0, sizeof(bytes), callback, 3000,
	                             MACH_PORT_NULL);
	valid = received == MACH_MSG_SUCCESS &&
	        mkd_dock_client_geometry_decode(header, sizeof(bytes),
	                                        &geometry) != 0;
	if (received == MACH_MSG_SUCCESS)
		mach_msg_destroy(header);
	mach_port_deallocate(mach_task_self(), callback);
	mach_port_mod_refs(mach_task_self(), callback, MACH_PORT_RIGHT_RECEIVE,
	                   -1);
	if (!valid) {
		fprintf(stderr,
		        "FAIL: native HIServices registration result=%x\n",
		        received);
		return 1;
	}
	printf("PASS: real HIServices client registers with independent "
	       "daemon; native geometry callback %g,%g,%g,%g reason=%d "
	       "orientation=%d.\n",
	       geometry.x, geometry.y, geometry.width, geometry.height,
	       geometry.reason, geometry.orientation);
	return 0;
}

static int
run_badge_client(int argc, char **argv)
{
	int hold = 0, leave = 0, encoded, i;
	id label, app, tile, data;

	for (i = 3; i < argc; ++i) {
		if (!strcmp(argv[i], "--hold"))
			hold = 1;
		else if (!strcmp(argv[i], "--exit-with-badge"))
			leave = 1;
		else
			return 2;
	}
	encoded = !strcmp(argv[1], "--label-base64");
	label = STR(argv[2]);
	if (encoded && label) {
		data = MSG2(id, MSG(id, CLS("NSData"), "alloc"),
		            "initWithBase64EncodedString:options:", id, label,
		            unsigned long, 0UL);
		data = data ? MSG(id, data, "autorelease") : nil;
		label = data ? MSG2(id, MSG(id, CLS("NSString"), "alloc"),
		                    "initWithData:encoding:", id, data,
		                    unsigned long, UTF8_ENCODING) :
		               nil;
		label = label ? MSG(id, label, "autorelease") : nil;
	}
	if (!label)
		return 2;
	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(BOOL, app, "setActivationPolicy:", long, POLICY_ACCESSORY);
	tile = MSG(id, app, "dockTile");
	MSG1(void, tile, "setBadgeLabel:", id, label);
	if (!MSG1(BOOL, MSG(id, tile, "badgeLabel"), "isEqual:", id, label)) {
		if (!leave)
			MSG1(void, tile, "setBadgeLabel:", id, nil);
		return 1;
	}
	puts("PASS: AppKit badge API invoked for this probe only; inspect "
	     "service counters separately.");
	fflush(stdout);
	if (hold)
		(void)getchar();
	if (!leave)
		MSG1(void, tile, "setBadgeLabel:", id, nil);
	if (hold && !leave)
		(void)getchar();
	return 0;
}

int
main(int argc, char **argv)
{
	void *pool;
	int rc = 0;

	if (argc == 2 && !strcmp(argv[1], "--psn-helper")) {
		ProcessSerialNumber psn = { 0, 0 };
		char b;

		if (current_psn(&psn) != noErr)
			return 1;
		test_fd_transfer(STDOUT_FILENO, &psn, sizeof(psn), 1);
		while (read(STDIN_FILENO, &b, 1) > 0)
			;
		return 0;
	}
	pool = objc_autoreleasePoolPush();
	if (argc == 4 && !strcmp(argv[1], "--spring-compat")) {
		rc = spring_compat(argv[2], argv[3]);
		goto out;
	}
	if (argc == 2 && !strcmp(argv[1], "--set-compat-booleans")) {
		rc = set_compat_booleans();
		goto out;
	}
	if (argc == 4 && !strcmp(argv[1], "--get-compat-workspaces")) {
		int32_t (*get)(int32_t *, int32_t *);
		int32_t enabled = -1, count = -1;

		get = (int32_t (*)(int32_t *, int32_t *))dlsym(
			RTLD_DEFAULT, "CoreDockGetWorkspacesCount");
		if (!get) {
			rc = 2;
			goto out;
		}
		if (get(&enabled, &count) || enabled != atoi(argv[2]) ||
		    count != atoi(argv[3])) {
			rc = 1;
			goto out;
		}
		printf("PASS: real HIServices workspace getter reads "
		       "enabled=%d count=%d from independent daemon.\n",
		       enabled, count);
		goto out;
	}
	if (argc == 2 && !strcmp(argv[1], "--get-compat-orientation")) {
		int32_t (*get)(int32_t *, int32_t *);
		struct mkd_dock_geometry native_geom;
		int32_t orientation = -1, pinning = -1;

		get = (int32_t (*)(int32_t *, int32_t *))dlsym(
			RTLD_DEFAULT, "CoreDockGetOrientationAndPinning");
		if (!get || !mkd_dock_geometry_read(&native_geom)) {
			rc = 2;
			goto out;
		}
		if (get(&orientation, &pinning) ||
		    orientation != native_geom.orientation || pinning != 2) {
			rc = 1;
			goto out;
		}
		puts("PASS: real HIServices client reads the published "
		     "orientation and native center pinning.");
		goto out;
	}
	if (argc == 2 && !strcmp(argv[1], "--register-compat-client")) {
		rc = register_compat_client();
		goto out;
	}
	if (argc == 2 && !strcmp(argv[1], "--get-compat-booleans")) {
		unsigned char (*minimize)(void);
		unsigned char (*dashboard)(void);

		minimize = (unsigned char (*)(void))dlsym(
			RTLD_DEFAULT, "CoreDockGetMinimizeInPlace");
		dashboard = (unsigned char (*)(void))dlsym(
			RTLD_DEFAULT, "CoreDockGetDashboardInDock");
		if (!minimize || !dashboard) {
			rc = 2;
			goto out;
		}
		/* Dashboard's wrapper starts with true; a missing or error
		 * reply cannot pass. */
		if (minimize() || dashboard()) {
			rc = 1;
			goto out;
		}
		puts("PASS: native HIServices clients read both constant "
		     "boolean getters.");
		goto out;
	}
	if (argc >= 3 && (!strcmp(argv[1], "--label-base64") ||
	                  !strcmp(argv[1], "--label"))) {
		rc = run_badge_client(argc, argv);
		goto out;
	}
	if (argc == 4 && !strcmp(argv[1], "--exit-parent")) {
		int ready[2], devnull;
		int cfds[3];
		char pid_str[32];
		const char *ek[1], *ev[1];
		char **env;
		char *args[3];
		char *line;
		pid_t orphan;

		need(pipe(ready) == 0, "parent-exit daemon ready");
		devnull = open("/dev/null", O_WRONLY);
		need(devnull >= 0, "parent-exit daemon ready");
		snprintf(pid_str, sizeof(pid_str), "%d", getpid());
		ek[0] = "MKD_DOCK_PARENT_PID";
		ev[0] = pid_str;
		env = make_env(ek, ev, 1);
		args[0] = argv[2];
		args[1] = argv[3];
		args[2] = NULL;
		cfds[0] = ready[0];
		cfds[1] = ready[1];
		cfds[2] = devnull;
		orphan = spawn_proc(args, env, -1, devnull, ready[1], cfds, 3);
		free_env(env);
		close(devnull);
		close(ready[1]);
		need(orphan > 0, "parent-exit daemon ready");
		line = read_line(ready[0]);
		close(ready[0]);
		need(strstr(line, "listening on") != NULL,
		     "parent-exit daemon ready");
		free(line);
		goto out;
	}
	if (argc != 3) {
		rc = 2;
		goto out;
	}
	run_daemon_suite(argv);
out:
	objc_autoreleasePoolPop(pool);
	return rc;
}
