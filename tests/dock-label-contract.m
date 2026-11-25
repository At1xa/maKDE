/* Exercise real AppKit wire messages against our isolated Mach receiver. */
#import <Foundation/Foundation.h>
#include <bsm/libbsm.h>
#include <mach/mach.h>
#include <mach/ndr.h>
#include <servers/bootstrap.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "../src/dock/label-protocol.h"

static void
need(int ok, const char *message)
{
	if (!ok)
		@throw [NSException exceptionWithName:@"DockLabelContract"
		    reason:@(message) userInfo:nil];
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		NSString *expected, *name;
		mach_port_t port = MACH_PORT_NULL;
		NSTask *client = nil;
		NSMutableDictionary *environment;
		unsigned received = 0;
		BOOL setSeen = NO, clearSeen = NO;

		@try {
			if (argc != 3 && argc != 4) {
				fputs("usage: dock-label-contract PROBE "
				    "REDIRECT_DYLIB [LABEL]\n", stderr);
				return 2;
			}
			expected = argc == 4 ?
			    [NSString stringWithUTF8String:argv[3]] :
			    @"mak4-contract-probe";
			need(mach_port_allocate(mach_task_self(),
			    MACH_PORT_RIGHT_RECEIVE, &port) == KERN_SUCCESS,
			    "allocate test receiver");
			need(mach_port_insert_right(mach_task_self(), port,
			    port, MACH_MSG_TYPE_MAKE_SEND) == KERN_SUCCESS,
			    "create test send right");
			name = [NSString stringWithFormat:
			    @"org.mak4.dock-contract.%d", getpid()];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
			need(bootstrap_register(bootstrap_port,
			    (char *)name.UTF8String, port) == KERN_SUCCESS,
			    "register isolated service");
#pragma clang diagnostic pop
			client = [NSTask new];
			client.executableURL = [NSURL fileURLWithPath:@(argv[1])];
			/*
			 * ASCII transport avoids NSTask's filesystem encoding
			 * normalizing arguments.
			 */
			client.arguments = @[@"--label-base64",
			    [[expected dataUsingEncoding:NSUTF8StringEncoding]
			    base64EncodedStringWithOptions:0]];
			environment = [NSProcessInfo.processInfo.environment
			    mutableCopy];
			environment[@"DYLD_INSERT_LIBRARIES"] = @(argv[2]);
			environment[@"MAK4_DOCK_TEST_SERVICE"] = name;
			client.environment = environment;

			@try {
				need([client launchAndReturnError:nil],
				    "launch own AppKit probe");
				while (received < 2) {
					_Alignas(8) unsigned char bytes[4096] = {0};
					mach_msg_header_t *header =
					    (mach_msg_header_t *)bytes;
					mach_msg_option_t options =
					    MACH_RCV_MSG | MACH_RCV_TIMEOUT |
					    MACH_RCV_TRAILER_TYPE(
					    MACH_MSG_TRAILER_FORMAT_0) |
					    MACH_RCV_TRAILER_ELEMENTS(
					    MACH_RCV_TRAILER_AUDIT);

					need(mach_msg(header, options, 0,
					    sizeof(bytes), port, 10000,
					    MACH_PORT_NULL) ==
					    MACH_MSG_SUCCESS,
					    "receive real AppKit label request");
					@try {
						struct mak4_label_request *req =
						    (struct mak4_label_request *)
						    bytes;
						mach_msg_audit_trailer_t *tr;
						CFStringRef decoded = NULL;
						const char *failure;
						NSString *label;

						need(header->msgh_size ==
						    sizeof(*req),
						    "label message size");
						tr = (mach_msg_audit_trailer_t *)
						    (bytes +
						    round_msg(header->msgh_size));
						need(tr->msgh_trailer_size >=
						    sizeof(*tr) &&
						    audit_token_to_pid(
						    tr->msgh_audit) ==
						    client.processIdentifier,
						    "kernel audit sender is "
						    "our probe");
						failure =
						    mak4_dock_label_decode(req,
						    &decoded);
						need(!failure,
						    failure ? failure : "");
						label = CFBridgingRelease(
						    decoded);
						if (received == 0) {
							need([label
							    isEqual:expected],
							    "native label text "
							    "decoded exactly");
							setSeen = YES;
						} else {
							need(!label,
							    "native label "
							    "clear decoded");
							clearSeen = YES;
						}
						printf("label id=%d sender=%d "
						    "slot=%u state=%s\n",
						    header->msgh_id,
						    client.processIdentifier,
						    req->flags,
						    label ? label.UTF8String :
						    "cleared");
						if (received == 0) {
							struct mak4_label_request
							    invalid = *req;
							CFStringRef ignored =
							    NULL;
							unsigned char
							    truncated[16] = {
							    0x61, 0x6c,
							    0x65, 0x61
							};
							uint64_t length =
							    UINT64_MAX;

							invalid.length =
							    UINT32_MAX;
							need(
							    mak4_dock_label_decode(
							    &invalid,
							    &ignored) != NULL,
							    "oversized native "
							    "payload is "
							    "rejected before "
							    "dereference");
							invalid = *req;
							invalid.flags = 999;
							need(
							    mak4_dock_label_decode(
							    &invalid,
							    &ignored) != NULL,
							    "unsupported badge "
							    "slots are "
							    "rejected");
							memcpy(truncated + 8,
							    &length, 8);
							invalid = *req;
							invalid.data.address =
							    truncated;
							invalid.length =
							    invalid.data.size =
							    sizeof(truncated);
							need(
							    mak4_dock_label_decode(
							    &invalid,
							    &ignored) != NULL,
							    "overflowing "
							    "character count "
							    "is rejected");
						}
						++received;
					} @finally {
						mach_msg_destroy(header);
					}
				}
				[client waitUntilExit];
				need(client.terminationStatus == 0 &&
				    setSeen && clearSeen,
				    "probe set and clear received");
				puts("PASS: independent receiver decoded real "
				    "AppKit badge set/clear and authenticated "
				    "both requests; no native endpoint was "
				    "replaced.");
			} @finally {
				if (client.running)
					[client terminate];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
				if (name) {
					kern_return_t unreg =
					    bootstrap_register(bootstrap_port,
					    (char *)name.UTF8String,
					    MACH_PORT_NULL);
					(void)unreg;
				}
				if (port != MACH_PORT_NULL)
					mach_port_destroy(mach_task_self(),
					    port);
#pragma clang diagnostic pop
			}
			return 0;
		} @catch (NSException *error) {
			fprintf(stderr, "FAIL: %s\n", error.reason.UTF8String);
			return 1;
		}
	}
}
