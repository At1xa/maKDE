#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../menubar/wifi-level.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "tray-radios.h"

enum {
	CW_EVENT_POWER = 1,
	CW_EVENT_LINK = 5,
	CW_EVENT_LINK_QUALITY = 6,
	BT_HCI_POWER_ON = 1
};

extern id const IOBluetoothHostControllerPoweredOnNotification;
extern id const IOBluetoothHostControllerPoweredOffNotification;

struct radios {
	TrayRadioChanged wifi, bluetooth;
	void *context;
	id client;
	id connect;
	id links;
	int active;
};

struct link_quality_ctx {
	id self;
	id name;
	long rssi;
};

struct bt_ctx {
	id self;
	id note;
	id dev;
};

static Class radios_class;
static ptrdiff_t radios_offset;
static id radios;

static struct radios *
state(id self)
{
	return (struct radios *)((char *)self + radios_offset);
}

static void
report_wifi(id self, long rssi, BOOL powered)
{
	struct radios *r = state(self);

	r->wifi(mak4_wifi_icon(powered ? mak4_wifi_level(rssi) : -2),
	        r->context);
}

static void
read_wifi(id self)
{
	struct radios *r = state(self);
	id iface = r->client ? MSG(id, r->client, "interface") : nil;
	long rssi = iface ? MSG(long, iface, "rssiValue") : 0;
	BOOL powered = iface ? MSG(BOOL, iface, "powerOn") : NO;

	report_wifi(self, rssi, powered);
}

static void
wifi_changed_main(void *ctx)
{
	id self = (id)ctx;
	void *pool = objc_autoreleasePoolPush();

	if (radios == self && state(self)->active)
		read_wifi(self);
	objc_autoreleasePoolPop(pool);
	CFRelease(self);
}

static void
schedule_wifi(id self)
{
	CFRetain(self);
	dispatch_async_f(dispatch_get_main_queue(), self, wifi_changed_main);
}

static void
on_power_state(id self, SEL cmd, id name)
{
	(void)cmd;
	(void)name;
	schedule_wifi(self);
}

static void
on_link_change(id self, SEL cmd, id name)
{
	(void)cmd;
	(void)name;
	schedule_wifi(self);
}

static void
link_quality_main(void *arg)
{
	struct link_quality_ctx *c = arg;
	void *pool = objc_autoreleasePoolPush();
	struct radios *r;
	id iface, iname;

	if (radios == c->self && state(c->self)->active) {
		r = state(c->self);
		iface = r->client ? MSG(id, r->client, "interface") : nil;
		iname = iface ? MSG(id, iface, "interfaceName") : nil;
		if (c->name && iname &&
		    MSG1(BOOL, c->name, "isEqualToString:", id, iname))
			report_wifi(c->self, c->rssi,
			            MSG(BOOL, iface, "powerOn"));
	}
	objc_autoreleasePoolPop(pool);
	if (c->name)
		CFRelease(c->name);
	CFRelease(c->self);
	free(c);
}

static void
on_link_quality(id self, SEL cmd, id name, long rssi, double rate)
{
	struct link_quality_ctx *c;

	(void)cmd;
	(void)rate;
	if (!(c = malloc(sizeof(*c))))
		return;
	c->self = self;
	c->name = name;
	c->rssi = rssi;
	CFRetain(self);
	if (name)
		CFRetain(name);
	dispatch_async_f(dispatch_get_main_queue(), c, link_quality_main);
}

static void
report_bluetooth(id self)
{
	struct radios *r = state(self);
	id ctrl =
		MSG(id, CLS("IOBluetoothHostController"), "defaultController");
	int pwr = ctrl ? MSG(int, ctrl, "powerState") : 0;
	const char *icon = "network-bluetooth-inactive";

	if (pwr == BT_HCI_POWER_ON)
		icon = mak4_count(r->links) ? "network-bluetooth-activated" :
		                              "network-bluetooth";
	r->bluetooth(icon, r->context);
}

static void
watch_device(id self, id dev)
{
	struct radios *r = state(self);
	id addr, link;

	if (!dev)
		return;
	addr = MSG(id, dev, "addressString");
	if (!addr || MSG1(id, r->links, "objectForKey:", id, addr) ||
	    !MSG(BOOL, dev, "isConnected"))
		return;
	link = MSG2(id, dev, "registerForDisconnectNotification:selector:", id,
	            self, SEL, sel_registerName("disconnected:device:"));
	if (link)
		MSG2(void, r->links, "setObject:forKey:", id, link, id, addr);
}

static void
bt_connected_main(void *arg)
{
	struct bt_ctx *c = arg;
	void *pool = objc_autoreleasePoolPush();

	if (radios == c->self && state(c->self)->active) {
		watch_device(c->self, c->dev);
		report_bluetooth(c->self);
	}
	objc_autoreleasePoolPop(pool);
	if (c->dev)
		CFRelease(c->dev);
	CFRelease(c->self);
	free(c);
}

static void
on_bt_connected(id self, SEL cmd, id note, id dev)
{
	struct bt_ctx *c;

	(void)cmd;
	(void)note;
	if (!(c = malloc(sizeof(*c))))
		return;
	c->self = self;
	c->note = nil;
	c->dev = dev;
	CFRetain(self);
	if (dev)
		CFRetain(dev);
	dispatch_async_f(dispatch_get_main_queue(), c, bt_connected_main);
}

static void
bt_disconnected_main(void *arg)
{
	struct bt_ctx *c = arg;
	void *pool = objc_autoreleasePoolPush();
	struct radios *r;
	id addr;

	if (radios == c->self && state(c->self)->active && c->dev) {
		r = state(c->self);
		addr = MSG(id, c->dev, "addressString");
		if (addr &&
		    MSG1(id, r->links, "objectForKey:", id, addr) == c->note) {
			MSG(void, c->note, "unregister");
			MSG1(void, r->links, "removeObjectForKey:", id, addr);
			watch_device(c->self, c->dev);
			report_bluetooth(c->self);
		}
	}
	objc_autoreleasePoolPop(pool);
	if (c->note)
		CFRelease(c->note);
	if (c->dev)
		CFRelease(c->dev);
	CFRelease(c->self);
	free(c);
}

static void
on_bt_disconnected(id self, SEL cmd, id note, id dev)
{
	struct bt_ctx *c;

	(void)cmd;
	if (!(c = malloc(sizeof(*c))))
		return;
	c->self = self;
	c->note = note;
	c->dev = dev;
	CFRetain(self);
	if (note)
		CFRetain(note);
	if (dev)
		CFRetain(dev);
	dispatch_async_f(dispatch_get_main_queue(), c, bt_disconnected_main);
}

static void
bt_power_main(void *ctx)
{
	id self = (id)ctx;
	void *pool = objc_autoreleasePoolPush();

	if (radios == self && state(self)->active)
		report_bluetooth(self);
	objc_autoreleasePoolPop(pool);
	CFRelease(self);
}

static void
on_bt_power(id self, SEL cmd, id note)
{
	(void)cmd;
	(void)note;
	CFRetain(self);
	dispatch_async_f(dispatch_get_main_queue(), self, bt_power_main);
}

static void
stop_radios(id self)
{
	struct radios *r = state(self);
	id center, vals;
	unsigned long i, n;

	r->active = 0;
	center = MSG(id, CLS("NSNotificationCenter"), "defaultCenter");
	MSG1(void, center, "removeObserver:", id, self);
	if (r->connect) {
		MSG(void, r->connect, "unregister");
		CFRelease(r->connect);
		r->connect = nil;
	}
	if (r->links) {
		vals = MSG(id, r->links, "allValues");
		n = mak4_count(vals);
		for (i = 0; i < n; i++)
			MSG(void, mak4_at(vals, i), "unregister");
		MSG(void, r->links, "removeAllObjects");
		CFRelease(r->links);
		r->links = nil;
	}
	if (r->client) {
		MSG1(void, r->client, "setDelegate:", id, nil);
		MSG1(BOOL, r->client,
		     "stopMonitoringAllEventsAndReturnError:", id *, NULL);
		CFRelease(r->client);
		r->client = nil;
	}
}

static void
radios_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSObject") };

	stop_radios(self);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static Class
ensure_class(void)
{
	Class type;
	Protocol *proto;

	if (radios_class)
		return radios_class;
	type = mak4_class_allocate(objc_getClass("NSObject"),
	                           "MAK4TrayRadios_", &radios_class);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct radios),
	                     "{Mak4TrayRadios=}") ||
	    !mak4_class_method(type, "dealloc", (IMP)radios_dealloc, NULL) ||
	    !mak4_class_method(type,
	                       "powerStateDidChangeForWiFiInterfaceWithName:",
	                       (IMP)on_power_state, "v@:@") ||
	    !mak4_class_method(type, "linkDidChangeForWiFiInterfaceWithName:",
	                       (IMP)on_link_change, "v@:@") ||
	    !mak4_class_method(type,
	                       "linkQualityDidChangeForWiFiInterfaceWithName:"
	                       "rssi:transmitRate:",
	                       (IMP)on_link_quality, "v@:@qd") ||
	    !mak4_class_method(type, "connected:device:", (IMP)on_bt_connected,
	                       "v@:@@") ||
	    !mak4_class_method(type, "disconnected:device:",
	                       (IMP)on_bt_disconnected, "v@:@@") ||
	    !mak4_class_method(type, "bluetoothPower:", (IMP)on_bt_power,
	                       "v@:@")) {
		objc_disposeClassPair(type);
		return Nil;
	}
	if ((proto = objc_getProtocol("CWEventDelegate")))
		class_addProtocol(type, proto);
	objc_registerClassPair(type);
	radios_offset =
		ivar_getOffset(class_getInstanceVariable(type, "data"));
	radios_class = type;
	return type;
}

static void
start_radios(id self)
{
	static const long events[3] = { CW_EVENT_POWER, CW_EVENT_LINK,
	                                CW_EVENT_LINK_QUALITY };
	struct radios *r = state(self);
	id center, paired, conn;
	unsigned long i, n;
	void *pool = objc_autoreleasePoolPush();

	r->active = 1;
	r->client = MSG(id, CLS("CWWiFiClient"), "new");
	if (r->client) {
		MSG1(void, r->client, "setDelegate:", id, self);
		for (i = 0; i < 3; i++)
			MSG2(BOOL, r->client,
			     "startMonitoringEventWithType:error:", long,
			     events[i], id *, NULL);
	}
	read_wifi(self);
	r->links = MSG(id, CLS("NSMutableDictionary"), "new");
	conn = MSG2(id, CLS("IOBluetoothDevice"),
	            "registerForConnectNotifications:selector:", id, self, SEL,
	            sel_registerName("connected:device:"));
	mak4_assign(&r->connect, conn);
	paired = MSG(id, CLS("IOBluetoothDevice"), "pairedDevices");
	n = mak4_count(paired);
	for (i = 0; i < n; i++)
		watch_device(self, mak4_at(paired, i));
	center = MSG(id, CLS("NSNotificationCenter"), "defaultCenter");
	MSG4(void, center, "addObserver:selector:name:object:", id, self, SEL,
	     sel_registerName("bluetoothPower:"), id,
	     IOBluetoothHostControllerPoweredOnNotification, id, nil);
	MSG4(void, center, "addObserver:selector:name:object:", id, self, SEL,
	     sel_registerName("bluetoothPower:"), id,
	     IOBluetoothHostControllerPoweredOffNotification, id, nil);
	report_bluetooth(self);
	objc_autoreleasePoolPop(pool);
}

void
tray_radios_start(TrayRadioChanged wifi, TrayRadioChanged bluetooth,
                  void *context)
{
	Class cls;
	struct radios *r;

	tray_radios_stop();
	if (!(cls = ensure_class()))
		return;
	if (!(radios = MSG(id, MSG(id, (id)cls, "alloc"), "init")))
		return;
	r = state(radios);
	r->wifi = wifi;
	r->bluetooth = bluetooth;
	r->context = context;
	start_radios(radios);
}

void
tray_radios_stop(void)
{
	id old = radios;

	radios = nil;
	if (old) {
		stop_radios(old);
		CFRelease(old);
	}
}
