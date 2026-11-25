/* Folder-preview picking, rendering and thumbnail cache
 * (src/finder/preview.c), on a temporary tree with HOME redirected so the
 * user's cache is untouched. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <dlfcn.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static Class
fixture_class(const char *name)
{
	return strcmp(name, "ISIconFactory") ? objc_getClass(name) : Nil;
}

#define objc_getClass fixture_class
#include "../src/finder/preview.c"
#undef objc_getClass

#include "check.h"
#include "helpers.h"

static void
copy_artwork(const char *to)
{
	size_t len = 0;
	char *data =
		test_read_alloc("assets/icons/places/folder/256.png", &len);

	test_write_bytes(to, data, len, 0644);
	free(data);
}

/* A valid PNG followed by 6 MiB of padding: decodable, and over any 5 MiB
 * cap. */
static void
make_big(const char *path)
{
	FILE *out;
	char *zeros;
	size_t n = 6u << 20;

	copy_artwork(path);
	zeros = calloc(1, n);
	CHECK(zeros != NULL);
	out = fopen(path, "ab");
	CHECK(out != NULL);
	CHECK(fwrite(zeros, 1, n, out) == n);
	CHECK(fclose(out) == 0);
	free(zeros);
}

static int
has_pick(const struct pick *p, const char *name)
{
	size_t i;

	for (i = 0; i < p->count; i++) {
		const char *slash = strrchr(p->files[i], '/');
		const char *base = slash ? slash + 1 : p->files[i];

		if (!strcmp(base, name))
			return 1;
	}
	return 0;
}

static size_t
count_regular_files(const char *dir)
{
	DIR *d = opendir(dir);
	struct dirent *e;
	size_t count = 0;

	if (!d)
		return 0;
	while ((e = readdir(d))) {
		char child[PATH_MAX];
		struct stat st;

		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		snprintf(child, sizeof(child), "%s/%s", dir, e->d_name);
		if (lstat(child, &st) != 0)
			continue;
		if (S_ISDIR(st.st_mode))
			count += count_regular_files(child);
		else if (S_ISREG(st.st_mode))
			count++;
	}
	closedir(d);
	return count;
}

static int
make_ffmpeg_fixture(const char *tmp, const char *name, const char *args,
                    char *out, size_t cap)
{
	char cmd[2048];

	snprintf(out, cap, "%s/%s", tmp, name);
	snprintf(cmd, sizeof(cmd),
	         "/opt/homebrew/bin/ffmpeg -v error -y %s '%s'", args, out);
	return system(cmd) == 0;
}

static void
check_ffmpeg_fixtures(const char *tmp)
{
	static const char *const formats[] = { "mp3", "m4a", "flac" };
	char webm[PATH_MAX], art[PATH_MAX], cover[PATH_MAX], bare[PATH_MAX];
	char junk[PATH_MAX], back[PATH_MAX], front[PATH_MAX];
	char oriented[PATH_MAX], rotated[PATH_MAX], args[1024];
	char audio[PATH_MAX], empty[PATH_MAX];
	CGImageRef frame, picture, small, chosen, rectangular, upright;
	CFURLRef u;
	CGImageDestinationRef jpeg;
	CFNumberRef value;
	CFDictionaryRef metadata;
	const void *orientation_key, *orientation_value;
	int orientation = 6;
	char *junk_data;
	size_t i;

	check_section("Media helper (mak4-thumbnail) on ffmpeg-made fixtures");
	CHECK(make_ffmpeg_fixture(
		tmp, "clip.webm",
		"-f lavfi -i testsrc2=size=640x360:rate=25:duration=2 "
		"-c:v libvpx-vp9",
		webm, sizeof(webm)));
	CHECK(make_ffmpeg_fixture(
		tmp, "art.png",
		"-f lavfi -i testsrc2=size=300x300 -frames:v 1", art,
		sizeof(art)));
	snprintf(args, sizeof(args),
	         "-f lavfi -i sine=duration=1 -i '%s' -map 0 -map 1 -c:a "
	         "libopus "
	         "-c:v png -disposition:v attached_pic",
	         art);
	CHECK(make_ffmpeg_fixture(tmp, "cover.mka", args, cover,
	                          sizeof(cover)));
	CHECK(make_ffmpeg_fixture(tmp, "bare.opus",
	                          "-f lavfi -i sine=duration=1 -c:a libopus",
	                          bare, sizeof(bare)));
	snprintf(junk, sizeof(junk), "%s/junk.mkv", tmp);
	junk_data = malloc(4096);
	CHECK(junk_data != NULL);
	memset(junk_data, 'x', 4096);
	test_write_bytes(junk, junk_data, 4096, 0644);
	free(junk_data);

	frame = media_thumbnail(webm, 128, 0);
	check_that(frame && CGImageGetWidth(frame) == 128 &&
	                   CGImageGetHeight(frame) == 72,
	           "a WebM frame fits 128 px with its aspect ratio");
	picture = media_thumbnail(cover, 128, 1);
	check_that(picture && CGImageGetWidth(picture) == 128 &&
	                   CGImageGetHeight(picture) == 128,
	           "an attached cover is read and shrunk to 128 px");
	small = media_thumbnail(cover, 512, 1);
	check_that(small && CGImageGetWidth(small) == 300,
	           "a cover is never enlarged");
	check_that(!media_thumbnail(bare, 128, 1),
	           "audio without a cover has no thumbnail");
	check_that(!media_thumbnail(junk, 128, 0),
	           "an unreadable file has no thumbnail");

	for (i = 0; i < 3; i++) {
		char name[64], msg_buf[128];
		CGImageRef img;

		snprintf(name, sizeof(name), "cover.%s", formats[i]);
		snprintf(args, sizeof(args),
		         "-f lavfi -i sine=duration=0.1 -i '%s' -map 0:a -map "
		         "1:v "
		         "-c:v png -disposition:v attached_pic ",
		         art);
		CHECK(make_ffmpeg_fixture(tmp, name, args, audio,
		                          sizeof(audio)));
		img = media_thumbnail(audio, 128, 1);
		snprintf(msg_buf, sizeof(msg_buf),
		         "%s artwork uses the shared C decoder", formats[i]);
		check_that(img && CGImageGetWidth(img) == 128 &&
		                   CGImageGetHeight(img) == 128,
		           msg_buf);
		if (img)
			CGImageRelease(img);
		snprintf(name, sizeof(name), "bare.%s", formats[i]);
		CHECK(make_ffmpeg_fixture(tmp, name,
		                          "-f lavfi -i sine=duration=0.1",
		                          empty, sizeof(empty)));
		snprintf(msg_buf, sizeof(msg_buf),
		         "%s without artwork has no generic-note thumbnail",
		         formats[i]);
		check_that(!media_thumbnail(empty, 128, 1), msg_buf);
	}

	CHECK(make_ffmpeg_fixture(
		tmp, "back.png", "-f lavfi -i color=c=red:s=32x16 -frames:v 1",
		back, sizeof(back)));
	CHECK(make_ffmpeg_fixture(
		tmp, "front.png",
		"-f lavfi -i color=c=blue:s=64x24 -frames:v 1", front,
		sizeof(front)));
	snprintf(args, sizeof(args),
	         "-f lavfi -i sine=duration=0.1 -i '%s' -i '%s' -map 0:a -map "
	         "1:v "
	         "-map 2:v -c:a flac -c:v png -disposition:v attached_pic "
	         "-metadata:s:v:0 'comment=Cover (back)' "
	         "-metadata:s:v:1 'comment=Cover (front)'",
	         back, front);
	CHECK(make_ffmpeg_fixture(tmp, "multiple.flac", args, audio,
	                          sizeof(audio)));
	chosen = media_thumbnail(audio, 128, 1);
	check_that(chosen && CGImageGetWidth(chosen) == 64 &&
	                   CGImageGetHeight(chosen) == 24,
	           "FLAC prefers the front cover over an earlier back cover");
	if (chosen)
		CGImageRelease(chosen);

	snprintf(oriented, sizeof(oriented), "%s/oriented.jpg", tmp);
	u = path_url(oriented);
	jpeg = u ? CGImageDestinationCreateWithURL(u, CFSTR("public.jpeg"), 1,
	                                           NULL) :
	           NULL;
	if (u)
		CFRelease(u);
	value = CFNumberCreate(NULL, kCFNumberIntType, &orientation);
	orientation_key = kCGImagePropertyOrientation;
	orientation_value = value;
	metadata = make_dict(&orientation_key, &orientation_value, 1);
	rectangular = mak4_image_load(front);
	CHECK(jpeg && value && metadata && rectangular);
	CGImageDestinationAddImage(jpeg, rectangular, metadata);
	check_that(CGImageDestinationFinalize(jpeg),
	           "create oriented cover fixture");
	CGImageRelease(rectangular);
	CFRelease(metadata);
	CFRelease(value);
	CFRelease(jpeg);

	snprintf(args, sizeof(args),
	         "-f lavfi -i sine=duration=0.1 -i '%s' -map 0:a -map 1:v "
	         "-c:a flac -c:v copy -disposition:v attached_pic",
	         oriented);
	CHECK(make_ffmpeg_fixture(tmp, "oriented.flac", args, rotated,
	                          sizeof(rotated)));
	upright = media_thumbnail(rotated, 128, 1);
	check_that(upright && CGImageGetWidth(upright) == 24 &&
	                   CGImageGetHeight(upright) == 64,
	           "embedded JPEG orientation survives the shared decoder");
	if (upright)
		CGImageRelease(upright);
	if (frame)
		CGImageRelease(frame);
	if (picture)
		CGImageRelease(picture);
	if (small)
		CGImageRelease(small);
}

int
main(void)
{
	void *pool = objc_autoreleasePoolPush();
	char tmp[PATH_MAX], tree[PATH_MAX], outside[PATH_MAX];
	char pic[PATH_MAX], big[PATH_MAX], real_pic[PATH_MAX], link[PATH_MAX];
	char note[PATH_MAX], cache_dir[PATH_MAX];
	CGImageRef folder, image, first, second;
	struct pick pick;
	struct thumbs thumbs = { 0 };
	size_t files, occupied = 0;
	CFStringRef cold, png;
	int reused, has_png = 0, has_cold = 0, i;
	unsigned u;

	CHECK(dlopen(
		"/System/Library/PrivateFrameworks/IconServices.framework/"
		"IconServices",
		RTLD_NOW));
	CHECK(dlopen("/System/Library/Frameworks/AppKit.framework/AppKit",
	             RTLD_NOW));
	test_mkdtemp(tmp, sizeof(tmp), "mak4-preview");
	CHECK(setenv("HOME", tmp, 1) == 0);
	snprintf(tree, sizeof(tree), "%s/tree", tmp);
	snprintf(outside, sizeof(outside), "%s/outside", tmp);
	test_mkdir_p(tree);
	test_mkdir_p(outside);
	snprintf(pic, sizeof(pic), "%s/pic.png", tree);
	snprintf(big, sizeof(big), "%s/big.png", tree);
	snprintf(real_pic, sizeof(real_pic), "%s/real.png", outside);
	snprintf(link, sizeof(link), "%s/link.png", tree);
	snprintf(note, sizeof(note), "%s/note.txt", tree);
	copy_artwork(pic);
	make_big(big);
	copy_artwork(real_pic);
	CHECK(symlink(real_pic, link) == 0);
	test_write_text(note, "not a picture\n");
	folder = mak4_image_load("assets/icons/places/folder/256.png");
	CHECK(folder != NULL);

	check_section(
		"Picking (pic.png, big.png > 5 MiB, link.png -> outside, "
		"note.txt)");
	pick = choose_files(tree, 0);
	check_that(has_pick(&pick, "pic.png") && has_pick(&pick, "big.png"),
	           "both pictures are picked; there is no size cap");
	check_that(!has_pick(&pick, "link.png"), "symlinks are skipped");
	check_that(pick.real == 2 && has_pick(&pick, "note.txt") &&
	                   pick.count == 3,
	           "two thumbnails; note.txt fills a tile with its icon");

	check_section("Rendering");
	image = render_preview(&pick, folder, 256, &thumbs);
	check_that(image && CGImageGetWidth(image) == 256 &&
	                   CGImageGetHeight(image) == 256,
	           "a 256 px preview is 256 x 256");
	check_that(thumbs.count > 0,
	           "thumbnails are kept for reuse across tiles");
	thumbs_free(&thumbs);
	if (image)
		CGImageRelease(image);
	pick_free(&pick);

	check_section("Thumbnail disk cache under "
	              "HOME/Library/Caches/mak4/thumbnails");
	first = thumbnail(pic, 128);
	snprintf(cache_dir, sizeof(cache_dir),
	         "%s/Library/Caches/mak4/thumbnails", tmp);
	files = count_regular_files(cache_dir);
	check_that(first && files > 0,
	           "the first thumbnail() writes a cache file");
	second = thumbnail(pic, 128);
	check_that(second != NULL, "the second thumbnail() is served");
	if (first)
		CGImageRelease(first);
	if (second)
		CGImageRelease(second);

	check_section("Previewable types");
	cold = uti_for_ext(".mak4-cold-extension");
	if (cold)
		CFRelease(cold);
	png = uti_for_ext(".png");
	reused = png != NULL;
	for (u = 0; u < 256; u++) {
		char ext[32];
		CFStringRef cur, check_png;

		snprintf(ext, sizeof(ext), ".mak4-extension-%u", u);
		cur = uti_for_ext(ext);
		if (cur)
			CFRelease(cur);
		check_png = uti_for_ext(".png");
		reused &= (check_png == png);
		if (check_png)
			CFRelease(check_png);
	}
	pthread_mutex_lock(&uti_lock);
	for (i = 0; i < UTI_CAP; i++) {
		if (!uti_cache[i].occupied)
			continue;
		occupied++;
		if (!strcmp(uti_cache[i].ext, ".png"))
			has_png = 1;
		if (!strcmp(uti_cache[i].ext, ".mak4-cold-extension"))
			has_cold = 1;
	}
	pthread_mutex_unlock(&uti_lock);
	if (png)
		CFRelease(png);
	check_that(reused && has_png, "frequently used file types stay cached "
	                              "under extension pressure");
	check_that(occupied == UTI_CAP && !has_cold,
	           "distinct extensions cannot grow the type cache beyond its "
	           "bound");
	check_that(is_previewable(pic) && !is_previewable(note),
	           "pictures yes, text no");
	check_that(is_previewable("clip.mkv") && is_video("clip.mkv"),
	           "videos without a registered type are previewable");

	if (access("/opt/homebrew/bin/ffmpeg", X_OK) == 0)
		check_ffmpeg_fixtures(tmp);

	CGImageRelease(folder);
	objc_autoreleasePoolPop(pool);
	test_rmtree(tmp);
	return check_finish("Folder preview");
}
