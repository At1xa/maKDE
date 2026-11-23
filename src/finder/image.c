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
	id images, image;
	(void)selector;
	dispatch_group_enter(group);
	images = mak4_folder_artwork_images();
	image = mak4_folder_image(images ? images : MSG(id, self, "images"), descriptor);
	dispatch_group_leave(group);
	return image;
}

static unsigned
update_bag_classes(Class current, dispatch_group_t group, int migrate)
{
	static const char prefix[] = "MAK4FolderPreviewIcon_";
	static const char *const selectors[] = { "imageForDescriptor:", "imageForImageDescriptor:" };
	Class *classes, bag = objc_getClass("ISImageBagIcon");
	unsigned count, changed = 0;

	if (!bag || (migrate && !group))
		return 0;
	if (migrate)
		migration_group = group;
	classes = objc_copyClassList(&count);
	for (unsigned i = 0; i < count; i++) {
		if (class_getSuperclass(classes[i]) != bag)
			continue;
		if (migrate && (classes[i] == current || strncmp(class_getName(classes[i]), prefix, sizeof(prefix) - 1)))
			continue;
		for (unsigned j = 0; j < 2; j++) {
			SEL sel = sel_registerName(selectors[j]);
			Method m = class_getInstanceMethod(classes[i], sel);
			Method orig = class_getInstanceMethod(bag, sel);
			IMP want = migrate ? method_getImplementation(orig) : (IMP)migrated;
			IMP next = migrate ? (IMP)migrated : method_getImplementation(orig);
			if (m && orig && method_getImplementation(m) == want) {
				class_replaceMethod(classes[i], sel, next, method_getTypeEncoding(orig));
				changed++;
			}
		}
	}
	free(classes);
	return changed;
}

unsigned mak4_folder_images_migrate(Class current, dispatch_group_t group) { return update_bag_classes(current, group, 1); }
void mak4_folder_images_restore(void) { (void)update_bag_classes(NULL, NULL, 0); }

id
mak4_folder_image(id images, id descriptor)
{
	CGSize size = MSG(CGSize, descriptor, "size");
	double scale = MSG(double, descriptor, "scale"), best_ratio = 0;
	CGImageRef best = NULL, result;
	CGColorSpaceRef colors;
	CGContextRef context;
	id output;
	size_t width, height, count;

	if (!isfinite(scale) || scale <= 0 || !isfinite(size.width) || !isfinite(size.height) ||
	    size.width <= 0 || size.height <= 0 || size.width * scale > 4096 || size.height * scale > 4096)
		return nil;
	width = (size_t)ceil(size.width * scale);
	height = (size_t)ceil(size.height * scale);
	count = MSG(size_t, images, "count");
	for (size_t i = 0; i < count; i++) {
		CGImageRef img = MSG(CGImageRef, MSG1(id, images, "objectAtIndex:", size_t, i), "CGImage");
		double ratio;
		if (!img || !CGImageGetWidth(img) || !CGImageGetHeight(img))
			continue;
		ratio = fmin((double)CGImageGetWidth(img) / width, (double)CGImageGetHeight(img) / height);
		if (!best || (ratio >= 1 && (best_ratio < 1 || ratio < best_ratio)) || (ratio < 1 && ratio > best_ratio)) {
			best = img;
			best_ratio = ratio;
		}
	}
	if (!best)
		return nil;
	colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	context = CGBitmapContextCreate(NULL, width, height, 8, 0, colors, kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(colors);
	if (!context)
		return nil;
	CGContextSetInterpolationQuality(context, kCGInterpolationHigh);
	CGContextDrawImage(context, CGRectMake(0, 0, width, height), best);
	result = CGBitmapContextCreateImage(context);
	CGContextRelease(context);
	if (!result)
		return nil;
	output = MSG2(id, MSG(id, CLS("IFImage"), "alloc"), "initWithCGImage:scale:", CGImageRef, result, double, scale);
	CGImageRelease(result);
	return MSG(id, output, "autorelease");
}
