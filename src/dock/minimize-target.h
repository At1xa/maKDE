/* Requires CoreFoundation/CoreFoundation.h, CoreGraphics/CoreGraphics.h,
 * objc/objc.h. */
struct MkdMinimizeTarget {
	uint32_t psn[2];
	CGRect icon, screen;
};
struct MkdMinimizeQuery {
	uint32_t psn[2];
	CGRect bounds;
};
int mkd_minimize_start(id bar, const char **error);
int mkd_minimize_start_for(id bar, CFStringRef host_name, const char **error);
int mkd_minimize_stop(void);
int mkd_minimize_active(void);
unsigned mkd_minimize_pending(void);
unsigned mkd_minimize_service(void);
const char *mkd_minimize_status(void);
