#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../src/objc.h"

static void
measure(const char *label, id icon)
{
	id descriptor, image;
	CGImageRef cg;
	CGImageDestinationRef output;
	CFURLRef file;
	char path[1024];
	CGColorSpaceRef colors;
	CGContextRef context;
	unsigned char *pixels;
	size_t w, h, x, y, transparent = 0, opaque = 0;

	descriptor = MSG2(id, MSG(id, CLS("ISImageDescriptor"), "alloc"),
	    "initWithSize:scale:", CGSize, CGSizeMake(128, 128), double, 2);
	image = MSG1(id, icon, "imageForDescriptor:", id, descriptor);
	if ((!image || MSG(BOOL, image, "placeholder")) &&
	    MSG1(BOOL, icon, "respondsToSelector:", SEL,
	    sel_registerName("generateImageWithDescriptor:")))
		image = MSG1(id, icon, "generateImageWithDescriptor:",
		    id, descriptor);
	cg = MSG(CGImageRef, image, "CGImage");
	snprintf(path, sizeof(path),
	    "build/probe/finder-production-26B131/%s.png", label);
	file = CFURLCreateFromFileSystemRepresentation(NULL,
	    (const UInt8 *)path, strlen(path), 0);
	output = CGImageDestinationCreateWithURL(file, CFSTR("public.png"),
	    1, NULL);
	CGImageDestinationAddImage(output, cg, NULL);
	CGImageDestinationFinalize(output);
	CFRelease(output);
	CFRelease(file);
	w = CGImageGetWidth(cg);
	h = CGImageGetHeight(cg);
	pixels = calloc(w * h, 4);
	colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	context = CGBitmapContextCreate(pixels, w, h, 8, w * 4, colors,
	    kCGImageAlphaPremultipliedLast);
	CGContextDrawImage(context, CGRectMake(0, 0, w, h), cg);
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++) {
			transparent += !pixels[(y * w + x) * 4 + 3];
			opaque += pixels[(y * w + x) * 4 + 3] == 255;
		}
	printf("%s icon=%s image=%s %zux%zu alpha=%u transparent=%zu opaque=%zu\n",
	    label, object_getClassName(icon), object_getClassName(image), w, h,
	    CGImageGetAlphaInfo(cg), transparent, opaque);
	CGContextRelease(context);
	CGColorSpaceRelease(colors);
	free(pixels);
	MSG(void, descriptor, "release");
}

int
main(int argc, char **argv)
{
	id pool, url, icon;
	char path[] = "/private/tmp/mak4-folder-image-XXXXXX";

	if (argc != 2 || !mkdtemp(path))
		return 2;
	if (!dlopen("/System/Library/PrivateFrameworks/IconServices.framework/"
	    "IconServices", RTLD_NOW))
		return 1;
	pool = MSG(id, CLS("NSAutoreleasePool"), "new");
	url = MSG1(id, CLS("NSURL"), "fileURLWithPath:", id, STR(path));
	icon = MSG1(id, MSG(id, CLS("ISIcon"), "alloc"), "initWithURL:",
	    id, url);
	measure("native", icon);
	MSG(void, icon, "release");
	if (!dlopen(argv[1], RTLD_NOW)) {
		fprintf(stderr, "%s\n", dlerror());
		return 1;
	}
	icon = MSG1(id, MSG(id, CLS("ISIcon"), "alloc"), "initWithURL:",
	    id, url);
	measure("runtime", icon);
	MSG(void, icon, "release");
	MSG(void, pool, "drain");
	rmdir(path);
	return 0;
}
