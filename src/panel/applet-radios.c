/* Wi-Fi (CoreWLAN) and Bluetooth (IOBluetooth) state monitors. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stddef.h>
#include <string.h>

#include "../menubar/wifi-level.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "../util.h"
#include "tray-applets.h"

enum {
	CW_EVENT_POWER_CHANGED = 1,
	CW_EVENT_LINK_CHANGED = 5,
	CW_EVENT_LINK_QUALITY_CHANGED = 6,
	BT_POWER_ON = 1
};

extern id const IOBluetoothHostControllerPoweredOnNotification,
	IOBluetoothHostControllerPoweredOffNotification;

struct wifi_mon {
	id client;
	char wifi_if[32];
	int active, wifi_on, wifi_lvl;
};

struct bt_mon {
	id connect, links, bobs[2];
	int active;
};

static pthread_mutex_t wifi_lk = PTHREAD_MUTEX_INITIALIZER;
static dispatch_queue_t radios_q;
static Class w_cls, b_cls;
static ptrdiff_t w_off, b_off;
static id wifi_obj, bt_obj;
static TrayStateChanged wifi_cb, bt_cb;
static void *wifi_ctx, *bt_ctx;

static dispatch_queue_t
radios_queue(void)
{
	static dispatch_once_t once;

	dispatch_once(&once, ^{
	  radios_q = dispatch_queue_create(
		  "org.makde.tray-radios",
		  dispatch_queue_attr_make_with_qos_class(
			  DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
	});
	return radios_q;
}

static inline struct wifi_mon *
wifi_data(id self)
{
	return (struct wifi_mon *)((char *)self + w_off);
}

static inline struct bt_mon *
bt_data(id self)
{
	return (struct bt_mon *)((char *)self + b_off);
}

static void
w_main(id self, void (^fn)(int))
{
	CFRetain(self);
	dispatch_async(dispatch_get_main_queue(), ^{
	  void *p = objc_autoreleasePoolPush();

	  fn(wifi_obj == self && wifi_data(self)->active);
	  objc_autoreleasePoolPop(p);
	  CFRelease(self);
	});
}

static void
b_main(id self, void (^fn)(int))
{
	CFRetain(self);
	dispatch_async(dispatch_get_main_queue(), ^{
	  void *p = objc_autoreleasePoolPush();

	  fn(bt_obj == self && bt_data(self)->active);
	  objc_autoreleasePoolPop(p);
	  CFRelease(self);
	});
}

static void
report_wifi(id self)
{
	struct wifi_mon *r = wifi_data(self);
	id client = r->client;

	if (!client) {
		pthread_mutex_lock(&wifi_lk);
		r->wifi_if[0] = '\0';
		r->wifi_on = 0;
		r->wifi_lvl = -2;
		pthread_mutex_unlock(&wifi_lk);
		if (wifi_cb)
			wifi_cb(mkd_wifi_icon(-2), "", wifi_ctx);
		return;
	}
	CFRetain(self);
	CFRetain(client);
	dispatch_async(radios_queue(), ^{
	  void *p = objc_autoreleasePoolPush();
	  id ifc = MID(client, "interface");
	  id inm = ifc ? MID(ifc, "interfaceName") : nil;
	  int on = ifc && MB(ifc, "powerOn");
	  int lvl = on ? mkd_wifi_level(ML(ifc, "rssiValue")) : -2;
	  struct {
		  char s[32];
	  } ifbuf;

	  strlcpy(ifbuf.s, inm ? mkd_utf8(inm) : "", sizeof(ifbuf.s));
	  objc_autoreleasePoolPop(p);
	  CFRelease(client);
	  w_main(self, ^(int ok) {
	    struct wifi_mon *rr = wifi_data(self);

	    if (!ok)
		    return;
	    pthread_mutex_lock(&wifi_lk);
	    strlcpy(rr->wifi_if, ifbuf.s, sizeof(rr->wifi_if));
	    rr->wifi_on = on;
	    rr->wifi_lvl = lvl;
	    pthread_mutex_unlock(&wifi_lk);
	    if (wifi_cb)
		    wifi_cb(mkd_wifi_icon(lvl), "", wifi_ctx);
	  });
	  CFRelease(self);
	});
}

static void
report_bt(id s)
{
	CFRetain(s);
	dispatch_async(radios_queue(), ^{
	  void *p = objc_autoreleasePoolPush();
	  id c = MC("IOBluetoothHostController", "defaultController");
	  int on = c && MSG(int, c, "powerState") == BT_POWER_ON;

	  objc_autoreleasePoolPop(p);
	  b_main(s, ^(int ok) {
	    const char *ic;

	    if (!ok)
		    return;
	    if (!on)
		    ic = "network-bluetooth-inactive";
	    else if (mkd_count(bt_data(s)->links))
		    ic = "network-bluetooth-activated";
	    else
		    ic = "network-bluetooth";
	    if (bt_cb)
		    bt_cb(ic, "", bt_ctx);
	  });
	  CFRelease(s);
	});
}

static void
watch_dev(id self, id dev)
{
	struct bt_mon *r = bt_data(self);
	id a, l;

	if (!dev || !(a = MID(dev, "addressString")))
		return;
	if (MSG1(id, r->links, "objectForKey:", id, a) ||
	    !MB(dev, "isConnected"))
		return;
	l = MSG2(id, dev, "registerForDisconnectNotification:selector:", id,
	         self, SEL, MKD_SEL("disconnected:device:"));
	if (l)
		mkd_set(r->links, a, l);
}

static void
r_wifi(id self, SEL cmd, id nm)
{
	(void)cmd;
	(void)nm;
	w_main(self, ^(int ok) {
	  if (ok)
		  report_wifi(self);
	});
}

static void
r_qual(id self, SEL cmd, id nm, long rssi, double rate)
{
	struct wifi_mon *r = wifi_data(self);
	char nbuf[32];
	int lvl = mkd_wifi_level(rssi), wake = 0;

	(void)cmd;
	(void)rate;
	if (!nm || !CFStringGetCString((CFStringRef)nm, nbuf, sizeof(nbuf),
	                               kCFStringEncodingUTF8))
		return;
	pthread_mutex_lock(&wifi_lk);
	if (r->active && r->wifi_on && r->wifi_if[0] &&
	    !strcmp(nbuf, r->wifi_if) && r->wifi_lvl != lvl) {
		r->wifi_lvl = lvl;
		wake = 1;
	}
	pthread_mutex_unlock(&wifi_lk);
	if (wake) {
		w_main(self, ^(int ok) {
		  int cur;

		  if (!ok)
			  return;
		  pthread_mutex_lock(&wifi_lk);
		  cur = wifi_data(self)->wifi_on ? wifi_data(self)->wifi_lvl :
			                           -2;
		  pthread_mutex_unlock(&wifi_lk);
		  if (wifi_cb)
			  wifi_cb(mkd_wifi_icon(cur), "", wifi_ctx);
		});
	}
}

static void
r_bt(id self, SEL cmd, id note, id dev)
{
	int disc = cmd == MKD_SEL("disconnected:device:");

	if (disc && note)
		CFRetain(note);
	if (dev)
		CFRetain(dev);
	b_main(self, ^(int ok) {
	  if (disc && note)
		  MV(note, "unregister");
	  if (ok) {
		  struct bt_mon *r = bt_data(self);
		  id a;
		  int handle = !disc;

		  if (disc && dev && (a = MID(dev, "addressString")) &&
		      MSG1(id, r->links, "objectForKey:", id, a) == note) {
			  mkd_del(r->links, a);
			  handle = 1;
		  }
		  if (handle) {
			  watch_dev(self, dev);
			  report_bt(self);
		  }
	  }
	  if (disc && note)
		  CFRelease(note);
	  if (dev)
		  CFRelease(dev);
	});
}

static void
w_stop_obj(id self)
{
	struct wifi_mon *r = wifi_data(self);

	pthread_mutex_lock(&wifi_lk);
	r->active = 0;
	r->wifi_on = 0;
	r->wifi_if[0] = '\0';
	pthread_mutex_unlock(&wifi_lk);
	if (r->client) {
		MV1(r->client, "setDelegate:", id, nil);
		MSG1(BOOL, r->client,
		     "stopMonitoringAllEventsAndReturnError:", id *, NULL);
		mkd_assign(&r->client, nil);
	}
}

static void
b_stop_obj(id self)
{
	struct bt_mon *r = bt_data(self);
	id vals, nc = mkd_nc();
	size_t i, n;

	r->active = 0;
	for (i = 0; i < 2; i++) {
		if (r->bobs[i]) {
			MV1(nc, "removeObserver:", id, r->bobs[i]);
			mkd_assign(&r->bobs[i], nil);
		}
	}
	if (r->connect) {
		MV(r->connect, "unregister");
		mkd_assign(&r->connect, nil);
	}
	if (r->links) {
		vals = MID(r->links, "allValues");
		n = mkd_count(vals);
		for (i = 0; i < n; i++)
			MV(mkd_at(vals, i), "unregister");
		MV(r->links, "removeAllObjects");
		mkd_assign(&r->links, nil);
	}
}

static void
w_dealloc(id s, SEL c)
{
	w_stop_obj(s);
	MSUPER(void, s, CLS("NSObject"), c);
}

static void
b_dealloc(id s, SEL c)
{
	b_stop_obj(s);
	MSUPER(void, s, CLS("NSObject"), c);
}

void
tray_wifi_start(TrayStateChanged wcb, void *wctx)
{
	static const struct mkd_method_desc m[] = {
		{ "dealloc", (IMP)w_dealloc, NULL },
		{ "powerStateDidChangeForWiFiInterfaceWithName:", (IMP)r_wifi,
		  "v@:@" },
		{ "linkDidChangeForWiFiInterfaceWithName:", (IMP)r_wifi,
		  "v@:@" },
		{ "linkQualityDidChangeForWiFiInterfaceWithName:rssi:"
		  "transmitRate:",
		  (IMP)r_qual, "v@:@qd" },
	};
	static const long ev[3] = { CW_EVENT_POWER_CHANGED,
	                            CW_EVENT_LINK_CHANGED,
	                            CW_EVENT_LINK_QUALITY_CHANGED };
	struct wifi_mon *r;
	Protocol *pr;
	size_t i;
	void *pool;
	id o;

	tray_wifi_stop();
	wifi_cb = wcb;
	wifi_ctx = wctx;
	if (!w_cls &&
	    (w_cls = mkd_define_class("NSObject", "MKDTrayWifi_",
	                              sizeof(struct wifi_mon), m, LEN(m),
	                              &w_off)) &&
	    (pr = objc_getProtocol("CWEventDelegate")))
		class_addProtocol(w_cls, pr);
	if (!w_cls || !(wifi_obj = o = MID(MID((id)w_cls, "alloc"), "init")))
		return;
	r = wifi_data(o);
	pool = objc_autoreleasePoolPush();
	pthread_mutex_lock(&wifi_lk);
	r->active = 1;
	r->wifi_lvl = -99;
	pthread_mutex_unlock(&wifi_lk);
	if ((r->client = MC("CWWiFiClient", "new"))) {
		MV1(r->client, "setDelegate:", id, o);
		for (i = 0; i < LEN(ev); i++)
			MSG2(BOOL, r->client,
			     "startMonitoringEventWithType:error:", long,
			     ev[i], id *, NULL);
	}
	report_wifi(o);
	objc_autoreleasePoolPop(pool);
}

void
tray_wifi_stop(void)
{
	id old = wifi_obj;

	wifi_obj = nil;
	if (old) {
		w_stop_obj(old);
		CFRelease(old);
	}
	wifi_cb = NULL;
	wifi_ctx = NULL;
}

void
tray_bt_start(TrayStateChanged bcb, void *bctx)
{
	static const struct mkd_method_desc m[] = {
		{ "dealloc", (IMP)b_dealloc, NULL },
		{ "connected:device:", (IMP)r_bt, "v@:@@" },
		{ "disconnected:device:", (IMP)r_bt, "v@:@@" },
	};
	id bn[2] = { IOBluetoothHostControllerPoweredOnNotification,
	             IOBluetoothHostControllerPoweredOffNotification };
	id nc = mkd_nc(), mq = MC("NSOperationQueue", "mainQueue"), paired, o;
	struct bt_mon *r;
	size_t i, n;
	void *pool;

	tray_bt_stop();
	bt_cb = bcb;
	bt_ctx = bctx;
	if (!b_cls)
		b_cls = mkd_define_class("NSObject", "MKDTrayBt_",
		                         sizeof(struct bt_mon), m, LEN(m),
		                         &b_off);
	if (!b_cls || !(bt_obj = o = MID(MID((id)b_cls, "alloc"), "init")))
		return;
	r = bt_data(o);
	pool = objc_autoreleasePoolPush();
	r->active = 1;
	r->links = MC("NSMutableDictionary", "new");
	mkd_assign(&r->connect,
	           MSG2(id, CLS("IOBluetoothDevice"),
	                "registerForConnectNotifications:selector:", id, o,
	                SEL, MKD_SEL("connected:device:")));
	paired = MC("IOBluetoothDevice", "pairedDevices");
	n = mkd_count(paired);
	for (i = 0; i < n; i++)
		watch_dev(o, mkd_at(paired, i));
	for (i = 0; i < 2; i++) {
		mkd_assign(&r->bobs[i],
		           mkd_addobs(nc, bn[i], nil, mq, ^(id note) {
			     (void)note;
			     if (bt_obj == o && r->active)
				     report_bt(o);
			   }));
	}
	report_bt(o);
	objc_autoreleasePoolPop(pool);
}

void
tray_bt_stop(void)
{
	id old = bt_obj;

	bt_obj = nil;
	if (old) {
		b_stop_obj(old);
		CFRelease(old);
	}
	bt_cb = NULL;
	bt_ctx = NULL;
}

void
tray_radios_start(TrayStateChanged wcb, void *wctx, TrayStateChanged bcb,
                  void *bctx)
{
	tray_wifi_start(wcb, wctx);
	tray_bt_start(bcb, bctx);
}

void
tray_radios_stop(void)
{
	tray_wifi_stop();
	tray_bt_stop();
}
