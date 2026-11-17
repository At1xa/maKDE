#include <CoreGraphics/CoreGraphics.h>
#include <objc/objc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/finder/artwork.h"

#define CHECK(e) do { if (!(e)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); exit(1); \
} } while (0)

int
main(int argc, char **argv)
{
	char home[] = "/private/tmp/mak4-folder-artwork-XXXXXX";
	char path[1024];
	const char *parts[] = {"Library", "Library/Application Support",
	    "Library/Application Support/mak4",
	    "Library/Application Support/mak4/on"};
	const unsigned sizes[] = {32, 64, 128, 256, 512, 1024};
	CGImageRef image;
	FILE *file;
	unsigned i;
	int themed;

	CHECK(argc == 2);
	themed = !strcmp(argv[1], "on");
	CHECK(themed || !strcmp(argv[1], "off"));
	CHECK(mkdtemp(home) && !setenv("HOME", home, 1));
	for (i = 0; i < sizeof(parts) / sizeof(*parts); i++) {
		snprintf(path, sizeof(path), "%s/%s", home, parts[i]);
		CHECK(!mkdir(path, 0700));
	}
	snprintf(path, sizeof(path), "%s/%s/icon-theme", home, parts[3]);
	if (themed) {
		file = fopen(path, "w");
		CHECK(file && !fclose(file));
	}
	CHECK(mak4_folder_artwork_configure(getenv("MAK4_ROOT")));
	for (i = 0; i < sizeof(sizes) / sizeof(*sizes); i++) {
		image = mak4_folder_artwork_image(sizes[i]);
		CHECK((image != NULL) == themed);
		if (image) {
			CHECK(CGImageGetWidth(image) == sizes[i]);
			CHECK(CGImageGetHeight(image) == sizes[i]);
			CHECK(CGImageGetAlphaInfo(image) != kCGImageAlphaNone);
			CGImageRelease(image);
		}
	}
	CHECK(!mak4_folder_artwork_image(0));
	if (themed)
		CHECK(!unlink(path));
	for (i = sizeof(parts) / sizeof(*parts); i; i--) {
		snprintf(path, sizeof(path), "%s/%s", home, parts[i - 1]);
		CHECK(!rmdir(path));
	}
	CHECK(!rmdir(home));
	printf("PASS: folder artwork %s, all preview sizes "
	    "and native fallback\n",
	    argv[1]);
	return 0;
}
