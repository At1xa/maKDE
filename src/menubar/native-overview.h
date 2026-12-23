/* Requires ApplicationServices/ApplicationServices.h and sys/types.h. */
struct mkd_overview {
	AXObserverRef observer;
	AXUIElementRef application;
	pid_t pid;
	int showing;
	unsigned int generation;
	void (^changed)(int);
	void (*probe_submit)(void (^)(void));
};
#define mkd_overview_active(o) ((o) ? (o)->showing : 0)
#define mkd_overview_start(o, s, ...)                         \
        ((o) ? (mkd_assign_block(&(o)->changed, __VA_ARGS__), \
                mkd_overview_refresh((o), (s))) :             \
               (void)0)
void mkd_overview_refresh(struct mkd_overview *, int);
void mkd_overview_reattach(struct mkd_overview *, int);
void mkd_overview_pause(struct mkd_overview *);
void mkd_overview_stop(struct mkd_overview *);
