/* Global Menu model, view, AX, sources, session, input. Main-thread only. */
struct mak4_menu_source {
	uint32_t id;
	char key[96];
	CGRect screen, slot;
	double popup, spacing;
};
struct mak4_menu_sources {
	struct mak4_menu_source *v;
	size_t n;
	uint32_t next;
};
struct Mak4MenuEntry {
	OBJ(NSMenuItem) item;
	OBJ(NSObject) source;
	OBJ(NSString) title;
	CGRect rect;
};
struct Mak4MenuModel {
	struct Mak4MenuEntry *entries;
	unsigned long count;
};
struct Mak4MenuViewCalls {
	void (*changed)(void);
	void (*observer)(int);
	int (*selected)(ARG(NSView), long);
	CGRect (*slot)(ARG(NSView));
	void (*press)(ARG(NSView), long, double);
	void (*open)(ARG(NSView), long);
	int (*cancel)(ARG(NSView), long);
};
struct Mak4MenuView {
	OBJ(NSObject) entries;
	OBJ(NSArray) elements;
	CGRect screenFrame;
	uint32_t source;
	BOOL attached;
	const struct Mak4MenuViewCalls *calls;
};
struct Mak4MenuSessionCalls {
	void (*track)(ARG(NSView), long);
	void (*publish)(void);
	void (*cancel)(ARG(NSMenu));
};
struct Mak4MenuSession {
	OBJ(NSView) view;
	OBJ(NSView) pendingView;
	OBJ(NSMenu) menu;
	OBJ(NSMenu) sourceMenu;
	OBJ(NSObject) popup;
	OBJ(NSObject) tracker;
	void *closedView;
	long index, pending, closedIndex;
	double openedAt, closedAt;
	int woken;
	const struct Mak4MenuSessionCalls *calls;
};
struct Mak4MenuInput {
	OBJ(NSArray) views;
	OBJ(NSObject) model;
	const struct mak4_menu_sources *sources;
	double height;
	int floating;
	int bottom;
};
#ifdef __OBJC__
@interface NSView (Mak4MenuViewAPI)
- (void)adopt:(NSObject *)model;
- (void)detach;
- (void)openIndex:(NSInteger)index;
@end
#endif
extern ptrdiff_t mak4_menu_model_offset, mak4_menu_view_offset;
extern struct Mak4MenuSession mak4_menu_session;
extern const struct Mak4NativeEventCalls mak4_menu_input_events;
extern void (*mak4_menu_input_read)(struct Mak4MenuInput *);
#define mak4_menu_model_data(m)                          \
        ((const struct Mak4MenuModel *)((char *)PTR(m) + \
                                        mak4_menu_model_offset))
#define mak4_menu_view_data(v) \
        ((struct Mak4MenuView *)((char *)PTR(v) + mak4_menu_view_offset))
#define mak4_menu_model_count(m) ((m) ? mak4_menu_model_data(m)->count : 0UL)
#define mak4_menu_model_entry(m, i)                     \
        ((i) < mak4_menu_model_count(m) ?               \
                 &mak4_menu_model_data(m)->entries[i] : \
                 0)
#define mak4_menu_defer(...)                                              \
        (CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, \
                               __VA_ARGS__),                              \
         CFRunLoopWakeUp(CFRunLoopGetMain()))
#define mak4_menu_session_dispose(v)                                          \
        (mak4_menu_session.view == (v) && (v) ? mak4_menu_session_cancel(0) : \
                                                (void)0)
#define mak4_menu_input_configure(r) (mak4_menu_input_read = (r))
#define mak4_menu_session_press(v, i, t, c)              \
        (mak4_menu_session_selected((v), (i)) ?          \
                 mak4_menu_session_cancel(1) :           \
         !mak4_menu_session_closed((v), (i), (t)) ?      \
                 mak4_menu_session_open((v), (i), (c)) : \
                 (void)0)
id mak4_menu_model_create(id, id (*)(OBJ(NSMenuItem), int), id, double,
                          double);
id mak4_menu_view_create(CGRect, const struct Mak4MenuViewCalls *);
int mak4_menu_model_clear(void);
void mak4_menu_session_open(id, long, const struct Mak4MenuSessionCalls *);
void mak4_menu_session_cancel(int);
int mak4_menu_session_selected(id, long);
int mak4_menu_session_closed(id, long, double);
void mak4_menu_session_present(id, id, id);
void mak4_menu_session_track(id);
void mak4_menu_session_set_state(void (*)(int, size_t, void *), void *);
void mak4_menu_session_teardown(void);
int mak4_menu_session_ready(void);
