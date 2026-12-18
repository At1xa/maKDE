#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CGGeometry.h>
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

static void
port_clear(size_t i, int inv)
{
	if (pc[i].name) {
		CFRelease(pc[i].name);
		pc[i].name = NULL;
	}
	if (pc[i].port) {
		if (inv)
			CFMessagePortInvalidate(pc[i].port);
		CFRelease(pc[i].port);
		pc[i].port = NULL;
	}
}

static CFMessagePortRef
port_find(CFStringRef nm, size_t *slot, size_t *old)
{
	size_t i;
	*slot = *old = PC_CAP;
	for (i = 0; i < PC_CAP; i++) {
		if (!pc[i].name) {
			if (*slot == PC_CAP)
				*slot = i;
		} else if (CFEqual(pc[i].name, nm)) {
			if (CFMessagePortIsValid(pc[i].port)) {
				pc[i].used = ++pc_clk;
				return (CFMessagePortRef)CFRetain(pc[i].port);
			}
			port_clear(i, 1);
			*slot = i;
			break;
		} else if (*old == PC_CAP || pc[i].used < pc[*old].used)
			*old = i;
	}
	return NULL;
}

static CFMessagePortRef
port_get(CFStringRef nm)
{
	size_t slot, old;
	CFMessagePortRef pt, ex;
	CFStringRef cp;
	if (!nm)
		return NULL;
	pthread_mutex_lock(&pc_lk);
	if ((pt = port_find(nm, &slot, &old))) {
		pthread_mutex_unlock(&pc_lk);
		return pt;
	}
	pthread_mutex_unlock(&pc_lk);
	if (!(pt = CFMessagePortCreateRemote(NULL, nm)))
		return NULL;
	if (!(cp = CFStringCreateCopy(NULL, nm)))
		return pt;
	pthread_mutex_lock(&pc_lk);
	if ((ex = port_find(cp, &slot, &old))) {
		pthread_mutex_unlock(&pc_lk);
		CFRelease(cp);
		CFRelease(pt);
		return ex;
	}
	if (slot == PC_CAP)
		port_clear((slot = old), 1);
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
			port_clear(i, 1);
			break;
		}
	pthread_mutex_unlock(&pc_lk);
}

__attribute__((destructor)) static void
port_cache_fini(void)
{
	size_t i;
	pthread_mutex_lock(&pc_lk);
	for (i = 0; i < PC_CAP; i++)
		port_clear(i, 0);
	if (own_pt) {
		CFRelease(own_pt);
		own_pt = NULL;
		own_pid = 0;
	}
	pthread_mutex_unlock(&pc_lk);
}

CFStringRef
mkd_control_name(const char *p, int pid)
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
	nm = CFStringCreateWithFormat(NULL, NULL, CFSTR("org.makde.menu.%@.%d"),
	                              t, pid);
	CFRelease(t);
	return nm;
}

static CFStringRef
img_port(const void *img)
{
	Dl_info di;
	return dladdr(img, &di) && di.dli_fname ?
	               mkd_control_name(di.dli_fname, (int)getpid()) :
	               NULL;
}

static SInt32
port_send(CFStringRef nm, SInt32 msgid, CFDataRef req, double st, double rt,
          CFStringRef mode, CFDataRef *rep, int *found)
{
	SInt32 r = 0;
	int attempt;
	for (attempt = 0; attempt < 2; attempt++) {
		CFMessagePortRef pt = port_get(nm);
		int bad;
		if (!pt) {
			*found = 0;
			return 0;
		}
		*found = 1;
		r = CFMessagePortSendRequest(pt, msgid, req, st, rt, mode,
		                             rep);
		bad = r == kCFMessagePortIsInvalid ||
		      !CFMessagePortIsValid(pt);
		if (bad || r == kCFMessagePortTransportError)
			port_drop(nm, pt);
		CFRelease(pt);
		if (r == kCFMessagePortSuccess || !bad || attempt)
			break;
		if (rep && *rep) {
			CFRelease(*rep);
			*rep = NULL;
		}
	}
	return r;
}

static int
scmd(CFStringRef nm, const char *c, const char *a, CFDataRef *rep, int rel)
{
	CFMutableDataRef req;
	size_t al = strlen(c), bl = strlen(a), n;
	UInt8 *p;
	SInt32 r;
	int found;
	if (rep)
		*rep = NULL;
	if (!nm)
		return rep ? kCFMessagePortTransportError : 0;
	if (bl > SIZE_MAX - 2 || al > SIZE_MAX - bl - 2 ||
	    al + bl + 2 > LONG_MAX ||
	    !(req = CFDataCreateMutable(NULL, (CFIndex)(n = al + bl + 2))))
		return rel ? CFRelease(nm) : (void)0,
		       rep ? kCFMessagePortTransportError : 0;
	CFDataSetLength(req, (CFIndex)n);
	p = CFDataGetMutableBytePtr(req);
	memcpy(p, c, al + 1);
	memcpy(p + al + 1, a, bl + 1);
	r = port_send(nm, 0, req, rep ? 5 : 0.05, rep ? 15 : 0,
	              rep ? kCFRunLoopDefaultMode : NULL, rep, &found);
	if (rel)
		CFRelease(nm);
	CFRelease(req);
	if (!found)
		return 0;
	if (!rep)
		return r == kCFMessagePortSuccess;
	if (r != kCFMessagePortSuccess || !*rep) {
		if (*rep) {
			CFRelease(*rep);
			*rep = NULL;
		}
		return r ? r : kCFMessagePortTransportError;
	}
	return 1;
}

int
mkd_control_send_image(const char *p, int pid, const char *c, const char *a,
                        CFDataRef *r)
{
	return scmd(mkd_control_name(p, pid), c, a, r, 1);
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
		b = (const char *)CFDataGetBytePtr(d);
		e = b + n;
		sep = memchr(b, 0, (size_t)n);
		if (sep && sep < e - 1 &&
		    memchr(sep + 1, 0, (size_t)(e - sep - 1)) == e - 1)
			rep = fn(b, sep + 1);
	}
	if (!rep)
		rep = "ERROR: menu runtime returned no reply.\n";
	out = CFDataCreate(NULL, (const UInt8 *)rep, (CFIndex)strlen(rep));
	objc_autoreleasePoolPop(pool);
	return out;
}

CFMessagePortRef
mkd_menu_control_listen(const void *img,
                         const char *(*fn)(const char *, const char *))
{
	static const char *const extra[2] = { "NSEventTrackingRunLoopMode",
	                                      "NSModalPanelRunLoopMode" };
	CFMessagePortContext ctx = { 0, (void *)fn, NULL, NULL, NULL };
	CFMessagePortRef pt;
	CFRunLoopSourceRef s;
	CFStringRef nm = img_port(img);
	size_t i;
	if (!nm)
		return NULL;
	pt = CFMessagePortCreateLocal(NULL, nm, recv_cb, &ctx, NULL);
	CFRelease(nm);
	if (!pt)
		return NULL;
	s = CFMessagePortCreateRunLoopSource(NULL, pt, 0);
	if (!s) {
		CFMessagePortInvalidate(pt);
		CFRelease(pt);
		return NULL;
	}
	CFRunLoopAddSource(CFRunLoopGetMain(), s, kCFRunLoopCommonModes);
	for (i = 0; i < 2; i++) {
		CFStringRef m = CFStringCreateWithCString(
			NULL, extra[i], kCFStringEncodingUTF8);
		if (m) {
			CFRunLoopAddSource(CFRunLoopGetMain(), s, m);
			CFRelease(m);
		}
	}
	CFRelease(s);
	return pt;
}

const char *
mkd_command_reply(const char *nm, const char *txt)
{
	CFMutableDictionaryRef td;
	CFStringRef k;
	CFDataRef d;
	if (!nm || !txt)
		return "ERROR: reply allocation failed.\n";
	k = CFStringCreateWithFormat(NULL, NULL, CFSTR("org.makde.reply.%s"),
	                             nm);
	d = CFDataCreate(NULL, (const UInt8 *)txt, (CFIndex)strlen(txt) + 1);
	if (!k || !d) {
		if (k)
			CFRelease(k);
		if (d)
			CFRelease(d);
		return "ERROR: reply allocation failed.\n";
	}
	td = (CFMutableDictionaryRef)MID(MC("NSThread", "currentThread"),
	                                 "threadDictionary");
	if (!td) {
		CFRelease(k);
		CFRelease(d);
		return "ERROR: reply allocation failed.\n";
	}
	CFDictionarySetValue(td, k, d);
	CFRelease(k);
	CFRelease(d);
	return (const char *)CFDataGetBytePtr(d);
}

id
mkd_remote_channel(const char *nm)
{
	const char *sfx = getenv("MKD_PANEL_CHANNEL");
	CFStringRef ch;
	if (!sfx || !*sfx)
		return STR(nm);
	ch = CFStringCreateWithFormat(NULL, NULL, CFSTR("%s.%s"), nm, sfx);
	return ch ? mkd_ar((id)ch) : STR(nm);
}

id
mkd_remote_encode(id v)
{
	id d = mkd_json_encode(v, 0);
	return d ? mkd_ar(MSG2(id, MC("NSString", "alloc"),
	                        "initWithData:encoding:", id, d, unsigned long,
	                        4)) :
	           0;
}

id
mkd_remote_decode(id t)
{
	return mkd_kind(t, "NSString") ?
	               mkd_json_decode(mkd_ns_utf8(t), 0) :
	               0;
}

static void
shost_or_dnc(int kind, id d, const char *ch, id obj)
{
	int found;
	if (!d ||
	    port_send((CFStringRef)mkd_remote_channel("org.makde.panel.host"),
	              kind, (CFDataRef)d, .01, 0, NULL, NULL,
	              &found) != kCFMessagePortSuccess ||
	    !found)
		mkd_dnc_post(mkd_remote_channel(ch), obj, 0);
}

void
mkd_remote_publish(const char *k, id m)
{
	id ks[2], vs[2], b;
	if (!k || !m)
		return;
	ks[0] = (id)CFSTR("kind");
	ks[1] = (id)CFSTR("message");
	vs[0] = STR(k);
	vs[1] = m;
	b = MSG3(id, CLS("NSDictionary"),
	         "dictionaryWithObjects:forKeys:count:", id *, vs, id *, ks,
	         unsigned long, 2);
	shost_or_dnc(4, mkd_json_encode(b, 0),
	             !strcmp(k, "tray") ? "org.makde.panel.tray-surfaces" :
	                                  "org.makde.panel.menu-surfaces",
	             m);
}

void
mkd_remote_popup(id message)
{
	if (message)
		shost_or_dnc(9, mkd_ns_utf8(message),
		             "org.makde.panel.popup-state", message);
}

id
mkd_remote_own_port(void)
{
	pid_t pid = getpid();
	CFStringRef pt;
	pthread_mutex_lock(&pc_lk);
	if (!own_pt || own_pid != pid) {
		if (own_pt)
			CFRelease(own_pt);
		own_pt = img_port((void *)&mkd_remote_own_port);
		own_pid = pid;
	}
	pt = own_pt ? (CFStringRef)CFRetain(own_pt) : NULL;
	pthread_mutex_unlock(&pc_lk);
	return pt ? mkd_ar((id)pt) : STR("");
}

int
mkd_remote_command(id nm, const char *v, id a)
{
	const char *s = a ? mkd_cstr(a) : NULL;
	return mkd_length(nm) ?
	               scmd((CFStringRef)nm, v, s ? s : "", NULL, 0) :
	               0;
}
