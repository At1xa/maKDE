#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../src/objc.h"
#include "../src/image.h"

#define SWIFT __attribute__((swiftcall))
struct image { void *provider; };
struct metadata { const void *value; uintptr_t state; };
typedef struct image SWIFT (*CreateImage)(CGImageRef, double, unsigned char);
typedef struct metadata SWIFT (*ImageMetadata)(uintptr_t);
typedef struct metadata SWIFT (*HostMetadata)(uintptr_t, const void *, const void *);
typedef id SWIFT (*CreateHost)(struct image *,
    void * __attribute__((swift_context)));

int
main(int argc, char **argv)
{
	CreateImage create;
	ImageMetadata image_metadata;
	HostMetadata host_metadata;
	CreateHost create_host;
	const void *(*conforms)(const void *, const void *);
	const void *witness, *protocol;
	const uintptr_t *value_witness;
	struct metadata type, host_type;
	struct image image;
	CFURLRef url;
	CGImageSourceRef source;
	CGImageRef pixels;
	id pool, host, window, bitmap;
	CGRect frame;
	CGImageRef rendered;
	CGImageDestinationRef destination;

	setbuf(stdout, NULL);
	if (argc != 3)
		return 2;
	if (!dlopen("/System/Library/Frameworks/SwiftUI.framework/SwiftUI", RTLD_NOW))
		return 1;
	pool = MSG(id, CLS("NSAutoreleasePool"), "new");
	MSG1(void, MSG(id, CLS("NSApplication"), "sharedApplication"),
	    "setActivationPolicy:", long, 2);
	create = dlsym(RTLD_DEFAULT,
	    "$s7SwiftUI5ImageV10decorative5scale11orientationACSo10CGImageRefa_12CoreGraphics7CGFloatVAC11OrientationOtcfC");
	image_metadata = dlsym(RTLD_DEFAULT, "$s7SwiftUI5ImageVMa");
	host_metadata = dlsym(RTLD_DEFAULT, "$s7SwiftUI13NSHostingViewCMa");
	create_host = dlsym(RTLD_DEFAULT,
	    "$s7SwiftUI13NSHostingViewC04rootD0ACyxGx_tcfC");
	conforms = dlsym(RTLD_DEFAULT, "swift_conformsToProtocol");
	protocol = dlsym(RTLD_DEFAULT, "$s7SwiftUI4ViewMp");
	printf("symbols create=%d metadata=%d host=%d init=%d conforms=%d view=%d\n",
	    !!create, !!image_metadata, !!host_metadata, !!create_host, !!conforms,
	    !!protocol);
	if (!create || !image_metadata || !host_metadata || !create_host ||
	    !conforms || !protocol)
		return 1;
	type = image_metadata(0);
	value_witness = ptrauth_strip(((void *const *)type.value)[-1],
	    ptrauth_key_asda);
	printf("Image metadata=%p state=%lu size=%lu stride=%lu\n", type.value,
	    (unsigned long)type.state, value_witness[8], value_witness[9]);
	if (type.state || value_witness[8] != sizeof(image))
		return 1;
	url = CFURLCreateFromFileSystemRepresentation(NULL,
	    (const UInt8 *)argv[1], strlen(argv[1]), false);
	source = CGImageSourceCreateWithURL(url, NULL);
	CFRelease(url);
	if (!source)
		return 1;
	pixels = CGImageSourceCreateImageAtIndex(source, 0, NULL);
	CFRelease(source);
	if (!pixels)
		return 1;
	image = create(CGImageRetain(pixels), 2, 0);
	printf("Image provider=%p source=%zux%zu\n", image.provider,
	    CGImageGetWidth(pixels), CGImageGetHeight(pixels));
	if (!image.provider)
		return 1;
	witness = conforms(type.value, protocol);
	printf("View witness=%p\n", witness);
	if (!witness)
		return 1;
	host_type = host_metadata(0, type.value, witness);
	printf("Host metadata=%p state=%lu class=%s\n", host_type.value,
	    (unsigned long)host_type.state, class_getName((Class)host_type.value));
	if (host_type.state)
		return 1;
	host = create_host(&image, (void *)host_type.value);
	printf("Host=%s\n", object_getClassName(host));
	frame = CGRectMake(0, 0, CGImageGetWidth(pixels) / 2.0,
	    CGImageGetHeight(pixels) / 2.0);
	window = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	    "initWithContentRect:styleMask:backing:defer:", CGRect, frame,
	    unsigned long, 0, unsigned long, 2, BOOL, YES);
	MSG1(void, window, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, window, "setContentView:", id, host);
	MSG1(void, host, "setFrame:", CGRect, frame);
	MSG(void, host, "layoutSubtreeIfNeeded");
	MSG(void, host, "displayIfNeeded");
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
	bitmap = MSG1(id, host, "bitmapImageRepForCachingDisplayInRect:",
	    CGRect, frame);
	MSG2(void, host, "cacheDisplayInRect:toBitmapImageRep:", CGRect,
	    frame, id, bitmap);
	rendered = MSG(CGImageRef, bitmap, "CGImage");
	printf("Rendered=%zux%zu exact=%d\n", CGImageGetWidth(rendered),
	    CGImageGetHeight(rendered), mak4_image_equal(pixels, rendered));
	url = CFURLCreateFromFileSystemRepresentation(NULL,
	    (const UInt8 *)argv[2], strlen(argv[2]), false);
	destination = CGImageDestinationCreateWithURL(url, CFSTR("public.png"),
	    1, NULL);
	CFRelease(url);
	if (!destination)
		return 1;
	CGImageDestinationAddImage(destination, rendered, NULL);
	if (!CGImageDestinationFinalize(destination))
		return 1;
	CFRelease(destination);
	MSG(void, window, "close");
	MSG(void, window, "release");
	MSG(void, host, "release");
	CGImageRelease(pixels);
	MSG(void, pool, "drain");
	return 0;
}
