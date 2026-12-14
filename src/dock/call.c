#include <limits.h>
#include <string.h>
#include "call.h"
CFMessagePortRef
mak4_dock_port(const char *nm)
{
	CFStringRef s =
		CFStringCreateWithCString(0, nm, kCFStringEncodingUTF8);
	CFMessagePortRef p = s ? CFMessagePortCreateRemote(0, s) : 0;
	if (s && !p)
		p = CFMessagePortCreateRemote(0, s);
	return s ? (CFRelease(s), p) : p;
}
int
mak4_dock_send(CFMessagePortRef pt, int ac, char *const *av, FILE *out)
{
	CFMutableDataRef rq;
	CFDataRef rep = 0;
	const UInt8 *by;
	UInt8 *nx;
	size_t len = 0, n;
	CFIndex cnt;
	SInt32 rc;
	int i, st;
	for (i = 0; i < ac; i++, len += n + 1)
		if ((n = strlen(av[i])) >= LONG_MAX ||
		    len > (size_t)LONG_MAX - n - 1)
			return 1;
	if (!(rq = CFDataCreateMutable(0, (CFIndex)len)))
		return 1;
	CFDataSetLength(rq, (CFIndex)len);
	nx = CFDataGetMutableBytePtr(rq);
	for (i = 0; i < ac; i++) {
		n = strlen(av[i]) + 1;
		memcpy(nx, av[i], n);
		nx += n;
	}
	rc = CFMessagePortSendRequest(pt, 0, rq, 5,
	                              ac == 1 && (!strcmp(av[0], "ping") ||
	                                          !strcmp(av[0], "release")) ?
	                                      3 :
	                                      60,
	                              kCFRunLoopDefaultMode, &rep);
	CFRelease(rq);
	if (rc != kCFMessagePortSuccess || !rep || CFDataGetLength(rep) < 1) {
		if (out)
			fprintf(stderr, "dock-call: no reply (%d)\n", rc);
		if (rep)
			CFRelease(rep);
		return rc == kCFMessagePortIsInvalid ? 3 : 1;
	}
	by = CFDataGetBytePtr(rep);
	cnt = CFDataGetLength(rep) - 1;
	st = by[0] ? 1 : 0;
	if (out && (fwrite(by + 1, 1, (size_t)cnt, out) != (size_t)cnt ||
	            fflush(out) == EOF))
		st = 1;
	CFRelease(rep);
	return st;
}
