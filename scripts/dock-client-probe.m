/*
 * A real AppKit client for the Dock service contract. It changes only its own
 * badge and clears it before exit; local property state is not a render check.
 */
#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/dock/native-geometry.h"
#include "../src/dock/registration-protocol.h"

int
main(int argc, char **argv)
{
	@autoreleasepool {
		int hold = 0, leave = 0, encoded, i;
		NSString *label;
		NSDockTile *tile;

		if (argc == 4 && !strcmp(argv[1], "--spring-compat")) {
			static const unsigned char persists[] = {0, 1};
			float (*get)(void);
			unsigned char (*enabled)(void);
			int32_t (*set)(float, unsigned char);
			uint32_t (*count)(void);
			float expected;
			int expectedEnabled;
			uint32_t before;
			size_t ip;

			if (!getenv("MAK4_DOCK_TEST_SERVICE"))
				return 2;
			get = (float (*)(void))dlsym(RTLD_DEFAULT,
			    "CoreDockGetSpringLoadingTime");
			enabled = (unsigned char (*)(void))dlsym(RTLD_DEFAULT,
			    "CoreDockIsSpringLoadingEnabled");
			set = (int32_t (*)(float, unsigned char))dlsym(
			    RTLD_DEFAULT, "CoreDockSetSpringLoadingTime");
			count = (uint32_t (*)(void))dlsym(RTLD_DEFAULT,
			    "mak4_dock_float_count");
			if (!get || !enabled || !set || !count)
				return 2;
			expected = strtof(argv[2], NULL);
			expectedEnabled = atoi(argv[3]) != 0;
			before = count();
			if (get() != expected ||
			    (enabled() != 0) != expectedEnabled)
				return 1;
			for (ip = 0; ip < sizeof(persists) / sizeof(persists[0]);
			    ip++)
				if (set(0.125f, persists[ip]) ||
				    get() != expected)
					return 1;
			if (count() - before != 5)
				return 1;
			printf("PASS: real HIServices spring clients read "
			    "delay=%g enabled=%d; native no-op time setters "
			    "retain shared settings.\n", expected,
			    expectedEnabled);
			return 0;
		}
		if (argc == 2 && !strcmp(argv[1], "--set-compat-booleans")) {
			static const unsigned char values[] = {1, 0};
			int32_t (*minimize)(unsigned char);
			int32_t (*dashboard)(unsigned char);
			unsigned char (*getMinimize)(void);
			unsigned char (*getDashboard)(void);
			uint32_t (*redirected)(void);
			uint32_t before;
			size_t iv;

			if (!getenv("MAK4_DOCK_TEST_SERVICE"))
				return 2;
			minimize = (int32_t (*)(unsigned char))dlsym(
			    RTLD_DEFAULT, "CoreDockSetMinimizeInPlace");
			dashboard = (int32_t (*)(unsigned char))dlsym(
			    RTLD_DEFAULT, "CoreDockSetDashboardInDock");
			getMinimize = (unsigned char (*)(void))dlsym(
			    RTLD_DEFAULT, "CoreDockGetMinimizeInPlace");
			getDashboard = (unsigned char (*)(void))dlsym(
			    RTLD_DEFAULT, "CoreDockGetDashboardInDock");
			redirected = (uint32_t (*)(void))dlsym(RTLD_DEFAULT,
			    "mak4_dock_boolean_set_count");
			if (!minimize || !dashboard || !getMinimize ||
			    !getDashboard || !redirected)
				return 2;
			before = redirected();
			for (iv = 0; iv < sizeof(values) / sizeof(values[0]);
			    iv++) {
				if (minimize(values[iv]) ||
				    dashboard(values[iv]) || getMinimize() ||
				    getDashboard())
					return 1;
			}
			if (redirected() - before != 4)
				return 1;
			puts("PASS: real HIServices setters accept independent "
			    "replies; native constant preferences remain "
			    "false.");
			return 0;
		}
		if (argc == 4 && !strcmp(argv[1], "--get-compat-workspaces")) {
			int32_t (*get)(int32_t *, int32_t *) =
			    (int32_t (*)(int32_t *, int32_t *))dlsym(
			    RTLD_DEFAULT, "CoreDockGetWorkspacesCount");
			int32_t enabled = -1, count = -1;

			if (!get)
				return 2;
			if (get(&enabled, &count) ||
			    enabled != atoi(argv[2]) || count != atoi(argv[3]))
				return 1;
			printf("PASS: real HIServices workspace getter reads "
			    "enabled=%d count=%d from independent daemon.\n",
			    enabled, count);
			return 0;
		}
		if (argc == 2 && !strcmp(argv[1], "--get-compat-orientation")) {
			int32_t (*get)(int32_t *, int32_t *) =
			    (int32_t (*)(int32_t *, int32_t *))dlsym(
			    RTLD_DEFAULT, "CoreDockGetOrientationAndPinning");
			struct mak4_dock_client_geometry geometry = {0};
			struct mak4_dock_geometry nativeGeom;
			int32_t orientation = -1, pinning = -1;

			if (!get || !mak4_dock_geometry_read(&nativeGeom))
				return 2;
			geometry.ndr = NDR_record;
			geometry.x = nativeGeom.frame.origin.x;
			geometry.y = nativeGeom.frame.origin.y;
			geometry.width = nativeGeom.frame.size.width;
			geometry.height = nativeGeom.frame.size.height;
			geometry.reason = nativeGeom.reason;
			geometry.orientation = nativeGeom.orientation;
			if (get(&orientation, &pinning) ||
			    orientation != geometry.orientation ||
			    pinning != 2)
				return 1;
			puts("PASS: real HIServices client reads the published "
			    "orientation and native center pinning.");
			return 0;
		}
		if (argc == 2 && !strcmp(argv[1], "--register-compat-client")) {
			kern_return_t (*send)(mach_port_t, uint64_t) =
			    (kern_return_t (*)(mach_port_t, uint64_t))dlsym(
			    RTLD_DEFAULT, "mak4_dock_register_probe");
			ProcessSerialNumber psn = {0};
			uint64_t serial;
			mach_port_t callback = MACH_PORT_NULL;
			kern_return_t result, received;
			_Alignas(8) unsigned char bytes[1024] = {0};
			mach_msg_header_t *header = (mach_msg_header_t *)bytes;
			struct mak4_dock_client_geometry geometry = {0};
			int valid;

			if (!send)
				return 2;
			if (GetCurrentProcess(&psn))
				return 2;
			_Static_assert(sizeof(serial) == sizeof(psn),
			    "native PSN");
			memcpy(&serial, &psn, sizeof(serial));
			if (mach_port_allocate(mach_task_self(),
			    MACH_PORT_RIGHT_RECEIVE, &callback) !=
			    KERN_SUCCESS)
				return 2;
			if (mach_port_insert_right(mach_task_self(), callback,
			    callback, MACH_MSG_TYPE_MAKE_SEND) !=
			    KERN_SUCCESS) {
				mach_port_destroy(mach_task_self(), callback);
				return 2;
			}
			result = send(callback, serial);
			received = result ? result : mach_msg(header,
			    MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, sizeof(bytes),
			    callback, 3000, MACH_PORT_NULL);
			valid = received == MACH_MSG_SUCCESS &&
			    mak4_dock_client_geometry_decode(header,
			    sizeof(bytes), &geometry) != 0;
			if (received == MACH_MSG_SUCCESS)
				mach_msg_destroy(header);
			mach_port_destroy(mach_task_self(), callback);
			if (!valid) {
				fprintf(stderr, "FAIL: native HIServices "
				    "registration result=%x\n", received);
				return 1;
			}
			printf("PASS: real HIServices client registers with "
			    "independent daemon; native geometry callback "
			    "%g,%g,%g,%g reason=%d orientation=%d.\n",
			    geometry.x, geometry.y, geometry.width,
			    geometry.height, geometry.reason,
			    geometry.orientation);
			return 0;
		}
		if (argc == 2 && !strcmp(argv[1], "--get-compat-booleans")) {
			unsigned char (*minimize)(void) =
			    (unsigned char (*)(void))dlsym(RTLD_DEFAULT,
			    "CoreDockGetMinimizeInPlace");
			unsigned char (*dashboard)(void) =
			    (unsigned char (*)(void))dlsym(RTLD_DEFAULT,
			    "CoreDockGetDashboardInDock");

			if (!minimize || !dashboard)
				return 2;
			/*
			 * Dashboard's wrapper starts with true; a missing or
			 * error reply cannot pass.
			 */
			if (minimize() || dashboard())
				return 1;
			puts("PASS: native HIServices clients read both "
			    "constant boolean getters.");
			return 0;
		}
		for (i = 3; i < argc; ++i) {
			if (!strcmp(argv[i], "--hold"))
				hold = 1;
			else if (!strcmp(argv[i], "--exit-with-badge"))
				leave = 1;
			else
				return 2;
		}
		encoded = argc >= 3 && !strcmp(argv[1], "--label-base64");
		if (argc != 1 && (argc < 3 ||
		    (!encoded && strcmp(argv[1], "--label")))) {
			fputs("usage: dock-client-probe [--label TEXT]\n",
			    stderr);
			return 2;
		}
		label = argc >= 3 ?
		    [NSString stringWithUTF8String:argv[2]] :
		    @"mak4-contract-probe";
		if (encoded)
			label = [[NSString alloc] initWithData:
			    [[NSData alloc] initWithBase64EncodedString:label
			    options:0] encoding:NSUTF8StringEncoding];
		if (!label)
			return 2;
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:
		    NSApplicationActivationPolicyAccessory];
		tile = NSApp.dockTile;
		@try {
			tile.badgeLabel = label;
			if (![tile.badgeLabel isEqual:label])
				return 1;
			puts("PASS: AppKit badge API invoked for this probe "
			    "only; inspect service counters separately.");
			fflush(stdout);
			if (hold)
				(void)getchar();
		} @finally {
			if (!leave)
				tile.badgeLabel = nil;
		}
		if (hold && !leave)
			(void)getchar();
		return 0;
	}
}
