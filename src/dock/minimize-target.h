/*
 * Requires CoreFoundation/CoreFoundation.h, CoreGraphics/CoreGraphics.h and
 * objc/objc.h.
 */
struct Mak4MinimizeTarget {
	uint32_t psn[2];
	CGRect icon;
	CGRect screen;
};
struct Mak4MinimizeQuery {
	uint32_t psn[2];
	CGRect bounds;
};

int mak4_minimize_start(id bar, const char **error);
int mak4_minimize_start_for(id bar, CFStringRef host_name, const char **error);
int mak4_minimize_stop(void);
int mak4_minimize_active(void);
unsigned mak4_minimize_pending(void);
unsigned mak4_minimize_service(void);
const char *mak4_minimize_status(void);
