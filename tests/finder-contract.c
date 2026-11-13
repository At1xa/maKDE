#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/objc.h"
#include "../src/icon-bitmap.h"
#include "../src/finder/factory.h"

#define CHECK(x) do { if (!(x)) return failed(#x, __LINE__); } while (0)

static int
failed(const char *expression, int line)
{
	fprintf(stderr, "%s:%d: %s\n", __FILE__, line, expression);
	return 1;
}

static unsigned replaced;

static id
replace(id icon, id url)
{
	(void)url;
	replaced++;
	return icon;
}

int
main(void)
{
	unsigned char pixels[16 * 16 * 4], result[sizeof(pixels)];
	CGColorSpaceRef colors;
	CGContextRef context;
	CGImageRef image, decoded;
	id native, data, icon, url;
	void *pool;
	struct mak4_icon_bitmap h;
	unsigned char *bytes;
	size_t length, i;
	uint32_t version;
	char path[] = "/private/tmp/mak4-folder-contract-XXXXXX";
	dispatch_group_t group;

	CHECK(dlopen("/System/Library/PrivateFrameworks/"
		     "IconServices.framework/IconServices",
		     RTLD_NOW));
	pool = objc_autoreleasePoolPush();
	CHECK(mkdtemp(path));
	url = MSG1(id, CLS("NSURL"), "fileURLWithPath:", id, STR(path));
	group = dispatch_group_create();
	CHECK(mak4_folder_factory_install(replace, group));
	CHECK(mak4_folder_factory_active());
	icon =
	    MSG1(id, MSG(id, CLS("ISIcon"), "alloc"), "initWithURL:", id, url);
	CHECK(icon && replaced == 1);
	MSG(void, icon, "release");
	icon = MSG2(id, MSG(id, CLS("ISIcon"), "alloc"),
		    "initWithURL:options:", id, url, unsigned long long, 0);
	CHECK(icon && replaced == 2);
	MSG(void, icon, "release");
	icon = MSG2(id, MSG(id, CLS("ISIcon"), "alloc"),
		    "initWithURL:iconConfiguration:", id, url, id, nil);
	CHECK(icon && replaced == 3);
	MSG(void, icon, "release");
	mak4_folder_factory_restore();
	CHECK(!mak4_folder_factory_active());
	icon = MSG1(id, MSG(id, CLS("ISTypeIcon"), "alloc"),
	    "initWithType:", id, STR("public.folder"));
	CHECK(mak4_folder_factory_generic(icon));
	MSG(void, icon, "release");
	icon = MSG1(id, MSG(id, CLS("ISTypeIcon"), "alloc"),
	    "initWithType:", id, STR("public.png"));
	CHECK(!mak4_folder_factory_generic(icon));
	MSG(void, icon, "release");
	icon =
	    MSG1(id, MSG(id, CLS("ISIcon"), "alloc"), "initWithURL:", id, url);
	CHECK(icon && replaced == 3);
	MSG(void, icon, "release");
	rmdir(path);
	dispatch_release(group);

	for (i = 0; i < sizeof(pixels); i += 4) {
		pixels[i] = 27;
		pixels[i + 1] = 53;
		pixels[i + 2] = 109;
		pixels[i + 3] = 255;
	}
	colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	context = CGBitmapContextCreate(pixels, 16, 16, 8, 64, colors,
					kCGImageAlphaPremultipliedLast);
	CHECK(context);
	image = CGBitmapContextCreateImage(context);
	CGContextRelease(context);
	native = MSG2(id, MSG(id, CLS("IFImage"), "alloc"),
		      "initWithCGImage:scale:", CGImageRef, image, double, 1);
	data = MSG(id, native, "bitmapData");
	CHECK(data);
	memcpy(&version, MSG(const void *, data, "bytes"), 4);
	length = (version == 9 ? 48 : 36) + sizeof(pixels);
	CHECK(MSG(size_t, data, "length") >= length);
	bytes = malloc(length);
	CHECK(bytes);
	memcpy(bytes, MSG(const void *, data, "bytes"), length);
	CHECK(mak4_icon_bitmap_read(bytes, length, &h));
	/* Prove channel order and premultiplied alpha survive an opaque
	 * native header repainted with transparent and translucent pixels. */
	for (i = 0; i < sizeof(pixels); i += 4) {
		pixels[i] = i % 12 == 0 ? 0 : 37;
		pixels[i + 1] = i % 12 == 0 ? 0 : 61;
		pixels[i + 2] = i % 12 == 0 ? 0 : 89;
		pixels[i + 3] = i % 12 == 0 ? 0 : 127;
	}
	memcpy(bytes + h.offset, pixels, sizeof(pixels));
	data = MSG2(id, CLS("NSData"), "dataWithBytes:length:", const void *,
		    bytes, size_t, length);
	icon = MSG3(id, MSG(id, CLS("IFImage"), "alloc"),
		    "initWithData:uuid:validationToken:", id, data, id, nil,
		    id, nil);
	CHECK(icon);
	decoded = MSG(CGImageRef, icon, "CGImage");
	CHECK(decoded);
	memset(result, 0, sizeof(result));
	context = CGBitmapContextCreate(result, 16, 16, 8, 64, colors,
					kCGImageAlphaPremultipliedLast);
	CHECK(context);
	CGContextDrawImage(context, CGRectMake(0, 0, 16, 16), decoded);
	CHECK(!memcmp(result, pixels, sizeof(pixels)));
	CGContextRelease(context);
	CGImageRelease(image);
	CGColorSpaceRelease(colors);
	MSG(void, icon, "release");
	MSG(void, native, "release");
	free(bytes);
	objc_autoreleasePoolPop(pool);
	puts("PASS: URL factory variants, restoration and native RGBA bitmap "
	     "round trip with alpha");
	return 0;
}
