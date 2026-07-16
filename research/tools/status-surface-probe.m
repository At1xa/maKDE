#import <AppKit/AppKit.h>
#import <IOSurface/IOSurface.h>
#import <QuartzCore/QuartzCore.h>
#include <bsm/libbsm.h>
#include <sandbox.h>
#include <servers/bootstrap.h>
#include <signal.h>
#include <unistd.h>

#pragma clang diagnostic ignored "-Wdeprecated-declarations"

enum { SURFACE_MESSAGE = 0x4d345301, FINISH_MESSAGE, ACK_MESSAGE };

#pragma pack(push, 4)
struct Transfer {
	mach_msg_header_t header;
	mach_msg_body_t body;
	mach_msg_port_descriptor_t surface;
	uint32_t value;
};
#pragma pack(pop)

static void
require(BOOL value, NSString *message)
{
	if (!value)
		@throw [NSException exceptionWithName:@"StatusSurface"
		    reason:message userInfo:nil];
}

static void
check(kern_return_t result, NSString *operation)
{
	require(result == KERN_SUCCESS, [NSString stringWithFormat:@"%@: %s (%x)",
	    operation, mach_error_string(result), result]);
}

static void
exchange(mach_port_t host, mach_port_t reply, IOSurfaceRef surface,
    uint32_t value)
{
	struct Transfer message = {0};
	union {
		mach_msg_header_t header;
		unsigned char bytes[256];
	} response = {0};
	mach_port_t port = MACH_PORT_NULL;
	kern_return_t result;

	message.header.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,
	    MACH_MSG_TYPE_MAKE_SEND_ONCE);
	message.header.msgh_remote_port = host;
	message.header.msgh_local_port = reply;
	message.header.msgh_size = sizeof(message);
	message.header.msgh_id = surface ? SURFACE_MESSAGE : FINISH_MESSAGE;
	message.value = value;
	if (surface) {
		port = IOSurfaceCreateMachPort(surface);
		require(MACH_PORT_VALID(port), @"create surface send right");
		message.header.msgh_bits |= MACH_MSGH_BITS_COMPLEX;
		message.body.msgh_descriptor_count = 1;
		message.surface.name = port;
		message.surface.type = MACH_MSG_PORT_DESCRIPTOR;
		message.surface.disposition = MACH_MSG_TYPE_COPY_SEND;
	}
	result = mach_msg(&message.header, MACH_SEND_MSG | MACH_SEND_TIMEOUT,
	    sizeof(message), 0, MACH_PORT_NULL, 3000, MACH_PORT_NULL);
	if (MACH_PORT_VALID(port))
		mach_port_deallocate(mach_task_self(), port);
	check(result, @"send surface or finish");
	check(mach_msg(&response.header, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0,
	    sizeof(response), reply, 3000, MACH_PORT_NULL), @"receive acknowledgement");
	require(response.header.msgh_id == ACK_MESSAGE &&
	    response.header.msgh_size == sizeof(mach_msg_header_t) &&
	    !(response.header.msgh_bits & MACH_MSGH_BITS_COMPLEX), @"acknowledgement ABI");
	mach_msg_destroy(&response.header);
}

static int
sender(const char *name, BOOL sandboxed)
{
	mach_port_t host = MACH_PORT_NULL, reply = MACH_PORT_NULL;
	IOSurfaceRef surface = NULL;
	unsigned char pixels[64], previous[64] = {0};
	unsigned round, count = 0;
	uint32_t value;
	char *error = NULL;
	kern_return_t result;

	if (sandboxed) {
		require(sandbox_init("(version 1)(allow default)(deny mach-lookup)",
		    0, &error) == 0, error ? @(error) : @"install lookup-denying sandbox");
		result = bootstrap_look_up(bootstrap_port, name, &host);
		printf("{\"profile\":\"allow default; deny mach-lookup\","
		    "\"lookupResult\":%d,\"reachable\":%s}\n", result,
		    result == KERN_SUCCESS ? "true" : "false");
		if (MACH_PORT_VALID(host))
			mach_port_deallocate(mach_task_self(), host);
		return result == KERN_SUCCESS ? 1 : 0;
	}
	@try {
		check(bootstrap_look_up(bootstrap_port, name, &host), @"find receiver");
		check(mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
		    &reply), @"allocate reply port");
		for (round = 0; round < 3; round++) {
			value = round < 2 ? 0x11 : 0x22;
			memset(pixels, value, sizeof(pixels));
			if (!memcmp(pixels, previous, sizeof(pixels)))
				continue;
			surface = IOSurfaceCreate((__bridge CFDictionaryRef)@{
			    (id)kIOSurfaceWidth: @4, (id)kIOSurfaceHeight: @4,
			    (id)kIOSurfaceBytesPerElement: @4,
			    (id)kIOSurfaceBytesPerRow: @16,
			    (id)kIOSurfaceAllocSize: @64,
			    (id)kIOSurfacePixelFormat: @(0x42475241)});
			require(surface != NULL, @"allocate IOSurface");
			check(IOSurfaceLock(surface, 0, NULL), @"lock sender surface");
			memcpy(IOSurfaceGetBaseAddress(surface), pixels, sizeof(pixels));
			check(IOSurfaceUnlock(surface, 0, NULL), @"unlock sender surface");
			exchange(host, reply, surface, value);
			CFRelease(surface);
			surface = NULL;
			memcpy(previous, pixels, sizeof(pixels));
			count++;
		}
		exchange(host, reply, NULL, count);
	} @finally {
		if (surface)
			CFRelease(surface);
		if (MACH_PORT_VALID(reply))
			mach_port_destroy(mach_task_self(), reply);
		if (MACH_PORT_VALID(host))
			mach_port_deallocate(mach_task_self(), host);
	}
	return 0;
}

static void
reap(NSTask *task)
{
	NSDate *deadline;

	deadline = [NSDate dateWithTimeIntervalSinceNow:5];
	while (task.running && deadline.timeIntervalSinceNow > 0)
		[NSRunLoop.mainRunLoop runUntilDate:
		    [NSDate dateWithTimeIntervalSinceNow:0.02]];
	require(!task.running && task.terminationStatus == 0,
	    @"child failed or exceeded exit deadline");
}

static int
receiver(NSString *executable, NSString *output)
{
	mach_port_t port = MACH_PORT_NULL;
	NSWindow *window = nil;
	NSTask *task = nil;
	IOSurfaceRef surface = NULL;
	NSString *name;
	CALayer *layer;
	NSPipe *sandboxOutput;
	NSMutableDictionary *report;
	NSData *data;
	NSError *error = nil;
	unsigned count = 0;
	BOOL registered = NO, finished = NO;
	int status = 1;
	kern_return_t result;

	report = [NSMutableDictionary new];
	name = [NSString stringWithFormat:@"org.mak4.status-surface.%d", getpid()];
	@try {
		check(mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
		    &port), @"allocate receiver port");
		check(mach_port_insert_right(mach_task_self(), port, port,
		    MACH_MSG_TYPE_MAKE_SEND), @"make receiver send right");
		check(bootstrap_register(bootstrap_port, (char *)name.UTF8String, port),
		    @"register own receiver service");
		registered = YES;
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
		[NSApp finishLaunching];
		require(NSScreen.mainScreen != nil, @"no graphical screen available");
		window = [[NSWindow alloc] initWithContentRect:NSMakeRect(160, 160, 96, 96)
		    styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
		window.releasedWhenClosed = NO;
		window.title = @"mak4 IOSurface probe";
		window.contentView.wantsLayer = YES;
		layer = [CALayer layer];
		layer.frame = window.contentView.bounds;
		[window.contentView.layer addSublayer:layer];
		[window orderFrontRegardless];
		task = [NSTask new];
		task.executableURL = [NSURL fileURLWithPath:executable];
		task.arguments = @[@"--sender", name];
		require([task launchAndReturnError:&error], error.localizedDescription);
		while (!finished) {
			union {
				mach_msg_header_t header;
				unsigned char bytes[512 + MAX_TRAILER_SIZE];
			} message = {0};
			struct Transfer *transfer;
			mach_msg_audit_trailer_t *audit;
			mach_msg_header_t ack = {0};
			unsigned char expected[64];

			check(mach_msg(&message.header, MACH_RCV_MSG | MACH_RCV_TIMEOUT |
			    MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0) |
			    MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT), 0,
			    sizeof(message), port, 5000, MACH_PORT_NULL), @"receive sender message");
			@try {
				transfer = (struct Transfer *)&message;
				require(message.header.msgh_size == sizeof(*transfer), @"transfer size");
				audit = (mach_msg_audit_trailer_t *)(message.bytes +
				    round_msg(message.header.msgh_size));
				require(audit->msgh_trailer_type == MACH_MSG_TRAILER_FORMAT_0 &&
				    audit->msgh_trailer_size >= sizeof(*audit) &&
				    audit_token_to_pid(audit->msgh_audit) == task.processIdentifier,
				    @"message must come from own sender");
				if (message.header.msgh_id == SURFACE_MESSAGE) {
					require(count < 2 && (message.header.msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
					    transfer->body.msgh_descriptor_count == 1 &&
					    transfer->surface.type == MACH_MSG_PORT_DESCRIPTOR &&
					    transfer->surface.disposition == MACH_MSG_TYPE_PORT_SEND,
					    @"surface descriptor ABI");
					require(transfer->value == (count ? 0x22 : 0x11), @"changed pixels sequence");
					surface = IOSurfaceLookupFromMachPort(transfer->surface.name);
					require(surface && IOSurfaceGetWidth(surface) == 4 &&
					    IOSurfaceGetHeight(surface) == 4 &&
					    IOSurfaceGetBytesPerRow(surface) == 16, @"received surface dimensions");
					check(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL), @"lock receiver surface");
					memset(expected, transfer->value, sizeof(expected));
					require(!memcmp(expected, IOSurfaceGetBaseAddress(surface), sizeof(expected)),
					    @"received pixels differ");
					check(IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL), @"unlock receiver surface");
					[CATransaction begin];
					[CATransaction setDisableActions:YES];
					layer.contents = (__bridge id)surface;
					[CATransaction commit];
					[CATransaction flush];
					[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.15]];
					require(layer.contents == (__bridge id)surface && window.visible,
					    @"receiver layer must hold transferred surface in visible window");
					CFRelease(surface);
					surface = NULL;
					count++;
				} else {
					require(message.header.msgh_id == FINISH_MESSAGE &&
					    !(message.header.msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
					    transfer->value == 2 && count == 2, @"unchanged frame must send nothing");
					finished = YES;
				}
				require(MACH_MSGH_BITS_REMOTE(message.header.msgh_bits) == MACH_MSG_TYPE_PORT_SEND_ONCE,
				    @"sender reply right");
				ack.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_MOVE_SEND_ONCE, 0);
				ack.msgh_remote_port = message.header.msgh_remote_port;
				ack.msgh_size = sizeof(ack);
				ack.msgh_id = ACK_MESSAGE;
				check(mach_msg(&ack, MACH_SEND_MSG | MACH_SEND_TIMEOUT,
				    sizeof(ack), 0, MACH_PORT_NULL, 3000, MACH_PORT_NULL), @"acknowledge frame");
				message.header.msgh_remote_port = MACH_PORT_NULL;
			} @finally {
				mach_msg_destroy(&message.header);
			}
		}
		reap(task);
		report[@"publishedFrames"] = @(count);
		report[@"renderCandidates"] = @3;
		report[@"unchangedFramesSuppressed"] = @1;
		report[@"receiverLayerContents"] = @"IOSurface";
		sandboxOutput = [NSPipe pipe];
		task = [NSTask new];
		task.executableURL = [NSURL fileURLWithPath:executable];
		task.arguments = @[@"--sandbox-sender", name];
		task.standardOutput = sandboxOutput;
		require([task launchAndReturnError:&error], error.localizedDescription);
		reap(task);
		data = [sandboxOutput.fileHandleForReading readDataToEndOfFile];
		report[@"sandbox"] = [NSJSONSerialization JSONObjectWithData:data options:0 error:&error];
		require(report[@"sandbox"] != nil, @"sandbox reachability report missing");
		status = 0;
	} @catch (NSException *exception) {
		report[@"error"] = exception.reason ?: exception.name;
		fprintf(stderr, "%s\n", exception.reason.UTF8String);
	} @finally {
		if (task.running) {
			kill(task.processIdentifier, SIGKILL);
			[task waitUntilExit];
		}
		if (surface)
			CFRelease(surface);
		[window close];
		if (MACH_PORT_VALID(port)) {
			result = mach_port_destroy(mach_task_self(), port);
			if (result != KERN_SUCCESS) {
				fprintf(stderr, "destroy receiver: %s\n", mach_error_string(result));
				status = 1;
			}
		}
		if (registered) {
			NSDate *deadline;
			mach_port_t found;

			deadline = [NSDate dateWithTimeIntervalSinceNow:2];
			do {
				found = MACH_PORT_NULL;
				result = bootstrap_look_up(bootstrap_port, name.UTF8String, &found);
				if (MACH_PORT_VALID(found))
					mach_port_deallocate(mach_task_self(), found);
				if (result == BOOTSTRAP_UNKNOWN_SERVICE)
					break;
				[NSRunLoop.mainRunLoop runUntilDate:
				    [NSDate dateWithTimeIntervalSinceNow:0.02]];
			} while (deadline.timeIntervalSinceNow > 0);
			report[@"cleanupLookupResult"] = @(result);
			report[@"receiverServiceRemoved"] = @(result == BOOTSTRAP_UNKNOWN_SERVICE);
			if (result != BOOTSTRAP_UNKNOWN_SERVICE) {
				fprintf(stderr, "receiver service remains after port destruction: %s (%d)\n",
				    bootstrap_strerror(result), result);
				status = 1;
			}
		}
	}
	report[@"passed"] = @(status == 0);
	data = [NSJSONSerialization dataWithJSONObject:report
	    options:NSJSONWritingPrettyPrinted | NSJSONWritingSortedKeys error:&error];
	if (!data || ![data writeToFile:output options:NSDataWritingAtomic error:&error]) {
		fprintf(stderr, "cannot write report: %s\n", error.localizedDescription.UTF8String);
		status = 1;
	}
	return status;
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		@try {
			if (argc == 3 && !strcmp(argv[1], "--sender"))
				return sender(argv[2], NO);
			if (argc == 3 && !strcmp(argv[1], "--sandbox-sender"))
				return sender(argv[2], YES);
			if (argc == 2)
				return receiver([@(argv[0]) stringByStandardizingPath], @(argv[1]));
			fputs("usage: status-surface-probe OUTPUT.json\n", stderr);
			return 2;
		} @catch (NSException *exception) {
			fprintf(stderr, "%s\n", exception.reason.UTF8String);
			return 1;
		}
	}
}
