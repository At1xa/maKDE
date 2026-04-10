#ifndef MAK4_FINDER_WATCH_H
#define MAK4_FINDER_WATCH_H

#include <CoreServices/CoreServices.h>
#include <dispatch/dispatch.h>

#ifdef __cplusplus
extern "C" {
#endif

struct mak4_folder_watch {
	FSEventStreamRef stream;
	dispatch_queue_t queue;
};

int mak4_folder_watch_active(const struct mak4_folder_watch *watch);
int mak4_folder_watch_start(struct mak4_folder_watch *watch, CFStringRef path,
    FSEventStreamCallback callback);
void mak4_folder_watch_stop(struct mak4_folder_watch *watch,
    dispatch_group_t drain);

#ifdef __cplusplus
}
#endif

#endif
