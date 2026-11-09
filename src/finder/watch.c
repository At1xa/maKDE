#include <stdlib.h>

#include "watch.h"

int
mak4_folder_watch_active(const struct mak4_folder_watch *watch)
{
	return watch->stream != NULL;
}

int
mak4_folder_watch_start(struct mak4_folder_watch *watch, CFStringRef path,
    FSEventStreamCallback callback)
{
	const void *value = path;
	CFArrayRef paths;

	if (watch->stream)
		return 1;
	paths = CFArrayCreate(NULL, &value, 1, &kCFTypeArrayCallBacks);
	watch->stream = FSEventStreamCreate(NULL, callback, NULL, paths,
	    kFSEventStreamEventIdSinceNow, 0.3, kFSEventStreamCreateFlagNone);
	CFRelease(paths);
	if (!watch->stream)
		return 0;
	watch->queue = dispatch_queue_create("org.mak4.folderpreview.watch", NULL);
	FSEventStreamSetDispatchQueue(watch->stream, watch->queue);
	if (!FSEventStreamStart(watch->stream)) {
		mak4_folder_watch_stop(watch, NULL);
		return 0;
	}
	return 1;
}

void
mak4_folder_watch_stop(struct mak4_folder_watch *watch, dispatch_group_t drain)
{
	if (watch->stream) {
		FSEventStreamStop(watch->stream);
		FSEventStreamInvalidate(watch->stream);
		FSEventStreamRelease(watch->stream);
		watch->stream = NULL;
	}
	if (watch->queue && drain)
		dispatch_group_async_f(drain, watch->queue, NULL,
		    (dispatch_function_t)free);
	if (watch->queue) {
		dispatch_release(watch->queue);
		watch->queue = NULL;
	}
}
