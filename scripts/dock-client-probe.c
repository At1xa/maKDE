/* Real AppKit client for the Dock service contract; changes only its own badge
 * and clears it before exit. */
#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <mach/ndr.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/dock/native-state.h"
#include "../src/dock/protocol.h"
#include "../src/objc.h"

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
	                                  "mak4_dock_float_count");
	expected = strtof(delay_arg, NULL);
	expected_enabled = atoi(enabled_arg) != 0;
	if (!getenv("MAK4_DOCK_TEST_SERVICE") || !get || !enabled || !set ||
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
	                                       "mak4_dock_boolean_set_count");
	if (!getenv("MAK4_DOCK_TEST_SERVICE") || !minimize || !dashboard ||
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
	struct mak4_dock_client_geometry geometry = { 0 };
	int valid;
	_Static_assert(sizeof(serial) == sizeof(psn), "native PSN");

	send_fn = (kern_return_t (*)(mach_port_t, uint64_t))dlsym(
		RTLD_DEFAULT, "mak4_dock_register_probe");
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
	        mak4_dock_client_geometry_decode(header, sizeof(bytes),
	                                         &geometry) != 0;
	if (received == MACH_MSG_SUCCESS)
		mach_msg_destroy(header);
	mach_port_deallocate(mach_task_self(), callback);
	mach_port_mod_refs(mach_task_self(), callback, MACH_PORT_RIGHT_RECEIVE,
	                   -1);
	if (!valid) {
		fprintf(stderr,
		        "FAIL: native HIServices registration "
		        "result=%x\n",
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

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	int hold = 0, leave = 0, encoded, i, rc = 0;
	id label, app, tile, data;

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
		struct mak4_dock_geometry native_geom;
		int32_t orientation = -1, pinning = -1;

		get = (int32_t (*)(int32_t *, int32_t *))dlsym(
			RTLD_DEFAULT, "CoreDockGetOrientationAndPinning");
		if (!get || !mak4_dock_geometry_read(&native_geom)) {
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
	for (i = 3; i < argc; ++i) {
		if (!strcmp(argv[i], "--hold")) {
			hold = 1;
		} else if (!strcmp(argv[i], "--exit-with-badge")) {
			leave = 1;
		} else {
			rc = 2;
			goto out;
		}
	}
	encoded = argc >= 3 && !strcmp(argv[1], "--label-base64");
	if (argc != 1 &&
	    (argc < 3 || (!encoded && strcmp(argv[1], "--label")))) {
		fputs("usage: dock-client-probe [--label TEXT]\n", stderr);
		rc = 2;
		goto out;
	}
	label = argc >= 3 ? STR(argv[2]) : STR("mak4-contract-probe");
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
	if (!label) {
		rc = 2;
		goto out;
	}
	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(BOOL, app, "setActivationPolicy:", long, POLICY_ACCESSORY);
	tile = MSG(id, app, "dockTile");
	MSG1(void, tile, "setBadgeLabel:", id, label);
	if (!MSG1(BOOL, MSG(id, tile, "badgeLabel"), "isEqual:", id, label)) {
		if (!leave)
			MSG1(void, tile, "setBadgeLabel:", id, nil);
		rc = 1;
		goto out;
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
out:
	objc_autoreleasePoolPop(pool);
	return rc;
}
