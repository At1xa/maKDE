#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "artwork.h"
#include "../objc.h"

static const unsigned sizes[] = {32, 64, 128, 256, 512, 1024};
static CGImageRef images[sizeof(sizes) / sizeof(*sizes)];
static dispatch_once_t initialized;
static dispatch_once_t bag_initialized;
static id bag;
static char *artwork_root;
static int themed;

static void
load(void *context)
{
	char path[PATH_MAX];
	const char *root = __atomic_load_n(&artwork_root, __ATOMIC_ACQUIRE);
	const char *home;
	CFURLRef url;
	CGImageSourceRef source;
	unsigned i;

	(void)context;
	home = getenv("HOME");
	if (!home || snprintf(path, sizeof(path),
	    "%s/Library/Application Support/mak4/on/icon-theme", home) >=
	    (int)sizeof(path) || access(path, F_OK))
		return;
	themed = 1;
	for (i = 0; i < sizeof(sizes) / sizeof(*sizes); i++) {
		if (snprintf(path, sizeof(path),
		    "%s/assets/icons/places/folder/%u.png", root, sizes[i]) >=
		    (int)sizeof(path))
			return;
		url = CFURLCreateFromFileSystemRepresentation(NULL,
		    (const UInt8 *)path, strlen(path), 0);
		source = url ? CGImageSourceCreateWithURL(url, NULL) : NULL;
		if (source) {
			images[i] = CGImageSourceCreateImageAtIndex(source,
			    0, NULL);
			CFRelease(source);
		}
		if (url)
			CFRelease(url);
	}
}

CGImageRef
mak4_folder_artwork_image(unsigned size)
{
	unsigned i;

	if (!__atomic_load_n(&artwork_root, __ATOMIC_ACQUIRE))
		return NULL;
	dispatch_once_f(&initialized, NULL, load);
	for (i = 0; i < sizeof(sizes) / sizeof(*sizes); i++)
		if (sizes[i] == size && images[i])
			return CGImageRetain(images[i]);
	return NULL;
}

static void
load_bag(void *context)
{
	id result, image;
	unsigned i;

	(void)context;
	dispatch_once_f(&initialized, NULL, load);
	result = MSG(id, CLS("NSMutableArray"), "new");
	for (i = 0; i < sizeof(sizes) / sizeof(*sizes); i++) {
		if (!images[i])
			continue;
		image = MSG2(id, MSG(id, CLS("IFImage"), "alloc"),
		    "initWithCGImage:scale:", CGImageRef, images[i],
		    double, 2);
		if (image) {
			MSG1(void, result, "addObject:", id, image);
			MSG(void, image, "release");
		}
	}
	if (MSG(unsigned long, result, "count"))
		bag = MSG(id, result, "copy");
	MSG(void, result, "release");
}

id
mak4_folder_artwork_images(void)
{
	if (!__atomic_load_n(&artwork_root, __ATOMIC_ACQUIRE))
		return nil;
	dispatch_once_f(&bag_initialized, NULL, load_bag);
	return bag;
}

int
mak4_folder_artwork_configure(const char *root)
{
	char *copy, *expected = NULL;
	unsigned i;

	if (!root || root[0] != '/' || strlen(root) >= PATH_MAX)
		return 0;
	copy = strdup(root);
	if (!copy)
		return 0;
	if (!__atomic_compare_exchange_n(&artwork_root, &expected, copy, 0,
	    __ATOMIC_RELEASE, __ATOMIC_ACQUIRE)) {
		free(copy);
		if (strcmp(expected, root))
			return 0;
	}
	dispatch_once_f(&initialized, NULL, load);
	for (i = 0; themed && i < sizeof(sizes) / sizeof(*sizes); i++)
		if (!images[i])
			return 0;
	return 1;
}

__attribute__((destructor)) static void
release(void)
{
	unsigned i;

	MSG(void, bag, "release");
	free(artwork_root);
	for (i = 0; i < sizeof(sizes) / sizeof(*sizes); i++)
		if (images[i])
			CGImageRelease(images[i]);
}
