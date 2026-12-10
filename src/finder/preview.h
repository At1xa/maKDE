struct mak4_folder_watch {
	FSEventStreamRef stream;
	dispatch_queue_t queue;
};
int mak4_folder_watch_active(const struct mak4_folder_watch *w);
int mak4_folder_watch_start(struct mak4_folder_watch *w, CFStringRef p,
                            FSEventStreamCallback cb);
void mak4_folder_watch_stop(struct mak4_folder_watch *w, dispatch_group_t d);
int mak4_folder_factory_install(id (*cb)(id, id), dispatch_group_t g);
int mak4_folder_factory_active(void);
int mak4_folder_factory_generic(id ic);
int mak4_folder_factory_attached(void);
void mak4_folder_factory_restore(void);
