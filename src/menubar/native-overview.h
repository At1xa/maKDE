/* Requires ApplicationServices/ApplicationServices.h and sys/types.h. */
struct mak4_overview {
	AXObserverRef observer;
	AXUIElementRef application;
	pid_t pid;
	int showing;
	unsigned int generation;
	void (^changed)(int);
};
#define mak4_overview_active(o) ((o) ? (o)->showing : 0)
#define mak4_overview_start(o, s, ...)                         \
        ((o) ? (mak4_assign_block(&(o)->changed, __VA_ARGS__), \
                mak4_overview_refresh((o), (s))) :             \
               (void)0)
void mak4_overview_refresh(struct mak4_overview *, int);
void mak4_overview_stop(struct mak4_overview *);
