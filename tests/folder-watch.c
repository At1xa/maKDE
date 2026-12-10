#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreServices/CoreServices.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#include "../src/finder/preview.h"
#include "helpers.h"

static unsigned events = 0;

static void
changed(ConstFSEventStreamRef stream, void *info, size_t count, void *paths,
        const FSEventStreamEventFlags *flags, const FSEventStreamEventId *ids)
{
	(void)stream;
	(void)info;
	(void)paths;
	(void)flags;
	(void)ids;
	__atomic_fetch_add(&events, (unsigned)count, __ATOMIC_RELAXED);
}

static double
now_sec(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

int
main(void)
{
	char directory[PATH_MAX];
	CFStringRef path;
	struct mak4_folder_watch watch = { 0 };
	int delivered = 1, stopped = 1;
	unsigned cycle, before;
	char rel[64], text[16];
	double deadline;

	test_mkdtemp(directory, sizeof(directory), "mak4-folder-watch");
	path = CFStringCreateWithCString(NULL, directory,
	                                 kCFStringEncodingUTF8);
	for (cycle = 0; cycle < 3; cycle++) {
		if (!mak4_folder_watch_start(&watch, path, changed)) {
			delivered = 0;
			break;
		}
		if (!mak4_folder_watch_active(&watch) ||
		    !mak4_folder_watch_start(&watch, path, changed))
			delivered = 0;
		before = __atomic_load_n(&events, __ATOMIC_ACQUIRE);
		snprintf(rel, sizeof(rel), "active-%u", cycle);
		snprintf(text, sizeof(text), "%u", cycle);
		test_write_textf(directory, rel, text);
		deadline = now_sec() + 3.0;
		while (__atomic_load_n(&events, __ATOMIC_ACQUIRE) == before &&
		       now_sec() < deadline)
			usleep(10000);
		if (__atomic_load_n(&events, __ATOMIC_ACQUIRE) <= before)
			delivered = 0;
		mak4_folder_watch_stop(&watch, NULL);
		mak4_folder_watch_stop(&watch, NULL);
		if (mak4_folder_watch_active(&watch))
			stopped = 0;
		usleep(350000);
		before = __atomic_load_n(&events, __ATOMIC_ACQUIRE);
		snprintf(rel, sizeof(rel), "inactive-%u", cycle);
		test_write_textf(directory, rel, text);
		usleep(500000);
		if (__atomic_load_n(&events, __ATOMIC_ACQUIRE) != before)
			stopped = 0;
	}
	mak4_folder_watch_stop(&watch, NULL);
	CFRelease(path);
	test_rmtree(directory);
	check_that(delivered, "Folder event watching starts, delivers changes "
	                      "and restarts without duplicate subscriptions");
	check_that(stopped,
	           "Stopped folder watchers release their "
	           "subscription and receive no disk-change callbacks");
	return check_finish("Folder event lifecycle");
}
