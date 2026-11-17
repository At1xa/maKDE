#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../src/objc.h"
#include "../src/finder/image.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    return 1; \
} } while (0)

int
main(void)
{
	unsigned char pixels[32 * 32 * 4] = {0}, decoded[sizeof(pixels)] = {0};
	CGColorSpaceRef colors;
	CGContextRef context;
	CGImageRef image;
	id pool, native, images, descriptor, output;
	id retired;
	Class bag, previous;
	Method original;
	SEL selector;
	dispatch_group_t group;
	unsigned i;
	const char *const selectors[] = {
		"imageForDescriptor:", "imageForImageDescriptor:"
	};
	size_t x, y;
	char home[] = "/private/tmp/mak4-folder-image-XXXXXX";

	CHECK(mkdtemp(home) && !setenv("HOME", home, 1));
	CHECK(dlopen("/System/Library/PrivateFrameworks/"
	    "IconServices.framework/"
	    "IconServices", RTLD_NOW));
	pool = MSG(id, CLS("NSAutoreleasePool"), "new");
	for (y = 4; y < 28; y++)
		for (x = 2; x < 30; x++) {
			pixels[(y * 32 + x) * 4] = 37;
			pixels[(y * 32 + x) * 4 + 1] = 61;
			pixels[(y * 32 + x) * 4 + 2] = 89;
			pixels[(y * 32 + x) * 4 + 3] = 127;
		}
	colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	context = CGBitmapContextCreate(pixels, 32, 32, 8, 128, colors,
	    kCGImageAlphaPremultipliedLast);
	CHECK(context);
	image = CGBitmapContextCreateImage(context);
	CGContextRelease(context);
	native = MSG2(id, MSG(id, CLS("IFImage"), "alloc"),
	    "initWithCGImage:scale:", CGImageRef, image, double, 2);
	CHECK(native);
	images = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, native);
	descriptor = MSG2(id, MSG(id, CLS("ISImageDescriptor"), "alloc"),
	    "initWithSize:scale:", CGSize, CGSizeMake(16, 16), double, 2);
	output = mak4_folder_image(images, descriptor);
	CHECK(output && !MSG(BOOL, output, "placeholder"));
	CHECK(MSG(double, output, "scale") == 2);
	CHECK(CGImageGetWidth(MSG(CGImageRef, output, "CGImage")) == 32);
	context = CGBitmapContextCreate(decoded, 32, 32, 8, 128, colors,
	    kCGImageAlphaPremultipliedLast);
	CHECK(context);
	CGContextDrawImage(context, CGRectMake(0, 0, 32, 32),
	    MSG(CGImageRef, output, "CGImage"));
	CHECK(!memcmp(pixels, decoded, sizeof(pixels)));
	CHECK(!mak4_folder_image(MSG(id, CLS("NSArray"), "array"),
	    descriptor));
	bag = objc_getClass("ISImageBagIcon");
	previous = objc_allocateClassPair(bag,
	    "MAK4FolderPreviewIcon_MigrationFixture", 0);
	CHECK(previous);
	for (i = 0; i < sizeof(selectors) / sizeof(*selectors); i++) {
		selector = sel_registerName(selectors[i]);
		original = class_getInstanceMethod(bag, selector);
		CHECK(class_addMethod(previous, selector,
		    method_getImplementation(original),
		    method_getTypeEncoding(original)));
	}
	objc_registerClassPair(previous);
	retired = MSG1(id, MSG(id, (id)previous, "alloc"), "initWithImages:",
	    id, images);
	CHECK(retired);
	group = dispatch_group_create();
	CHECK(!mak4_folder_images_migrate(previous, group));
	CHECK(mak4_folder_images_migrate(Nil, group) == 2);
	for (i = 0; i < sizeof(selectors) / sizeof(*selectors); i++) {
		output = MSG1(id, retired, selectors[i], id, descriptor);
		memset(decoded, 0, sizeof(decoded));
		CGContextDrawImage(context, CGRectMake(0, 0, 32, 32),
		    MSG(CGImageRef, output, "CGImage"));
		CHECK(!memcmp(pixels, decoded, sizeof(pixels)));
	}
	mak4_folder_images_restore();
	CHECK(!dispatch_group_wait(group, DISPATCH_TIME_NOW));
	for (i = 0; i < sizeof(selectors) / sizeof(*selectors); i++) {
		selector = sel_registerName(selectors[i]);
		CHECK(class_getMethodImplementation(previous, selector) ==
		    class_getMethodImplementation(bag, selector));
	}
	MSG(void, retired, "release");
	dispatch_release(group);
	MSG1(void, descriptor, "setSize:", CGSize, CGSizeMake(0, 16));
	CHECK(!mak4_folder_image(images, descriptor));
	CGContextRelease(context);
	CGColorSpaceRelease(colors);
	CGImageRelease(image);
	MSG(void, native, "release");
	MSG(void, descriptor, "release");
	MSG(void, pool, "drain");
	CHECK(!rmdir(home));
	puts("PASS: folder image preserves silhouette, alpha and "
	    "request scale");
	return 0;
}
