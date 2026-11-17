#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "../objc.h"
#include "image.h"
#include "artwork.h"

static dispatch_group_t migration_group;

static id
migrated(id self, SEL selector, id descriptor)
{
	dispatch_group_t group = migration_group;
	id image;
	id images;

	(void)selector;
	dispatch_group_enter(group);
	images = mak4_folder_artwork_images();
	image = mak4_folder_image(images ? images :
	    MSG(id, self, "images"), descriptor);
	dispatch_group_leave(group);
	return image;
}

unsigned
mak4_folder_images_migrate(Class current, dispatch_group_t group)
{
	static const char prefix[] = "MAK4FolderPreviewIcon_";
	static const char *const selectors[] = {
		"imageForDescriptor:", "imageForImageDescriptor:"
	};
	Class *classes, bag = objc_getClass("ISImageBagIcon");
	Method method, original;
	SEL selector;
	unsigned count, i, j, changed = 0;

	if (!bag || !group)
		return 0;
	migration_group = group;
	classes = objc_copyClassList(&count);
	for (i = 0; i < count; i++) {
		if (classes[i] == current ||
		    class_getSuperclass(classes[i]) != bag ||
		    strncmp(class_getName(classes[i]), prefix,
		    sizeof(prefix) - 1))
			continue;
		/* Retired classes point directly to the native bag methods. */
		for (j = 0; j < sizeof(selectors) / sizeof(*selectors); j++) {
			selector = sel_registerName(selectors[j]);
			method = class_getInstanceMethod(classes[i], selector);
			original = class_getInstanceMethod(bag, selector);
			if (method && original &&
			    method_getImplementation(method) ==
			    method_getImplementation(original)) {
				class_replaceMethod(classes[i], selector,
				    (IMP)migrated,
				    method_getTypeEncoding(original));
				changed++;
			}
		}
	}
	free(classes);
	return changed;
}

void
mak4_folder_images_restore(void)
{
	Class *classes, bag = objc_getClass("ISImageBagIcon");
	Method method, original;
	SEL selector;
	unsigned count, i, j;
	const char *const selectors[] = {
		"imageForDescriptor:", "imageForImageDescriptor:"
	};

	classes = objc_copyClassList(&count);
	for (i = 0; i < count; i++) {
		if (class_getSuperclass(classes[i]) != bag)
			continue;
		for (j = 0; j < sizeof(selectors) / sizeof(*selectors); j++) {
			selector = sel_registerName(selectors[j]);
			method = class_getInstanceMethod(classes[i], selector);
			original = class_getInstanceMethod(bag, selector);
			if (method && original &&
			    method_getImplementation(method) == (IMP)migrated)
				class_replaceMethod(classes[i], selector,
				    method_getImplementation(original),
				    method_getTypeEncoding(original));
		}
	}
	free(classes);
}

id
mak4_folder_image(id images, id descriptor)
{
	CGSize size;
	CGImageRef image, best = NULL, result;
	CGColorSpaceRef colors;
	CGContextRef context;
	id entry, output;
	double scale, ratio, best_ratio = 0;
	size_t i, count, width, height;

	size = MSG(CGSize, descriptor, "size");
	scale = MSG(double, descriptor, "scale");
	if (!isfinite(scale) || scale <= 0 || !isfinite(size.width) ||
	    !isfinite(size.height) || size.width <= 0 || size.height <= 0 ||
	    size.width * scale > 4096 || size.height * scale > 4096)
		return nil;
	width = (size_t)ceil(size.width * scale);
	height = (size_t)ceil(size.height * scale);
	count = MSG(size_t, images, "count");
	for (i = 0; i < count; i++) {
		entry = MSG1(id, images, "objectAtIndex:", size_t, i);
		image = MSG(CGImageRef, entry, "CGImage");
		if (!image || !CGImageGetWidth(image) ||
		    !CGImageGetHeight(image))
			continue;
		ratio = fmin((double)CGImageGetWidth(image) / width,
		    (double)CGImageGetHeight(image) / height);
		if (!best || (ratio >= 1 && (best_ratio < 1 ||
		    ratio < best_ratio)) ||
		    (ratio < 1 && ratio > best_ratio)) {
			best = image;
			best_ratio = ratio;
		}
	}
	if (!best)
		return nil;
	colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	context = CGBitmapContextCreate(NULL, width, height, 8, 0, colors,
	    kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(colors);
	if (!context)
		return nil;
	CGContextSetInterpolationQuality(context, kCGInterpolationHigh);
	CGContextDrawImage(context, CGRectMake(0, 0, width, height), best);
	result = CGBitmapContextCreateImage(context);
	CGContextRelease(context);
	if (!result)
		return nil;
	output = MSG2(id, MSG(id, CLS("IFImage"), "alloc"),
	    "initWithCGImage:scale:", CGImageRef, result, double, scale);
	CGImageRelease(result);
	return MSG(id, output, "autorelease");
}
