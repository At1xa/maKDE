/* Folder-preview picking, rendering and thumbnail cache
 * (src/finder/preview.c), on a temporary tree with HOME redirected so the
 * user's cache is untouched. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <dispatch/dispatch.h>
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

#include "helpers.h"

static void
copy_artwork(const char *to)
{
	size_t len = 0;
	char *data = test_read_alloc(
		"build/assets/icons/places/folder/256.png", &len);
	test_write_bytes(to, data, len, 0644);
	free(data);
}

/* Valid PNG + 6 MiB sparse padding: decodable, and over any 5 MiB cap. */
static void
make_big(const char *path)
{
	struct stat st;
	int fd;

	copy_artwork(path);
	fd = open(path, O_RDWR);
	CHECK(fd >= 0 && fstat(fd, &st) == 0 &&
	      ftruncate(fd, st.st_size + (off_t)(6u << 20)) == 0 &&
	      close(fd) == 0);
}

static int
has_pick(const struct pick *p, const char *name)
{
	for (size_t i = 0; i < p->count; i++) {
		const char *slash = strrchr(p->files[i], '/');
		if (!strcmp(slash ? slash + 1 : p->files[i], name))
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
make_ffmpeg_fixture(const char *fdir, const char *tmp, const char *name,
                    const char *args, char *out, size_t cap)
{
	char buf[2048], dst_path[PATH_MAX], *argv[64], *p, *dst;
	int argc = 0, sq = 0, ok;
	pid_t pid;

	if (fdir && *fdir) {
		test_mkdir_p(fdir);
		CHECK(snprintf(out, cap, "%s/%s", fdir, name) < (int)cap);
		CHECK(snprintf(dst_path, sizeof(dst_path), "%s/.tmp.%d.%s",
		               fdir, (int)getpid(),
		               name) < (int)sizeof(dst_path));
	} else {
		CHECK(snprintf(out, cap, "%s/%s", tmp, name) < (int)cap);
		CHECK(snprintf(dst_path, sizeof(dst_path), "%s", out) <
		      (int)sizeof(dst_path));
	}
	CHECK(snprintf(buf, sizeof(buf), "%s", args) < (int)sizeof(buf));
	argv[argc++] = "/opt/homebrew/bin/ffmpeg";
	argv[argc++] = "-v";
	argv[argc++] = "error";
	argv[argc++] = "-y";
	p = buf;
	while (*p) {
		while (*p == ' ' || *p == '\t')
			p++;
		if (!*p)
			break;
		CHECK(argc + 2 < 64);
		argv[argc++] = p;
		dst = p;
		sq = 0;
		while (*p && (sq || (*p != ' ' && *p != '\t'))) {
			if (*p == '\'')
				sq = !sq, p++;
			else
				*dst++ = *p++;
		}
		if (*p)
			p++;
		*dst = '\0';
	}
	argv[argc++] = dst_path;
	argv[argc] = NULL;
	fflush(NULL);
	pid = fork();
	CHECK(pid >= 0);
	if (!pid) {
		execv(argv[0], argv);
		_exit(127);
	}
	ok = test_wait_pid(pid) == 0;
	if (fdir && *fdir) {
		if (!ok || rename(dst_path, out) != 0) {
			unlink(dst_path);
			return 0;
		}
	}
	return ok;
}

static int
fixture_cached(const char *fdir, const char *name, char *out, size_t cap)
{
	struct stat st;

	if (!fdir || !*fdir)
		return 0;
	if (snprintf(out, cap, "%s/%s", fdir, name) >= (int)cap)
		return 0;
	return stat(out, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
}

static int
all_ffmpeg_fixtures_cached(const char *fdir)
{
	static const char *const names[] = {
		"clip.webm", "cover.mka",     "bare.opus",    "cover.mp3",
		"bare.mp3",  "cover.m4a",     "bare.m4a",     "cover.flac",
		"bare.flac", "multiple.flac", "oriented.flac"
	};
	char path[PATH_MAX];
	size_t i;

	if (!fdir || !*fdir)
		return 0;
	for (i = 0; i < TEST_LEN(names); i++) {
		if (!fixture_cached(fdir, names[i], path, sizeof(path)))
			return 0;
	}
	return 1;
}

static int
need_fixture(const char *fdir, const char *tmp, const char *name,
             const char *args, char *out, size_t cap)
{
	if (fixture_cached(fdir, name, out, cap))
		return 1;
	return make_ffmpeg_fixture(fdir, tmp, name, args, out, cap);
}

static void
ensure_art(const char *fdir, const char *tmp, char *art, size_t cap)
{
	if (art[0])
		return;
	CHECK(need_fixture(fdir, tmp, "art.png",
	                   "-f lavfi -i testsrc2=size=300x300 -frames:v 1",
	                   art, cap));
}

static void
ensure_front(const char *fdir, const char *tmp, char *front, size_t cap)
{
	if (front[0])
		return;
	CHECK(need_fixture(fdir, tmp, "front.png",
	                   "-f lavfi -i color=c=blue:s=64x24 -frames:v 1",
	                   front, cap));
}

struct thumb_job {
	char path[PATH_MAX];
	int mx;
	int cov;
	CGImageRef img;
};

static void
thumb_worker(void *ctx, size_t idx)
{
	struct thumb_job *jobs = ctx;

	jobs[idx].img =
		media_thumbnail(jobs[idx].path, jobs[idx].mx, jobs[idx].cov);
}

static void
set_thumb_job(struct thumb_job *job, const char *path, int mx, int cov)
{
	CHECK(snprintf(job->path, sizeof(job->path), "%s", path) <
	      (int)sizeof(job->path));
	job->mx = mx;
	job->cov = cov;
	job->img = NULL;
}

static void
check_ffmpeg_fixtures(const char *tmp, const char *fdir)
{
	static const char *const formats[] = { "mp3", "m4a", "flac" };
	char webm[PATH_MAX], art[PATH_MAX] = "", cover[PATH_MAX],
			     bare[PATH_MAX], junk[PATH_MAX];
	char back[PATH_MAX], front[PATH_MAX] = "", oriented[PATH_MAX],
			     rotated[PATH_MAX], args[1024];
	char audio[PATH_MAX], empty[PATH_MAX], *junk_data;
	struct thumb_job jobs[13];
	size_t i;

	check_section("Media helper (mkd-thumbnail) on ffmpeg-made fixtures");
	CHECK(need_fixture(
		fdir, tmp, "clip.webm",
		"-f lavfi -i testsrc2=size=160x90:rate=5:duration=0.4 -c:v "
		"libvpx-vp9 -deadline realtime -cpu-used 8",
		webm, sizeof(webm)));
	if (!fixture_cached(fdir, "cover.mka", cover, sizeof(cover))) {
		ensure_art(fdir, tmp, art, sizeof(art));
		snprintf(args, sizeof(args),
		         "-f lavfi -i sine=duration=0.2 -i '%s' -map 0 "
		         "-map 1 -c:a libopus -c:v png -disposition:v "
		         "attached_pic",
		         art);
		CHECK(make_ffmpeg_fixture(fdir, tmp, "cover.mka", args, cover,
		                          sizeof(cover)));
	}
	CHECK(need_fixture(fdir, tmp, "bare.opus",
	                   "-f lavfi -i sine=duration=0.2 -c:a libopus", bare,
	                   sizeof(bare)));
	snprintf(junk, sizeof(junk), "%s/junk.mkv", tmp);
	junk_data = malloc(4096);
	CHECK(junk_data != NULL);
	memset(junk_data, 'x', 4096);
	test_write_bytes(junk, junk_data, 4096, 0644);
	free(junk_data);

	set_thumb_job(&jobs[0], webm, 128, 0);
	set_thumb_job(&jobs[1], cover, 128, 1);
	set_thumb_job(&jobs[2], cover, 512, 1);
	set_thumb_job(&jobs[3], bare, 128, 1);
	set_thumb_job(&jobs[4], junk, 128, 0);

	for (i = 0; i < 3; i++) {
		char name[64];

		snprintf(name, sizeof(name), "cover.%s", formats[i]);
		if (!fixture_cached(fdir, name, audio, sizeof(audio))) {
			ensure_art(fdir, tmp, art, sizeof(art));
			snprintf(args, sizeof(args),
			         "-f lavfi -i sine=duration=0.1 -i '%s' "
			         "-map 0:a -map 1:v -c:v png -disposition:v "
			         "attached_pic ",
			         art);
			CHECK(make_ffmpeg_fixture(fdir, tmp, name, args, audio,
			                          sizeof(audio)));
		}
		set_thumb_job(&jobs[5 + i * 2], audio, 128, 1);
		snprintf(name, sizeof(name), "bare.%s", formats[i]);
		CHECK(need_fixture(fdir, tmp, name,
		                   "-f lavfi -i sine=duration=0.1", empty,
		                   sizeof(empty)));
		set_thumb_job(&jobs[6 + i * 2], empty, 128, 1);
	}

	if (!fixture_cached(fdir, "multiple.flac", audio, sizeof(audio))) {
		CHECK(need_fixture(
			fdir, tmp, "back.png",
			"-f lavfi -i color=c=red:s=32x16 -frames:v 1", back,
			sizeof(back)));
		ensure_front(fdir, tmp, front, sizeof(front));
		snprintf(args, sizeof(args),
		         "-f lavfi -i sine=duration=0.1 -i '%s' -i '%s' "
		         "-map 0:a -map 1:v -map 2:v "
		         "-c:a flac -c:v png -disposition:v attached_pic "
		         "-metadata:s:v:0 'comment=Cover (back)' "
		         "-metadata:s:v:1 'comment=Cover (front)'",
		         back, front);
		CHECK(make_ffmpeg_fixture(fdir, tmp, "multiple.flac", args,
		                          audio, sizeof(audio)));
	}
	set_thumb_job(&jobs[11], audio, 128, 1);

	if (!fixture_cached(fdir, "oriented.flac", rotated, sizeof(rotated))) {
		CFURLRef u;
		CGImageDestinationRef jpeg;
		int orientation = 6;
		CFNumberRef value;
		const void *okey, *oval;
		CFDictionaryRef metadata;
		CGImageRef rectangular;

		ensure_front(fdir, tmp, front, sizeof(front));
		snprintf(oriented, sizeof(oriented), "%s/oriented.jpg", tmp);
		u = path_url(oriented);
		jpeg = u ? CGImageDestinationCreateWithURL(
				   u, CFSTR("public.jpeg"), 1, NULL) :
		           NULL;
		if (u)
			CFRelease(u);
		value = CFNumberCreate(NULL, kCFNumberIntType, &orientation);
		okey = kCGImagePropertyOrientation, oval = value;
		metadata = make_dict(&okey, &oval, 1);
		rectangular = mkd_image_load(front);
		CHECK(jpeg && value && metadata && rectangular);
		CGImageDestinationAddImage(jpeg, rectangular, metadata);
		check_that(CGImageDestinationFinalize(jpeg),
		           "create oriented cover fixture");
		CGImageRelease(rectangular);
		CFRelease(metadata);
		CFRelease(value);
		CFRelease(jpeg);

		snprintf(args, sizeof(args),
		         "-f lavfi -i sine=duration=0.1 -i '%s' -map 0:a "
		         "-map 1:v -c:a flac -c:v copy -disposition:v "
		         "attached_pic",
		         oriented);
		CHECK(make_ffmpeg_fixture(fdir, tmp, "oriented.flac", args,
		                          rotated, sizeof(rotated)));
	}
	set_thumb_job(&jobs[12], rotated, 128, 1);

	dispatch_apply_f(
		TEST_LEN(jobs),
		dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), jobs,
		thumb_worker);

	check_that(jobs[0].img && CGImageGetWidth(jobs[0].img) == 128 &&
	                   CGImageGetHeight(jobs[0].img) == 72,
	           "a WebM frame fits 128 px with its aspect ratio");
	check_that(jobs[1].img && CGImageGetWidth(jobs[1].img) == 128 &&
	                   CGImageGetHeight(jobs[1].img) == 128,
	           "an attached cover is read and shrunk to 128 px");
	check_that(jobs[2].img && CGImageGetWidth(jobs[2].img) == 300,
	           "a cover is never enlarged");
	check_that(!jobs[3].img, "audio without a cover has no thumbnail");
	check_that(!jobs[4].img, "an unreadable file has no thumbnail");
	for (i = 0; i < 3; i++) {
		char msg_buf[128];
		CGImageRef img = jobs[5 + i * 2].img;

		snprintf(msg_buf, sizeof(msg_buf),
		         "%s artwork uses the shared C decoder", formats[i]);
		check_that(img && CGImageGetWidth(img) == 128 &&
		                   CGImageGetHeight(img) == 128,
		           msg_buf);
		snprintf(msg_buf, sizeof(msg_buf),
		         "%s without artwork has no generic-note thumbnail",
		         formats[i]);
		check_that(!jobs[6 + i * 2].img, msg_buf);
	}
	check_that(jobs[11].img && CGImageGetWidth(jobs[11].img) == 64 &&
	                   CGImageGetHeight(jobs[11].img) == 24,
	           "FLAC prefers the front cover over an earlier back cover");
	check_that(jobs[12].img && CGImageGetWidth(jobs[12].img) == 24 &&
	                   CGImageGetHeight(jobs[12].img) == 64,
	           "embedded JPEG orientation survives the shared decoder");
	for (i = 0; i < TEST_LEN(jobs); i++)
		if (jobs[i].img)
			CGImageRelease(jobs[i].img);
}

static char watch_seen[PATH_MAX], watch_excl[PATH_MAX];
static int watch_saw_seen, watch_saw_excl;
static dispatch_semaphore_t watch_sem;

static void
test_watch_cb(ConstFSEventStreamRef st, void *ctx, size_t n, void *paths,
              const FSEventStreamEventFlags *fl,
              const FSEventStreamEventId *ids)
{
	char **list = (char **)paths, p[PATH_MAX];
	size_t i, l, el = strlen(watch_excl);
	(void)st, (void)ctx, (void)fl, (void)ids;
	for (i = 0; i < n; i++) {
		SN(p, "%s", list[i]);
		for (l = strlen(p); l > 1 && p[l - 1] == '/'; p[--l] = 0)
			;
		if (!strcmp(p, watch_excl) ||
		    (!strncmp(p, watch_excl, el) && p[el] == '/'))
			__atomic_store_n(&watch_saw_excl, 1, __ATOMIC_RELEASE);
		if (!strcmp(p, watch_seen) &&
		    !__atomic_exchange_n(&watch_saw_seen, 1, __ATOMIC_ACQ_REL))
			dispatch_semaphore_signal(watch_sem);
	}
}

static void
check_changed_keeps_reps(CGImageRef folder, const char *pic)
{
	static const char cdir[] = "/mkd-changed-regression";
	char *paths[1] = { (char *)cdir };
	struct entry *e;
	uint64_t gen_before;
	int kept, reset;

	check_section("changed() preserves cached reps while resetting state");
	pthread_mutex_lock(&lk);
	e = efind(cdir, 1);
	CHECK(e != NULL);
	e->reps[0] = CGImageRetain(folder);
	e->bytes = RBY(e->reps[0]);
	cbytes += e->bytes;
	e->rmask = 1u;
	e->done = 1u;
	e->queued = 2u;
	e->picked = 1;
	e->pick.files[0] = strdup(pic);
	CHECK(e->pick.files[0] != NULL);
	e->pick.count = 1;
	e->sig = strdup("stale-sig");
	CHECK(e->sig != NULL);
	e->gen = ++gen;
	gen_before = e->gen;
	pthread_mutex_unlock(&lk);

	__atomic_store_n(&enabled, 1, __ATOMIC_RELEASE);
	__atomic_store_n(&rpend, 1, __ATOMIC_RELAXED);
	changed(NULL, NULL, 1, paths, NULL, NULL);
	__atomic_store_n(&enabled, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&rpend, 0, __ATOMIC_RELAXED);

	pthread_mutex_lock(&lk);
	kept = e->reps[0] == folder && e->rmask == 1u;
	reset = e->done == 0 && e->picked == 0 && e->queued == 0 &&
	        e->sig == NULL && e->pick.count == 0 && e->gen > gen_before;
	pthread_mutex_unlock(&lk);

	check_that(kept, "changed() keeps existing reps and rmask intact");
	check_that(reset, "changed() resets done/picked/queued/sig and "
	                  "bumps gen");
}

static void
check_folder_watch_exclusions(void)
{
	char tmpl[PATH_MAX], wroot[PATH_MAX];
	char excl_file[PATH_MAX], seen_file[PATH_MAX];
	struct mkd_folder_watch w = { 0 };
	CFStringRef root_s, excl_s;
	CFArrayRef ex;
	dispatch_group_t dg;
	int started, saw_seen = 0;

	check_section("folder_watch_start with fl=0 and exclusion paths");
	snprintf(tmpl, sizeof(tmpl), "/private/tmp/mkd-fswatch-XXXXXX");
	CHECK(mkdtemp(tmpl) != NULL);
	CHECK(realpath(tmpl, wroot) != NULL);
	snprintf(watch_excl, sizeof(watch_excl), "%s/excluded", wroot);
	snprintf(watch_seen, sizeof(watch_seen), "%s/seen/sub", wroot);
	snprintf(excl_file, sizeof(excl_file), "%s/ignored.txt", watch_excl);
	snprintf(seen_file, sizeof(seen_file), "%s/hit.txt", watch_seen);
	test_mkdir_p(watch_excl);

	__atomic_store_n(&watch_saw_seen, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&watch_saw_excl, 0, __ATOMIC_RELAXED);
	watch_sem = dispatch_semaphore_create(0);
	CHECK(watch_sem != NULL);

	root_s = CFStringCreateWithCString(0, wroot, kCFStringEncodingUTF8);
	excl_s = CFStringCreateWithCString(0, watch_excl,
	                                   kCFStringEncodingUTF8);
	CHECK(root_s && excl_s);
	ex = CFArrayCreate(0, (const void **)&excl_s, 1,
	                   &kCFTypeArrayCallBacks);
	CHECK(ex != NULL);
	started = folder_watch_start(&w, root_s, test_watch_cb, 0.005, 0, ex);
	check_that(started && mkd_folder_watch_active(&w) &&
	                   folder_watch_start(&w, root_s, test_watch_cb, 0.005,
	                                      0, ex),
	           "folder_watch_start starts idempotently with exclusion "
	           "array");
	if (started) {
		int drained;

		test_write_text(excl_file, "excluded\n");
		test_write_text(seen_file, "visible\n");
		dispatch_semaphore_wait(
			watch_sem,
			dispatch_time(DISPATCH_TIME_NOW, 5LL * NSEC_PER_SEC));
		FSEventStreamFlushSync(w.stream);
		dg = dispatch_group_create();
		mkd_folder_watch_stop(&w, dg);
		mkd_folder_watch_stop(&w, NULL);
		drained = dispatch_group_wait(dg, DISPATCH_TIME_FOREVER) == 0;
		dispatch_release(dg);
		check_that(drained && w.stream == NULL && w.queue == NULL &&
		                   !mkd_folder_watch_active(&w),
		           "mkd_folder_watch_stop clears stream/queue and "
		           "drains dispatch group");
		saw_seen = __atomic_load_n(&watch_saw_seen, __ATOMIC_ACQUIRE);
		__atomic_store_n(&watch_saw_seen, 0, __ATOMIC_RELEASE);
		test_write_text(seen_file, "after-stop\n");
		check_that(__atomic_load_n(&watch_saw_seen,
		                           __ATOMIC_ACQUIRE) == 0,
		           "stopped folder watch delivers no further events");
	}
	mkd_rel((id)ex), mkd_rel((id)excl_s), mkd_rel((id)root_s);
	dispatch_release(watch_sem), watch_sem = NULL;
	test_rmtree(wroot);

	check_that(saw_seen == 1,
	           "same-process writes outside excluded dir are delivered");
	check_that(__atomic_load_n(&watch_saw_excl, __ATOMIC_ACQUIRE) == 0,
	           "writes inside excluded dir are ignored");
}

static void
check_sleep_pause(CGImageRef folder)
{
	char tmpl[PATH_MAX], wroot[PATH_MAX];
	CFStringRef root_s;
	struct entry *e;
	uint64_t g0;
	int active0, stopped, evicted, dark_asleep, woke_reset;

	check_section("Sleep/lock pause stops FSEvents and evicts cache");
	snprintf(tmpl, sizeof(tmpl), "/private/tmp/mkd-fpsleep-XXXXXX");
	CHECK(mkdtemp(tmpl) != NULL);
	CHECK(realpath(tmpl, wroot) != NULL);
	root_s = CFStringCreateWithCString(0, wroot, kCFStringEncodingUTF8);
	CHECK(root_s != NULL);

	pthread_mutex_lock(&lk);
	e = efind(wroot, 1);
	CHECK(e != NULL);
	e->reps[0] = CGImageRetain(folder);
	e->rmask = 1u;
	e->done = 1u;
	e->picked = 1;
	e->bytes = RBY(folder);
	cbytes += e->bytes;
	e->gen = ++gen;
	g0 = e->gen;
	pthread_mutex_unlock(&lk);

	__atomic_store_n(&enabled, 1, __ATOMIC_RELEASE);
	__atomic_store_n(&rpend, 1, __ATOMIC_RELAXED);
	pthread_mutex_lock(&watch_lk);
	active0 = folder_watch_start(&fwatch, root_s, changed, 0.5, 0, NULL);
	pthread_mutex_unlock(&watch_lk);
	CHECK(active0 && mkd_folder_watch_active(&fwatch));

	fp_sleep_set(FP_SLEEP_SYS, 1);
	stopped =
		!mkd_folder_watch_active(&fwatch) &&
		__atomic_load_n(&sleep_mask, __ATOMIC_ACQUIRE) == FP_SLEEP_SYS;
	pthread_mutex_lock(&lk);
	evicted = e->rmask == 0 && e->reps[0] == NULL && cbytes == 0;
	pthread_mutex_unlock(&lk);

	/* DarkWake while screen is locked keeps FSEvents stopped. */
	fp_sleep_set(FP_SLEEP_LOCK, 1);
	fp_sleep_set(FP_SLEEP_SYS, 0);
	dark_asleep = __atomic_load_n(&sleep_mask, __ATOMIC_ACQUIRE) ==
	                      FP_SLEEP_LOCK &&
	              !mkd_folder_watch_active(&fwatch);

	/* Full unlock wakes and invalidates entry generation for re-render. */
	fp_sleep_set(FP_SLEEP_LOCK, 0);
	dispatch_group_wait(wg, DISPATCH_TIME_FOREVER);
	pthread_mutex_lock(&lk);
	woke_reset = __atomic_load_n(&sleep_mask, __ATOMIC_ACQUIRE) == 0 &&
	             !e->picked && !e->done && e->gen > g0;
	pthread_mutex_unlock(&lk);

	__atomic_store_n(&enabled, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&rpend, 0, __ATOMIC_RELAXED);
	pthread_mutex_lock(&watch_lk);
	mkd_folder_watch_stop(&fwatch, wg);
	pthread_mutex_unlock(&watch_lk);
	dispatch_group_wait(wg, DISPATCH_TIME_FOREVER);
	mkd_rel((id)root_s);
	test_rmtree(wroot);

	check_that(stopped && evicted,
	           "sleep stops FSEventStream and evicts cached preview reps");
	check_that(dark_asleep,
	           "DarkWake while locked keeps FSEventStream paused");
	check_that(woke_reset,
	           "unlock clears sleep_mask and resets stale entries");
}

static id
test_bag_imp(id s, SEL c, id d)
{
	(void)s, (void)c, (void)d;
	return nil;
}

static void
check_bag_class_tracking(void)
{
	Class base, bag, c1, c2;
	id set;
	int i, ok_mig = 1, ok_rst = 1;

	check_section("Bag class tracking");

	base = objc_getClass("NSObject");
	bag = objc_allocateClassPair(base, "MKDTestBagBase", 0);
	CHECK(bag != Nil);
	for (i = 0; i < 2; i++)
		CHECK(class_addMethod(bag, sel_registerName(psels[i]),
		                      (IMP)test_bag_imp, "@24@0:8@16"));
	objc_registerClassPair(bag);

	c1 = objc_allocateClassPair(bag, "MKDFolderPreviewIcon_test1", 0);
	c2 = objc_allocateClassPair(bag, "MKDFolderPreviewIcon_test2", 0);
	CHECK(c1 != Nil && c2 != Nil);
	objc_registerClassPair(c1);
	objc_registerClassPair(c2);

	bag_reg(bag, c1);
	bag_reg(bag, c2);
	set = objc_getAssociatedObject(
		(id)bag, sel_registerName("mkd.folderPreview.classes"));
	check_that(set && mkd_has(set, (id)c1) && mkd_has(set, (id)c2),
	           "registered subclasses are tracked on the bag class");

	CHECK(bag_upd(c1, bag, (IMP)preview_image, 0));
	CHECK(bag_upd(c1, bag, 0, 0));
	CHECK(bag_upd(c2, bag, (IMP)preview_image, 0));
	CHECK(bag_upd(c2, bag, (IMP)migrated, 1));
	for (i = 0; i < 2; i++) {
		Method m1 = class_getInstanceMethod(
			c1, sel_registerName(psels[i]));
		Method m2 = class_getInstanceMethod(
			c2, sel_registerName(psels[i]));
		if (!m1 || method_getImplementation(m1) != (IMP)migrated ||
		    !m2 || method_getImplementation(m2) != (IMP)preview_image)
			ok_mig = 0;
	}
	check_that(ok_mig, "reload migrates prior subclasses without "
	                   "touching the active subclass");

	CHECK(bag_upd(0, bag, 0, 1));
	CHECK(bag_upd(c2, bag, 0, 0));
	for (i = 0; i < 2; i++) {
		Method m1 = class_getInstanceMethod(
			c1, sel_registerName(psels[i]));
		Method m2 = class_getInstanceMethod(
			c2, sel_registerName(psels[i]));
		if (!m1 || method_getImplementation(m1) != (IMP)test_bag_imp ||
		    !m2 || method_getImplementation(m2) != (IMP)test_bag_imp)
			ok_rst = 0;
	}
	check_that(ok_rst, "restore reverts both migrated and active "
	                   "subclasses to the bag IMP");
	objc_setAssociatedObject(
		(id)bag, sel_registerName("mkd.folderPreview.classes"), nil,
		OBJC_ASSOCIATION_RETAIN);
}

static void
check_corners_opaque(CGImageRef folder)
{
	static const size_t corners[4] = { 0, 3 * 4, 3 * 16, 3 * 16 + 3 * 4 };
	unsigned char px[4 * 4 * 4];
	unsigned mask, c;
	int all_ok = 1, edge_ok = 1;

	check_section("4-corner opacity inspection");
	check_that(!corners_opaque(folder),
	           "transparent-corner folder PNG is not opaque");
	for (mask = 0; mask < 16; mask++) {
		CGContextRef ctx;
		CGImageRef img;

		memset(px, 255, sizeof(px));
		for (c = 0; c < 4; c++) {
			unsigned char v = (mask & (1u << c)) ? 255 : 0;

			memset(px + corners[c], v, 4);
		}
		ctx = mkd_image_rgba_ctx(px, 4, 4);
		CHECK(ctx != NULL);
		img = CGBitmapContextCreateImage(ctx);
		CGContextRelease(ctx);
		CHECK(img != NULL);
		if (corners_opaque(img) != (mask == 15u))
			all_ok = 0;
		CGImageRelease(img);
	}
	check_that(all_ok,
	           "exhaustive 16-mask corner-alpha check matches mask == 15");
	for (c = 0; c < 4; c++) {
		CGContextRef ctx;
		CGImageRef img;

		memset(px, 255, sizeof(px));
		memset(px + corners[c], 254, 4);
		ctx = mkd_image_rgba_ctx(px, 4, 4);
		CHECK(ctx != NULL);
		img = CGBitmapContextCreateImage(ctx);
		CGContextRelease(ctx);
		CHECK(img != NULL);
		if (corners_opaque(img))
			edge_ok = 0;
		CGImageRelease(img);
	}
	check_that(edge_ok, "alpha=254 on any single corner is not opaque");
}

int
main(void)
{
	void *pool = objc_autoreleasePoolPush();
	char tmp[PATH_MAX], tree[PATH_MAX], outside[PATH_MAX], pic[PATH_MAX],
		big[PATH_MAX];
	char real_pic[PATH_MAX], link[PATH_MAX], note[PATH_MAX],
		cache_dir[PATH_MAX];
	CGImageRef folder, image, first, second;
	uint64_t names = 0;
	struct pick pick;
	unsigned png, png2, check_png;
	int reused, has_png = 0, idx;
	unsigned u;
	size_t occupied = 0;
	const char *fdir;

	CHECK(dlopen("/System/Library/PrivateFrameworks/"
	             "IconServices.framework/IconServices",
	             RTLD_NOW));
	CHECK(dlopen("/System/Library/Frameworks/AppKit.framework/AppKit",
	             RTLD_NOW));
	test_mkdtemp(tmp, sizeof(tmp), "mkd-preview");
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
	folder = mkd_image_load("build/assets/icons/places/folder/256.png");
	CHECK(folder != NULL);

	snprintf(cache_dir, sizeof(cache_dir),
	         "%s/Library/Caches/makde/thumbnails", tmp);
	check_section("Picking (pic.png, big.png > 5 MiB, link.png -> "
	              "outside, note.txt)");
	pick = choose_files(tree, 0, &names);
	check_that(has_pick(&pick, "pic.png") && has_pick(&pick, "big.png"),
	           "both pictures are picked; there is no size cap");
	check_that(!has_pick(&pick, "link.png"), "symlinks are skipped");
	check_that(pick.real == 2 && has_pick(&pick, "note.txt") &&
	                   pick.count == 3,
	           "two thumbnails; note.txt fills a tile with its icon");
	check_that(names == dir_names_hash(tree),
	           "single-pass directory name hash matches dir_names_hash");
	check_that(count_regular_files(cache_dir) == 0,
	           "choose_files defers thumbnailing until render_preview");

	check_section("Rendering");
	image = render_preview(&pick, folder, 256);
	check_that(image && CGImageGetWidth(image) == 256 &&
	                   CGImageGetHeight(image) == 256,
	           "a 256 px preview is 256 x 256");
	check_that(count_regular_files(cache_dir) > 0,
	           "render_preview writes thumbnails once at render time");
	if (image)
		CGImageRelease(image);
	pick_free(&pick);

	check_section("Thumbnail disk cache under "
	              "HOME/Library/Caches/makde/thumbnails");
	first = thumbnail(pic, 128);
	check_that(first && count_regular_files(cache_dir) > 0,
	           "the first thumbnail() writes a cache file");
	second = thumbnail(pic, 128);
	check_that(second != NULL, "the second thumbnail() is served");
	if (first)
		CGImageRelease(first);
	if (second)
		CGImageRelease(second);

	check_section("Previewable types");
	png = ext_kind(".png");
	png2 = ext_kind(".png");
	reused = (png & EK_PREV) != 0 && png == png2;
	for (u = 0; u < 256; u++) {
		char ext[32];
		snprintf(ext, sizeof(ext), ".mkd-extension-%u", u);
		(void)ext_kind(ext);
	}
	check_png = ext_kind(".png");
	reused &= (check_png == png);
	pthread_mutex_lock(&uti_lock);
	for (idx = 0; idx < UTI_CAP; idx++) {
		if (!uti_cache[idx].occupied)
			continue;
		occupied++;
		if (!strcmp(uti_cache[idx].ext, ".png"))
			has_png = 1;
	}
	pthread_mutex_unlock(&uti_lock);
	check_that(reused && has_png, "frequently used file types stay cached "
	                              "under extension pressure");
	check_that(occupied > 0 && occupied <= UTI_CAP,
	           "distinct extensions cannot grow the type cache beyond its "
	           "bound");
	check_that(is_previewable(pic) && !is_previewable(note),
	           "pictures yes, text no");
	check_that(is_previewable("clip.mkv") &&
	                   ext_in_video_list(file_ext("clip.mkv")),
	           "videos without a registered type are previewable");

	check_bag_class_tracking();
	check_corners_opaque(folder);
	check_changed_keeps_reps(folder, pic);
	check_folder_watch_exclusions();
	check_sleep_pause(folder);

	fdir = getenv("MKD_PREVIEW_FIXTURES_DIR");
	if (fdir && !*fdir)
		fdir = NULL;
	if (all_ffmpeg_fixtures_cached(fdir) ||
	    access("/opt/homebrew/bin/ffmpeg", X_OK) == 0)
		check_ffmpeg_fixtures(tmp, fdir);
	CGImageRelease(folder);
	objc_autoreleasePoolPop(pool);
	test_rmtree(tmp);
	return check_finish("Folder preview");
}
