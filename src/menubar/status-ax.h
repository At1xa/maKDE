/* Requires CoreGraphics, objc/runtime.h, stdint.h and objc.h. */
struct mak4_status_input {
	uint64_t identity;
	unsigned long type, flags;
	CGPoint point;
	double time;
	CGFloat deltaY, deltaX;
	long clicks, button;
	unsigned keycode;
	int hasflags;
	const char *charshex;
};

int mak4_status_input_parse(const char *text, struct mak4_status_input *out);
id mak4_status_accessibility(id view, int menu);
id mak4_status_accessibility_request(const char *request);
int mak4_status_accessibility_request_context(id view, int menu, id request,
                                              long window,
                                              void (^set_event)(ARG(NSEvent)),
                                              BOOL (^present)(void));
int mak4_status_navigate(id root, unsigned long type, unsigned keycode,
                         unsigned long flags, long window,
                         void (^set_event)(ARG(NSEvent)));
