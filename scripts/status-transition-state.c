#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <limits.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/menubar/status-pixels.h"

static uint64_t pixel_sequence, pixel_identity, pixel_hash;
static size_t pixel_width, pixel_height, pixel_ink, pixel_text;

uint64_t mak4_status_transition_pixel_hash(void) { return pixel_hash; }
int mak4_status_transition_text_pixels(void) { return pixel_text != 0; }
uint64_t mak4_status_transition_pixel_sequence(void) { return pixel_sequence; }

static int
integer(CFDictionaryRef window, CFStringRef key)
{
	CFNumberRef value = CFDictionaryGetValue(window, key);
	int result = 0;

	if (value)
		CFNumberGetValue(value, kCFNumberIntType, &result);
	return result;
}

int
mak4_status_transition_state(int fullscreen, uint64_t space)
{
	CFMessagePortRef host = CFMessagePortCreateRemote(NULL, CFSTR("org.mak4.panel.host"));
	CFDataRef data = NULL;
	CFArrayRef windows;
	CFIndex i;
	int placed = 0, sources = 0, outputs = 0;

	if (!host)
		return 0;
	if (CFMessagePortSendRequest(host, 1, NULL, .2, .2, kCFRunLoopDefaultMode,
	    &data) == kCFMessagePortSuccess && data) {
		CFStringRef text = CFStringCreateFromExternalRepresentation(NULL, data,
		    kCFStringEncodingUTF8);
		if (text) {
			CFStringRef id = CFStringCreateWithFormat(NULL, NULL,
			    CFSTR(" space=%llu "), (unsigned long long)space);
			CFStringRef state = fullscreen ? CFSTR("onSpace=1 fullscreen=1") :
			    CFSTR("onSpace=1 fullscreen=0");
			CFArrayRef lines = CFStringCreateArrayBySeparatingStrings(NULL, text, CFSTR("\n"));
			for (i = 0; i < CFArrayGetCount(lines); i++) {
				CFStringRef line = CFArrayGetValueAtIndex(lines, i);
				if (CFStringFind(line, id, 0).location != kCFNotFound &&
				    CFStringFind(line, state, 0).location != kCFNotFound)
					placed = 1;
			}
			CFRelease(lines);
			CFRelease(id);
			CFRelease(text);
		}
	}
	if (data)
		CFRelease(data);
	CFRelease(host);
	windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll, kCGNullWindowID);
	if (!windows)
		return 0;
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		CFDictionaryRef w = CFArrayGetValueAtIndex(windows, i);
		int layer = integer(w, kCGWindowLayer);
		CFStringRef name = CFDictionaryGetValue(w, kCGWindowName);
		if (layer == 24 && name && CFEqual(name, CFSTR("Menubar")))
			outputs++;
		if (layer == 25 && integer(w, kCGWindowOwnerPID) == getpid())
			sources++;
	}
	CFRelease(windows);
	printf("transition space=%llu fullscreen=%d panelOnSpace=%d nativeOutputs=%d ownStatusSources=%d\n",
	    (unsigned long long)space, fullscreen, placed, outputs, sources);
	return placed && !outputs && !sources;
}

static void
dump(IOSurfaceRef surface)
{
	const char *dir = getenv("MAK4_SWIFTUI_PIXEL_DUMP");
	char path[PATH_MAX];
	CFURLRef url;
	CGColorSpaceRef colors;
	CGContextRef ctx;
	int n;

	if (!dir || !*dir)
		return;
	n = snprintf(path, sizeof(path), "%s/%llu.png", dir, (unsigned long long)pixel_sequence);
	if (n < 0 || (size_t)n >= sizeof(path) ||
	    !(url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)n, false)))
		return;
	colors = CGColorSpaceCreateDeviceRGB();
	ctx = CGBitmapContextCreate(IOSurfaceGetBaseAddress(surface),
	    IOSurfaceGetWidth(surface), IOSurfaceGetHeight(surface), 8,
	    IOSurfaceGetBytesPerRow(surface), colors,
	    kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
	CGColorSpaceRelease(colors);
	if (ctx) {
		CGImageRef image = CGBitmapContextCreateImage(ctx);
		CGImageDestinationRef out = CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1, NULL);
		if (image && out) {
			CGImageDestinationAddImage(out, image, NULL);
			CGImageDestinationFinalize(out);
		}
		if (out)
			CFRelease(out);
		if (image)
			CGImageRelease(image);
		CGContextRelease(ctx);
	}
	CFRelease(url);
}

static void
measure(IOSurfaceRef surface)
{
	const unsigned char *bytes;
	size_t width, height, stride, ink = 0, text = 0, x, y, c;
	uint64_t hash = UINT64_C(14695981039346656037);

	if (IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) != KERN_SUCCESS)
		return;
	width = IOSurfaceGetWidth(surface);
	height = IOSurfaceGetHeight(surface);
	bytes = IOSurfaceGetBaseAddress(surface);
	stride = IOSurfaceGetBytesPerRow(surface);
	for (y = 0; bytes && y < height; y++)
		for (x = 0; x < width; x++) {
			const unsigned char *p = bytes + y * stride + x * 4;
			for (c = 0; c < 4; c++) {
				hash ^= p[c];
				hash *= UINT64_C(1099511628211);
			}
			ink += p[3] != 0;
			/* Fixture buttons precede the checkbox at x=62. */
			if (x < width * 60 / 110)
				text += p[3] != 0;
		}
	dump(surface);
	if (IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL) != KERN_SUCCESS)
		return;
	pixel_width = width;
	pixel_height = height;
	pixel_ink = ink;
	pixel_text = text;
	pixel_hash = hash;
	pixel_sequence++;
}

/* Drain publications and keep the newest own frame's measured geometry. */
int
mak4_status_transition_pixels(mach_port_t port, uint64_t identity, int scale)
{
	IOSurfaceRef surface;
	pid_t owner;
	uint64_t received;

	if (pixel_identity != identity) {
		pixel_identity = identity;
		pixel_width = pixel_height = pixel_ink = pixel_text = 0;
		pixel_hash = pixel_sequence = 0;
	}
	while (mak4_status_receive_pixels(port, 0, &owner, &received, &surface, NULL) == KERN_SUCCESS) {
		if (owner == getpid() && received == identity)
			measure(surface);
		CFRelease(surface);
	}
	if (!scale || !pixel_width)
		return 0;
	printf("transition pixels=%zux%zu scale=%d ink=%zu\n", pixel_width, pixel_height, scale, pixel_ink);
	return pixel_ink && pixel_width == (size_t)(110 * scale) && pixel_height == (size_t)(48 * scale);
}
