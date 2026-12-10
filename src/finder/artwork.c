#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../asset-path.h"
#include "../image.h"
#include "../objc.h"
#include "artwork.h"

static const unsigned sizes[] = { 32, 64, 128, 256, 512, 1024 };
#define NSIZES (sizeof(sizes) / sizeof(*sizes))
static CGImageRef images[NSIZES];
static dispatch_once_t initialized, bag_initialized;
static id bag;
static char *artwork_root;
static int themed;

static void
load(void *context)
{
	char path[PATH_MAX], icons_dir[PATH_MAX];
	const char *root = __atomic_load_n(&artwork_root, __ATOMIC_ACQUIRE);
	const char *home = getenv("HOME");
	unsigned i;

	(void)context;
	if (!home ||
	    snprintf(path, sizeof(path),
	             "%s/Library/Application Support/mak4/on/icon-theme",
	             home) >= (int)sizeof(path) ||
	    access(path, F_OK))
		return;
	if (!mak4_asset_dir(root, "icons", icons_dir, sizeof(icons_dir)))
		return;
	themed = 1;
	for (i = 0; i < NSIZES; i++) {
		if (snprintf(path, sizeof(path), "%s/places/folder/%u.png",
		             icons_dir, sizes[i]) >= (int)sizeof(path))
			return;
		images[i] = mak4_image_load(path);
	}
}

CGImageRef
mak4_folder_artwork_image(unsigned size)
{
	unsigned i;

	if (!__atomic_load_n(&artwork_root, __ATOMIC_ACQUIRE))
		return NULL;
	dispatch_once_f(&initialized, NULL, load);
	for (i = 0; i < NSIZES; i++)
		if (sizes[i] == size && images[i])
			return CGImageRetain(images[i]);
	return NULL;
}

static void
load_bag(void *context)
{
	id result = MSG(id, CLS("NSMutableArray"), "new"), im;
	unsigned i;

	(void)context;
	dispatch_once_f(&initialized, NULL, load);
	for (i = 0; i < NSIZES; i++) {
		im = images[i] ? MSG2(id, MSG(id, CLS("IFImage"), "alloc"),
		                      "initWithCGImage:scale:", CGImageRef,
		                      images[i], double, 2.0) :
		                 nil;
		if (im) {
			MSG1(void, result, "addObject:", id, im);
			MSG(void, im, "release");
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

	if (!root || root[0] != '/' || strlen(root) >= PATH_MAX ||
	    !(copy = strdup(root)))
		return 0;
	if (!__atomic_compare_exchange_n(&artwork_root, &expected, copy, 0,
	                                 __ATOMIC_RELEASE, __ATOMIC_ACQUIRE)) {
		free(copy);
		if (strcmp(expected, root))
			return 0;
	}
	dispatch_once_f(&initialized, NULL, load);
	for (i = 0; themed && i < NSIZES; i++)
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
	for (i = 0; i < NSIZES; i++)
		if (images[i])
			CGImageRelease(images[i]);
}
