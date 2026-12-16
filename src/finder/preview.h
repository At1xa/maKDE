struct mkd_folder_watch {
	FSEventStreamRef stream;
	dispatch_queue_t queue;
};
int mkd_folder_watch_active(const struct mkd_folder_watch *w);
void mkd_folder_watch_stop(struct mkd_folder_watch *w, dispatch_group_t d);
int mkd_folder_factory_install(id (*cb)(id, id), dispatch_group_t g);
int mkd_folder_factory_active(void);
int mkd_folder_factory_generic(id ic);
int mkd_folder_factory_attached(void);
void mkd_folder_factory_restore(void);
