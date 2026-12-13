#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <limits.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../objc.h"
#include "menubar-ipc.h"
#include "remote.h"

#define PC_CAP 32
static pthread_mutex_t pc_lk = PTHREAD_MUTEX_INITIALIZER;
static struct {
	CFStringRef name;
	CFMessagePortRef port;
	uint64_t used;
} pc[PC_CAP];
static uint64_t pc_clk;
static CFStringRef own_pt;
static pid_t own_pid;

static CFMessagePortRef
port_get(CFStringRef nm)
{
	size_t i, slot = PC_CAP, old = PC_CAP;
	CFMessagePortRef pt;
	CFStringRef cp;
	if (!nm)
		return NULL;
	pthread_mutex_lock(&pc_lk);
	for (i = 0; i < PC_CAP; i++) {
		if (!pc[i].name) {
			if (slot == PC_CAP)
				slot = i;
			continue;
		}
		if (CFEqual(pc[i].name, nm)) {
			if (CFMessagePortIsValid(pc[i].port)) {
				pc[i].used = ++pc_clk;
				pt = (CFMessagePortRef)CFRetain(pc[i].port);
				return pthread_mutex_unlock(&pc_lk), pt;
			}
			CFRelease(pc[i].name);
			CFMessagePortInvalidate(pc[i].port);
			CFRelease(pc[i].port);
			pc[i].name = NULL, pc[i].port = NULL;
			slot = i;
			break;
		}
		if (old == PC_CAP || pc[i].used < pc[old].used)
			old = i;
	}
	pthread_mutex_unlock(&pc_lk);
	if (!(pt = CFMessagePortCreateRemote(NULL, nm)))
		return NULL;
	cp = CFStringCreateCopy(NULL, nm);
	if (!cp)
		return pt;
	pthread_mutex_lock(&pc_lk);
	slot = PC_CAP, old = PC_CAP;
	for (i = 0; i < PC_CAP; i++) {
		if (pc[i].name && CFEqual(pc[i].name, cp)) {
			if (CFMessagePortIsValid(pc[i].port)) {
				CFMessagePortRef ex =
					(CFMessagePortRef)CFRetain(pc[i].port);
				pc[i].used = ++pc_clk;
				pthread_mutex_unlock(&pc_lk);
				CFRelease(cp), CFRelease(pt);
				return ex;
			}
			CFRelease(pc[i].name);
			CFMessagePortInvalidate(pc[i].port);
			CFRelease(pc[i].port);
			pc[i].name = NULL, pc[i].port = NULL;
			slot = i;
			break;
		}
		if (!pc[i].name && slot == PC_CAP)
			slot = i;
		else if (pc[i].name &&
		         (old == PC_CAP || pc[i].used < pc[old].used))
			old = i;
	}
	if (slot == PC_CAP) {
		slot = old;
		CFRelease(pc[slot].name);
		CFMessagePortInvalidate(pc[slot].port);
		CFRelease(pc[slot].port);
	}
	pc[slot].name = cp;
	pc[slot].port = (CFMessagePortRef)CFRetain(pt);
	pc[slot].used = ++pc_clk;
	pthread_mutex_unlock(&pc_lk);
	return pt;
}

static void
port_drop(CFStringRef nm, CFMessagePortRef bad)
{
	size_t i;
	if (!nm || !bad)
		return;
	pthread_mutex_lock(&pc_lk);
	for (i = 0; i < PC_CAP; i++)
		if (pc[i].name && CFEqual(pc[i].name, nm) &&
		    pc[i].port == bad) {
			CFRelease(pc[i].name);
			CFMessagePortInvalidate(pc[i].port);
			CFRelease(pc[i].port);
			pc[i].name = NULL, pc[i].port = NULL;
			break;
		}
	pthread_mutex_unlock(&pc_lk);
}

__attribute__((destructor)) static void
port_cache_fini(void)
{
	size_t i;
	pthread_mutex_lock(&pc_lk);
	for (i = 0; i < PC_CAP; i++) {
		if (pc[i].name)
			CFRelease(pc[i].name), pc[i].name = NULL;
		if (pc[i].port)
			CFRelease(pc[i].port), pc[i].port = NULL;
	}
	if (own_pt)
		CFRelease(own_pt), own_pt = NULL, own_pid = 0;
	pthread_mutex_unlock(&pc_lk);
}

#define U8D(o) MSG1(id, (o), "dataUsingEncoding:", unsigned long, 4)
#define JS(s, o)                                                           \
        MSG3(id, CLS("NSJSONSerialization"), s, id, (o), unsigned long, 0, \
             id *, NULL)

CFStringRef
mak4_control_name(const char *p, int pid)
{
	const char *s;
	CFStringRef t, nm;
	size_t n;
	if (!p || pid <= 0)
		return NULL;
	s = (s = strrchr(p, '/')) ? s + 1 : p, n = strlen(s);
	if (n > 6 && !strcmp(s + n - 6, ".dylib"))
		n -= 6;
	if (!n || n > INT_MAX ||
	    !(t = CFStringCreateWithBytes(NULL, (const UInt8 *)s, (CFIndex)n,
	                                  kCFStringEncodingUTF8, 0)))
		return NULL;
	nm = CFStringCreateWithFormat(NULL, NULL, CFSTR("org.mak4.menu.%@.%d"),
	                              t, pid);
	return CFRelease(t), nm;
}

static CFStringRef
img_port(const void *img)
{
	Dl_info di;
	return dladdr(img, &di) && di.dli_fname ?
	               mak4_control_name(di.dli_fname, (int)getpid()) :
	               NULL;
}

static int
scmd(CFStringRef nm, const char *c, const char *a, CFDataRef *rep, int rel)
{
	CFMessagePortRef pt;
	CFMutableDataRef req;
	size_t al = strlen(c), bl = strlen(a), n;
	UInt8 *p;
	SInt32 r;
	if (rep)
		*rep = NULL;
	if (!nm)
		return rep ? kCFMessagePortTransportError : 0;
	if (bl > SIZE_MAX - 2 || al > SIZE_MAX - bl - 2 ||
	    al + bl + 2 > LONG_MAX ||
	    !(req = CFDataCreateMutable(NULL, (CFIndex)(n = al + bl + 2))))
		return rel ? CFRelease(nm) : (void)0,
		       rep ? kCFMessagePortTransportError : 0;
	CFDataSetLength(req, (CFIndex)n), p = CFDataGetMutableBytePtr(req);
	memcpy(p, c, al + 1), memcpy(p + al + 1, a, bl + 1);
	if (!(pt = port_get(nm)))
		return CFRelease(req), rel ? CFRelease(nm) : (void)0, 0;
	r = CFMessagePortSendRequest(pt, 0, req, rep ? 5 : 0, rep ? 15 : 0,
	                             rep ? kCFRunLoopDefaultMode : NULL, rep);
	if (r == kCFMessagePortSuccess) {
		if (!CFMessagePortIsValid(pt))
			port_drop(nm, pt);
	} else if (r == kCFMessagePortIsInvalid || !CFMessagePortIsValid(pt)) {
		if (rep && *rep)
			CFRelease(*rep), *rep = NULL;
		port_drop(nm, pt), CFRelease(pt);
		if (!(pt = port_get(nm)))
			return CFRelease(req), rel ? CFRelease(nm) : (void)0,
			       0;
		r = CFMessagePortSendRequest(
			pt, 0, req, rep ? 5 : 0, rep ? 15 : 0,
			rep ? kCFRunLoopDefaultMode : NULL, rep);
		if (r == kCFMessagePortIsInvalid ||
		    r == kCFMessagePortTransportError ||
		    !CFMessagePortIsValid(pt))
			port_drop(nm, pt);
	} else if (r == kCFMessagePortTransportError)
		port_drop(nm, pt);
	if (rel)
		CFRelease(nm);
	CFRelease(req), CFRelease(pt);
	if (!rep)
		return r == kCFMessagePortSuccess;
	if (r != kCFMessagePortSuccess || !*rep) {
		if (*rep)
			CFRelease(*rep), *rep = NULL;
		return r ? r : kCFMessagePortTransportError;
	}
	return 1;
}

int
mak4_control_send(const char *ep, const char *c, const char *a, CFDataRef *r)
{
	return scmd(CFStringCreateWithCString(NULL, ep, kCFStringEncodingUTF8),
	            c, a, r, 1);
}

int
mak4_control_send_image(const char *p, int pid, const char *c, const char *a,
                        CFDataRef *r)
{
	return scmd(mak4_control_name(p, pid), c, a, r, 1);
}

static CFDataRef
recv_cb(CFMessagePortRef pt, SInt32 mid, CFDataRef d, void *info)
{
	const char *(*fn)(const char *, const char *) = info;
	const char *rep = "ERROR: malformed menu command.\n", *b, *e, *sep;
	CFIndex n = d ? CFDataGetLength(d) : 0;
	CFDataRef out;
	void *pool = objc_autoreleasePoolPush();
	(void)pt, (void)mid;
	if (n >= 2) {
		b = (const char *)CFDataGetBytePtr(d), e = b + n;
		sep = memchr(b, 0, (size_t)n);
		if (sep && sep < e - 1 &&
		    memchr(sep + 1, 0, (size_t)(e - sep - 1)) == e - 1)
			rep = fn(b, sep + 1);
	}
	if (!rep)
		rep = "ERROR: menu runtime returned no reply.\n";
	out = CFDataCreate(NULL, (const UInt8 *)rep, (CFIndex)strlen(rep));
	return objc_autoreleasePoolPop(pool), out;
}

CFMessagePortRef
mak4_menu_control_listen(const void *img,
                         const char *(*fn)(const char *, const char *))
{
	CFMessagePortContext ctx = { 0, (void *)fn, NULL, NULL, NULL };
	CFMessagePortRef pt;
	CFRunLoopSourceRef s;
	CFStringRef nm = img_port(img);
	CFStringRef ms[3];
	size_t i;
	if (!nm)
		return NULL;
	pt = CFMessagePortCreateLocal(NULL, nm, recv_cb, &ctx, NULL);
	CFRelease(nm);
	if (!pt)
		return NULL;
	s = CFMessagePortCreateRunLoopSource(NULL, pt, 0);
	ms[0] = kCFRunLoopCommonModes;
	ms[1] = CFSTR("NSEventTrackingRunLoopMode");
	ms[2] = CFSTR("NSModalPanelRunLoopMode");
	for (i = 0; i < 3; i++)
		CFRunLoopAddSource(CFRunLoopGetMain(), s, ms[i]);
	return CFRelease(s), pt;
}

const char *
mak4_command_reply(const char *nm, const char *txt)
{
	CFMutableDictionaryRef td;
	CFStringRef k = CFStringCreateWithFormat(
		NULL, NULL, CFSTR("org.mak4.reply.%s"), nm);
	CFDataRef d = CFDataCreate(NULL, (const UInt8 *)txt,
	                           (CFIndex)strlen(txt) + 1);
	if (!k || !d)
		abort();
	td = (CFMutableDictionaryRef)MID(MC("NSThread", "currentThread"),
	                                 "threadDictionary");
	CFDictionarySetValue(td, k, d), CFRelease(k), CFRelease(d);
	return (const char *)CFDataGetBytePtr(d);
}

id
mak4_remote_channel(const char *nm)
{
	const char *sfx = getenv("MAK4_PANEL_CHANNEL");
	CFStringRef ch;
	if (!sfx || !*sfx)
		return STR(nm);
	ch = CFStringCreateWithFormat(NULL, NULL, CFSTR("%s.%s"), nm, sfx);
	return ch ? mak4_ar((id)ch) : STR(nm);
}

id
mak4_remote_encode(id v)
{
	id d = JS("dataWithJSONObject:options:error:", v);
	return d ? mak4_ar(MSG2(id, MC("NSString", "alloc"),
	                        "initWithData:encoding:", id, d, unsigned long,
	                        4)) :
	           0;
}

id
mak4_remote_decode(id t)
{
	id d = mak4_kind(t, "NSString") ? U8D(t) : 0;
	return d ? JS("JSONObjectWithData:options:error:", d) : 0;
}

static int
shost(int kind, id d)
{
	CFStringRef ch =
		(CFStringRef)mak4_remote_channel("org.mak4.panel.host");
	CFMessagePortRef h = port_get(ch);
	SInt32 r;
	if (!h)
		return 0;
	r = CFMessagePortSendRequest(h, kind, (CFDataRef)d, .01, 0, NULL,
	                             NULL);
	if (r == kCFMessagePortSuccess) {
		if (!CFMessagePortIsValid(h))
			port_drop(ch, h);
	} else if (r == kCFMessagePortIsInvalid || !CFMessagePortIsValid(h)) {
		port_drop(ch, h), CFRelease(h);
		if (!(h = port_get(ch)))
			return 0;
		r = CFMessagePortSendRequest(h, kind, (CFDataRef)d, .01, 0,
		                             NULL, NULL);
		if (r == kCFMessagePortIsInvalid ||
		    r == kCFMessagePortTransportError ||
		    !CFMessagePortIsValid(h))
			port_drop(ch, h);
	} else if (r == kCFMessagePortTransportError)
		port_drop(ch, h);
	return CFRelease(h), r == kCFMessagePortSuccess;
}

void
mak4_remote_publish(const char *k, id m)
{
	id ks[2] = { STR("kind"), STR("message") }, vs[2] = { STR(k), m };
	id b = MSG3(id, CLS("NSDictionary"),
	            "dictionaryWithObjects:forKeys:count:", id *, vs, id *, ks,
	            unsigned long, 2);
	id d = U8D(mak4_remote_encode(b));
	if (!d || !shost(4, d))
		mak4_dnc_post(mak4_remote_channel(
				      !strcmp(k, "tray") ?
					      "org.mak4.panel.tray-surfaces" :
					      "org.mak4.panel.menu-surfaces"),
		              m, 0);
}

void
mak4_remote_announce(id o)
{
	id d = U8D(o);
	if (!d || !shost(6, d))
		mak4_dnc_post(mak4_remote_channel("org.mak4.panel.menu"), o,
		              0);
}

id
mak4_remote_own_port(void)
{
	pid_t pid = getpid();
	if (!own_pt || own_pid != pid) {
		if (own_pt)
			CFRelease(own_pt);
		own_pt = img_port((void *)&mak4_remote_own_port);
		own_pid = pid;
	}
	return own_pt ? (id)own_pt : STR("");
}

int
mak4_remote_command(id nm, const char *v, id a)
{
	const char *s = a ? mak4_cstr(a) : NULL;
	return mak4_length(nm) ?
	               scmd((CFStringRef)nm, v, s ? s : "", NULL, 0) :
	               0;
}
