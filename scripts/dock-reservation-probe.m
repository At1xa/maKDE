/*
 * Read the session's existing Dock reservation. No setter, injection or GUI
 * windows. ABI evidence: research/dock-reservation.json and matching SkyLight
 * exports.
 */
#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const unsigned char expectedUUID[] = {
	0x99, 0x5b, 0xcb, 0xdd, 0x56, 0x56, 0x3d, 0x16,
	0xbf, 0xa1, 0x0a, 0xb3, 0x57, 0xc2, 0xa1, 0x3e
};

static int
fail(const char *message)
{
	fprintf(stderr, "ERROR: %s\n", message);
	return 1;
}

static int
matchingImage(void *symbol)
{
	Dl_info info = {0};
	const struct mach_header_64 *header;
	const unsigned char *at, *end;
	uint32_t i;

	if (!dladdr(symbol, &info) || !info.dli_fbase)
		return 0;
	header = (const struct mach_header_64 *)info.dli_fbase;
	if (header->magic != MH_MAGIC_64)
		return 0;
	at = (const unsigned char *)(header + 1);
	end = at + header->sizeofcmds;
	for (i = 0; i < header->ncmds; ++i) {
		const struct load_command *command;

		if ((size_t)(end - at) < sizeof(struct load_command))
			return 0;
		command = (const struct load_command *)at;
		if (command->cmdsize < sizeof(struct load_command) ||
		    command->cmdsize > (size_t)(end - at))
			return 0;
		if (command->cmd == LC_UUID &&
		    command->cmdsize >= sizeof(struct uuid_command))
			return !memcmp(((const struct uuid_command *)
			    command)->uuid, expectedUUID,
			    sizeof(expectedUUID));
		at += command->cmdsize;
	}
	return 0;
}

static NSArray *
displays(void)
{
	NSMutableArray *out = [NSMutableArray new];
	NSScreen *screen;

	for (screen in NSScreen.screens)
		[out addObject:@{
			@"id": screen.deviceDescription[@"NSScreenNumber"] ?:
			    @0,
			@"frame": NSStringFromRect(screen.frame),
			@"visibleFrame": NSStringFromRect(screen.visibleFrame)
		}];
	return out;
}

int
main(void)
{
	@autoreleasepool {
		void *library, *symbol;
		uint32_t (*mainConnection)(void);
		void (*getDockRect)(uint32_t, CGRect *, uint32_t *, uint32_t *);
		NSArray *before, *after;
		CGRect rect = CGRectNull;
		uint32_t reason = UINT32_MAX, orientation = UINT32_MAX;
		NSDictionary *report;
		NSData *json;

		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:
		    NSApplicationActivationPolicyProhibited];
		library = dlopen("/System/Library/PrivateFrameworks/"
		    "SkyLight.framework/SkyLight", RTLD_LAZY | RTLD_LOCAL);
		if (!library)
			return fail("SkyLight is unavailable");
		symbol = dlsym(library, "SLSGetDockRectWithOrientation");
		if (!symbol || !matchingImage(symbol))
			return fail("SkyLight UUID does not match the analyzed "
			    "image; getter not called");
		mainConnection = (uint32_t (*)(void))dlsym(library,
		    "SLSMainConnectionID");
		if (!mainConnection)
			mainConnection = (uint32_t (*)(void))dlsym(library,
			    "CGSMainConnectionID");
		if (!mainConnection)
			return fail("Main connection getter is unavailable");
		/*
		 * Verified client writes CGRect's four doubles and two 32-bit
		 * out parameters. Returns void and writes a null rect on a
		 * failed Mach reply.
		 */
		before = displays();
		getDockRect = (void (*)(uint32_t, CGRect *, uint32_t *,
		    uint32_t *))symbol;
		getDockRect(mainConnection(), &rect, &reason, &orientation);
		if (CGRectIsNull(rect) || !isfinite(rect.origin.x) ||
		    !isfinite(rect.origin.y) || !isfinite(rect.size.width) ||
		    !isfinite(rect.size.height) || reason == UINT32_MAX ||
		    orientation == UINT32_MAX)
			return fail("Dock rectangle getter did not return a "
			    "valid reply");
		after = displays();
		report = @{
			@"image_uuid": @"995bcbdd56563d16bfa10ab357c2a13e",
			@"operation": @"SLSGetDockRectWithOrientation",
			@"rectangle": @{
				@"x": @(rect.origin.x),
				@"y": @(rect.origin.y),
				@"width": @(rect.size.width),
				@"height": @(rect.size.height)
			},
			@"reason": @(reason),
			@"orientation": @(orientation),
			@"displays": after,
			@"visible_frames_unchanged": @([before isEqual:after])
		};
		json = [NSJSONSerialization dataWithJSONObject:report
		    options:NSJSONWritingPrettyPrinted error:nil];
		if (!json)
			return fail("Cannot encode probe results");
		fwrite(json.bytes, 1, json.length, stdout);
		fputc('\n', stdout);
		return 0;
	}
}
