#include <limits.h>
#include <string.h>
#include "call.h"
CFMessagePortRef
mkd_dock_port(const char *nm)
{
	CFStringRef s =
		CFStringCreateWithCString(0, nm, kCFStringEncodingUTF8);
	CFMessagePortRef p = s ? CFMessagePortCreateRemote(0, s) : 0;
	return s ? (CFRelease(s), p) : p;
}
static SInt32
dock_send_raw(CFMessagePortRef pt, int ac, const char *const *av,
              double send_to, double recv_to, CFDataRef *rep_out)
{
	CFMutableDataRef rq;
	UInt8 *nx;
	size_t len = 0, n;
	SInt32 rc;
	int i;
	*rep_out = 0;
	for (i = 0; i < ac; i++, len += n + 1)
		if ((n = strlen(av[i])) >= LONG_MAX ||
		    len > (size_t)LONG_MAX - n - 1)
			return kCFMessagePortTransportError;
	if (!(rq = CFDataCreateMutable(0, (CFIndex)len)))
		return kCFMessagePortTransportError;
	CFDataSetLength(rq, (CFIndex)len);
	nx = CFDataGetMutableBytePtr(rq);
	for (i = 0; i < ac; i++) {
		n = strlen(av[i]) + 1;
		memcpy(nx, av[i], n);
		nx += n;
	}
	rc = CFMessagePortSendRequest(pt, 0, rq, send_to, recv_to,
	                              kCFRunLoopDefaultMode, rep_out);
	CFRelease(rq);
	return rc;
}
int
mkd_dock_send(CFMessagePortRef pt, int ac, char *const *av, FILE *out)
{
	CFDataRef rep = 0;
	const UInt8 *by;
	CFIndex cnt;
	SInt32 rc;
	double recv_to;
	int st;
	recv_to = ac == 1 && (!strcmp(av[0], "ping") ||
	                      !strcmp(av[0], "release")) ?
	                  3.0 :
	                  60.0;
	rc = dock_send_raw(pt, ac, (const char *const *)av, 5.0, recv_to,
	                   &rep);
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
int
mkd_dock_send_buf(CFMessagePortRef pt, int ac, const char *const *av,
                  double send_to, double recv_to, char *rep, size_t rep_cap,
                  int *status_out)
{
	CFDataRef rd = 0;
	const UInt8 *by;
	CFIndex g;
	SInt32 rc;
	size_t cp;
	if (status_out)
		*status_out = 1;
	rc = dock_send_raw(pt, ac, av, send_to, recv_to, &rd);
	if (rc != kCFMessagePortSuccess || !rd ||
	    (g = CFDataGetLength(rd)) < 1) {
		if (rd)
			CFRelease(rd);
		return rc == kCFMessagePortIsInvalid ? 3 : 1;
	}
	by = CFDataGetBytePtr(rd);
	if (status_out)
		*status_out = by[0] ? 1 : 0;
	if (rep && rep_cap) {
		cp = (size_t)(g - 1) >= rep_cap ? rep_cap - 1 :
		                                  (size_t)(g - 1);
		memcpy(rep, by + 1, cp);
		rep[cp] = '\0';
	}
	CFRelease(rd);
	return 0;
}
