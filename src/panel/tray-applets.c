/* System tray state monitors: battery, keyboard, now-playing, audio, radios.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <limits.h>
#include <math.h>
#include <notify.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../menubar/battery-icon.h"
#include "../menubar/wifi-level.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "tray-applets.h"
#include "../util.h"

typedef struct {
	uint32_t s, sc, el;
} AAddr;
typedef void (^ABlk)(uint32_t, const AAddr *);

enum {
	CW_EVENT_POWER_CHANGED = 1,
	CW_EVENT_LINK_CHANGED = 5,
	CW_EVENT_LINK_QUALITY_CHANGED = 6,
	AUDIO_SYSTEM_OBJECT = 1,
	BT_POWER_ON = 1
};

extern CFTypeRef IOPSCopyPowerSourcesInfo(void),
	TISCopyCurrentKeyboardInputSource(void);
extern CFArrayRef IOPSCopyPowerSourcesList(CFTypeRef),
	TISCreateInputSourceList(CFDictionaryRef, Boolean);
extern CFDictionaryRef IOPSGetPowerSourceDescription(CFTypeRef, CFTypeRef);
extern void *TISGetInputSourceProperty(CFTypeRef, CFStringRef);
extern const CFStringRef kTISPropertyInputSourceCategory,
	kTISPropertyInputSourceIsSelectCapable,
	kTISCategoryKeyboardInputSource, kTISPropertyInputSourceLanguages,
	kTISNotifySelectedKeyboardInputSourceChanged,
	kTISNotifyEnabledKeyboardInputSourcesChanged;
extern Boolean AudioObjectHasProperty(uint32_t, const AAddr *);
extern int32_t AudioObjectGetPropertyData(uint32_t, const AAddr *, uint32_t,
                                          const void *, uint32_t *, void *),
	AudioObjectAddPropertyListenerBlock(uint32_t, const AAddr *,
	                                    dispatch_queue_t, ABlk),
	AudioObjectRemovePropertyListenerBlock(uint32_t, const AAddr *,
	                                       dispatch_queue_t, ABlk);
extern id const IOBluetoothHostControllerPoweredOnNotification,
	IOBluetoothHostControllerPoweredOffNotification;

typedef struct {
	const char *name;
	char icon[32], label[16];
} Applet;

struct radios {
	id client, connect, links, bobs[2];
	char wifi_if[32];
	int active, wifi_on, wifi_lvl;
};

static pthread_mutex_t wifi_lk = PTHREAD_MUTEX_INITIALIZER;
static const char *const bat_ev[3] = {
	"com.apple.system.powersources.percent",
	"com.apple.system.powersources.source",
	"com.apple.system.powersources.attach"
};
static int bat_tok[3], bat_on, bat_q, kb_on, mr_load, mr_on, mr_busy, mr_again,
	mr_registered;
static int snd_hasv, snd_hasm, snd_on;
static uint64_t snd_gen;
static TrayStateChanged kb_cb, mr_cb, snd_cb;
static void *kb_ctx, *mr_ctx, *snd_ctx, *notify_ctx;
static void (*notify)(void *), (*mr_get)(dispatch_queue_t, void (^)(Boolean)),
	(*mr_reg)(dispatch_queue_t), (*mr_unreg)(void);
static CFStringRef mr_nm;
static const char *mr_shown, *snd_shown;
static const AAddr snd_out = { 'dOut', 'glob', 0 };
static const AAddr snd_mute = { 'mute', 'outp', 0 };
static const AAddr snd_vols[3] = { { 'volm', 'outp', 0 },
                                   { 'vmvc', 'outp', 0 },
                                   { 'volm', 'outp', 1 } };
static uint32_t snd_dev, snd_m;
static AAddr snd_vol;
static float snd_v = 1;
static dispatch_queue_t snd_q;
static ABlk snd_lcb, snd_ocb;
static Class r_cls;
static ptrdiff_t r_off;
static id radios;
static Applet applets[7] = { { .name = "battery" },
                             { .name = "bluetooth" },
                             { .name = "controlcenter", .icon = "arrow-down" },
                             { .name = "keyboard" },
                             { .name = "nowplaying" },
                             { .name = "sound" },
                             { .name = "wifi" } };

static inline struct radios *
radios_data(id self)
{
	return (struct radios *)((char *)self + r_off);
}

static inline int32_t
audio_get_prop(uint32_t dev, const AAddr *addr, void *out, uint32_t sz)
{
	return AudioObjectGetPropertyData(dev, addr, 0, NULL, &sz, out);
}

static inline void
audio_set_listener(int on, uint32_t dev, const AAddr *addr, ABlk blk)
{
	if (on)
		AudioObjectAddPropertyListenerBlock(dev, addr, snd_q, blk);
	else
		AudioObjectRemovePropertyListenerBlock(dev, addr, snd_q, blk);
}

static Applet *
find_app(const char *nm)
{
	size_t i;

	for (i = 0; nm && i < LEN(applets); i++)
		if (!strcmp(nm, applets[i].name))
			return &applets[i];
	return NULL;
}

int
tray_applet_state(const char *nm, const char **ic, const char **lb)
{
	Applet *a = find_app(nm);

	if (!a)
		return 0;
	*ic = a->icon;
	*lb = a->label;
	return 1;
}

static void
set_app(const char *ic, const char *lb, void *ctx)
{
	Applet *a = ctx;

	if (strcmp(ic, a->icon) || strcmp(lb, a->label)) {
		strlcpy(a->icon, ic, sizeof(a->icon));
		strlcpy(a->label, lb, sizeof(a->label));
		if (notify)
			notify(notify_ctx);
	}
}

void
tray_battery_read(char *ic, size_t isz, char *lb, size_t lsz)
{
	CFTypeRef info = IOPSCopyPowerSourcesInfo();
	CFArrayRef list = info ? IOPSCopyPowerSourcesList(info) : NULL;
	CFIndex i, n = list ? CFArrayGetCount(list) : 0;
	CFStringRef cc = CFSTR("com.apple.controlcenter");
	CFPropertyListRef pv;
	int found = 0, sh = 0;

	snprintf(lb, lsz, "%s", "");
	for (i = 0; i < n && !found; i++) {
		CFDictionaryRef s = IOPSGetPowerSourceDescription(
			info, CFArrayGetValueAtIndex(list, i));
		CFStringRef t =
			s ? CFDictionaryGetValue(s, CFSTR("Type")) : NULL;
		CFStringRef st;
		CFNumberRef num;
		int cur = 0, max = 100, pct;

		if (!t || !CFEqual(t, CFSTR("InternalBattery")))
			continue;
		if ((num = CFDictionaryGetValue(s, CFSTR("Current Capacity"))))
			CFNumberGetValue(num, kCFNumberIntType, &cur);
		if ((num = CFDictionaryGetValue(s, CFSTR("Max Capacity"))))
			CFNumberGetValue(num, kCFNumberIntType, &max);
		st = CFDictionaryGetValue(s, CFSTR("Power Source State"));
		pct = max > 0 ? (int)lround(cur * 100.0 / max) : 0;
		battery_icon(1, pct, st && CFEqual(st, CFSTR("AC Power")), ic,
		             isz);
		if ((pv = CFPreferencesCopyValue(
			     CFSTR("BatteryShowPercentage"), cc,
			     kCFPreferencesCurrentUser,
			     kCFPreferencesCurrentHost))) {
			if (CFGetTypeID(pv) == CFBooleanGetTypeID())
				sh = CFBooleanGetValue(pv);
			else if (CFGetTypeID(pv) == CFNumberGetTypeID())
				CFNumberGetValue(pv, kCFNumberIntType, &sh);
			CFRelease(pv);
		}
		if (sh)
			snprintf(lb, lsz, "%d%%", pct);
		found = 1;
	}
	if (!found)
		battery_icon(0, 0, 0, ic, isz);
	if (list)
		CFRelease(list);
	if (info)
		CFRelease(info);
}

static void
bat_post(void)
{
	if (bat_q)
		return;
	bat_q = 1;
	dispatch_async(dispatch_get_main_queue(), ^{
	  char ic[32], lb[16];
	  bat_q = 0;
	  if (bat_on) {
		  tray_battery_read(ic, sizeof(ic), lb, sizeof(lb));
		  set_app(ic, lb, &applets[0]);
	  }
	});
}

size_t
tray_keyboard_count(void)
{
	const void *k[2] = { kTISPropertyInputSourceCategory,
	                     kTISPropertyInputSourceIsSelectCapable };
	const void *v[2] = { kTISCategoryKeyboardInputSource, kCFBooleanTrue };
	CFDictionaryRef f =
		CFDictionaryCreate(0, k, v, 2, &kCFTypeDictionaryKeyCallBacks,
		                   &kCFTypeDictionaryValueCallBacks);
	CFArrayRef s;
	size_t n = 0;

	if (f) {
		if ((s = TISCreateInputSourceList(f, 0))) {
			n = (size_t)CFArrayGetCount(s);
			CFRelease(s);
		}
		CFRelease(f);
	}
	return n;
}

void
tray_keyboard_format(size_t src, const char *lang, char *ic, size_t isz,
                     char *lb, size_t lsz)
{
	char *d;
	int has = 0;

	if (ic && isz)
		ic[0] = '\0';
	if (lb && lsz)
		lb[0] = '\0';
	if (src <= 1)
		return;
	if (lang && *lang) {
		if (lb && lsz) {
			snprintf(lb, lsz, "%s", lang);
			if ((d = strchr(lb, '-')))
				*d = '\0';
			has = lb[0] != '\0';
		} else {
			has = lang[0] != '-';
		}
	}
	if (ic && isz)
		snprintf(ic, isz, "%s", has ? "" : "input-keyboard");
}

void
tray_keyboard_read(char *ic, size_t isz, char *lb, size_t lsz)
{
	CFTypeRef src;
	char raw[64] = "";
	size_t n = tray_keyboard_count();

	if (n > 1 && (src = TISCopyCurrentKeyboardInputSource())) {
		CFArrayRef l = TISGetInputSourceProperty(
			src, kTISPropertyInputSourceLanguages);
		if (l && CFArrayGetCount(l) &&
		    !CFStringGetCString(CFArrayGetValueAtIndex(l, 0), raw,
		                        sizeof(raw), kCFStringEncodingUTF8))
			raw[0] = '\0';
		CFRelease(src);
	}
	tray_keyboard_format(n, raw, ic, isz, lb, lsz);
}

static void
kb_note(CFNotificationCenterRef c, void *o, CFNotificationName n,
        const void *obj, CFDictionaryRef info)
{
	char ic[32], lb[16];

	(void)c;
	(void)o;
	(void)n;
	(void)obj;
	(void)info;
	if (kb_on) {
		tray_keyboard_read(ic, sizeof(ic), lb, sizeof(lb));
		kb_cb(ic, lb, kb_ctx);
	}
}

void
tray_keyboard_start(TrayStateChanged cb, void *ctx)
{
	CFNotificationCenterRef c = CFNotificationCenterGetDistributedCenter();

	tray_keyboard_stop();
	kb_cb = cb;
	kb_ctx = ctx;
	kb_on = 1;
	CFNotificationCenterAddObserver(
		c, &kb_on, kb_note,
		kTISNotifySelectedKeyboardInputSourceChanged, NULL,
		CFNotificationSuspensionBehaviorDeliverImmediately);
	CFNotificationCenterAddObserver(
		c, &kb_on, kb_note,
		kTISNotifyEnabledKeyboardInputSourcesChanged, NULL,
		CFNotificationSuspensionBehaviorDeliverImmediately);
	kb_note(NULL, NULL, NULL, NULL, NULL);
}

void
tray_keyboard_stop(void)
{
	CFNotificationCenterRef c = CFNotificationCenterGetDistributedCenter();

	if (!kb_on)
		return;
	kb_on = 0;
	CFNotificationCenterRemoveObserver(
		c, &kb_on, kTISNotifySelectedKeyboardInputSourceChanged, NULL);
	CFNotificationCenterRemoveObserver(
		c, &kb_on, kTISNotifyEnabledKeyboardInputSourcesChanged, NULL);
}

const char *
tray_playing_icon(int p)
{
	return p ? "media-playback-playing" : "media-playback-paused";
}

static void
mr_req(void)
{
	if (mr_busy) {
		mr_again = 1;
		return;
	}
	mr_busy = 1;
	mr_get(dispatch_get_main_queue(), ^(Boolean p) {
	  const char *ic;
	  mr_busy = 0;
	  if (!mr_on)
		  return;
	  if (mr_again) {
		  mr_again = 0;
		  mr_req();
	  } else if ((ic = tray_playing_icon(p)) != mr_shown) {
		  mr_shown = ic;
		  mr_cb(ic, "", mr_ctx);
	  }
	});
}

static void
mr_note(CFNotificationCenterRef c, void *o, CFNotificationName n,
        const void *obj, CFDictionaryRef info)
{
	(void)c;
	(void)o;
	(void)n;
	(void)obj;
	(void)info;
	if (mr_on)
		mr_req();
}

void
tray_playing_start(TrayStateChanged cb, void *ctx)
{
	void *fw;
	CFStringRef *nm;

	tray_playing_stop();
	mr_cb = cb;
	mr_ctx = ctx;
	mr_shown = NULL;
	mr_on = 1;
	if (!mr_load) {
		mr_load = 1;
		fw = dlopen("/System/Library/PrivateFrameworks/"
		            "MediaRemote.framework/MediaRemote",
		            RTLD_NOW);
		if (fw) {
			mr_get = dlsym(fw, "MRMediaRemoteGetNowPlayingApplicat"
			                   "ionIsPlaying");
			mr_reg = dlsym(fw, "MRMediaRemoteRegisterForNowPlaying"
			                   "Notifications");
			mr_unreg = dlsym(fw, "MRMediaRemoteUnregisterForNowPla"
			                     "yingNotifications");
			nm = dlsym(fw, "kMRMediaRemoteNowPlayingApplicationIsP"
			               "layingDidChangeNotification");
			mr_nm = nm ? *nm : NULL;
		}
	}
	if (mr_reg && !mr_registered) {
		mr_reg(dispatch_get_main_queue());
		mr_registered = 1;
	}
	if (!mr_get) {
		mr_shown = tray_playing_icon(1);
		mr_cb(mr_shown, "", mr_ctx);
	} else {
		CFNotificationSuspensionBehavior sb =
			CFNotificationSuspensionBehaviorDeliverImmediately;
		if (mr_nm)
			CFNotificationCenterAddObserver(
				CFNotificationCenterGetLocalCenter(), &mr_on,
				mr_note, mr_nm, NULL, sb);
		mr_req();
	}
}

void
tray_playing_stop(void)
{
	if (!mr_on)
		return;
	mr_on = 0;
	mr_again = 0;
	if (mr_nm)
		CFNotificationCenterRemoveObserver(
			CFNotificationCenterGetLocalCenter(), &mr_on, mr_nm,
			NULL);
	if (mr_registered && mr_unreg) {
		mr_unreg();
		mr_registered = 0;
	}
}

const char *
tray_sound_icon(int m, double v)
{
	long p = !m && isfinite(v) && v > 0 ? lround(v * 100) : 0;

	if (p <= 0)
		return "audio-volume-muted";
	if (p <= 25)
		return "audio-volume-low";
	if (p <= 75)
		return "audio-volume-medium";
	return "audio-volume-high";
}

static void
snd_read(int rv, int rm)
{
	const char *ic;
	uint64_t gen = __atomic_load_n(&snd_gen, __ATOMIC_ACQUIRE);

	if (!__atomic_load_n(&snd_on, __ATOMIC_ACQUIRE))
		return;
	if (rv && snd_hasv)
		audio_get_prop(snd_dev, &snd_vol, &snd_v, sizeof(snd_v));
	if (rm && snd_hasm)
		audio_get_prop(snd_dev, &snd_mute, &snd_m, sizeof(snd_m));
	ic = tray_sound_icon(snd_m != 0, snd_v);
	if (ic != snd_shown) {
		snd_shown = ic;
		dispatch_async(dispatch_get_main_queue(), ^{
		  if (__atomic_load_n(&snd_on, __ATOMIC_ACQUIRE) &&
		      __atomic_load_n(&snd_gen, __ATOMIC_ACQUIRE) == gen)
			  snd_cb(ic, "", snd_ctx);
		});
	}
}

static void
snd_bind(int on)
{
	size_t i;

	if (snd_dev) {
		if (snd_hasv)
			audio_set_listener(0, snd_dev, &snd_vol, snd_lcb);
		if (snd_hasm)
			audio_set_listener(0, snd_dev, &snd_mute, snd_lcb);
		snd_dev = 0;
		snd_hasv = 0;
		snd_hasm = 0;
	}
	snd_v = 1;
	snd_m = 0;
	snd_shown = NULL;
	if (!on ||
	    audio_get_prop(AUDIO_SYSTEM_OBJECT, &snd_out, &snd_dev,
	                   sizeof(snd_dev)) ||
	    !snd_dev) {
		snd_dev = 0;
		return;
	}
	for (i = 0; i < LEN(snd_vols) && !snd_hasv; i++) {
		if (AudioObjectHasProperty(snd_dev, &snd_vols[i])) {
			snd_vol = snd_vols[i];
			snd_hasv = 1;
		}
	}
	snd_hasm = AudioObjectHasProperty(snd_dev, &snd_mute);
	if (snd_hasv)
		audio_set_listener(1, snd_dev, &snd_vol, snd_lcb);
	if (snd_hasm)
		audio_set_listener(1, snd_dev, &snd_mute, snd_lcb);
}

void
tray_sound_start(TrayStateChanged cb, void *ctx)
{
	uint64_t gen;

	tray_sound_stop();
	if (!snd_q) {
		snd_q = dispatch_queue_create("org.makde.tray-sound", 0);
		snd_lcb = ^(uint32_t n, const AAddr *w) {
		  int m = 0, o = 0;
		  uint32_t i;
		  for (i = 0; i < n; i++) {
			  if (w[i].s == 'mute')
				  m = 1;
			  else
				  o = 1;
		  }
		  snd_read(o, m);
		};
		snd_ocb = ^(uint32_t n, const AAddr *w) {
		  (void)n;
		  (void)w;
		  snd_bind(1);
		  snd_read(1, 1);
		};
	}
	snd_cb = cb;
	snd_ctx = ctx;
	gen = __atomic_add_fetch(&snd_gen, 1, __ATOMIC_ACQ_REL);
	__atomic_store_n(&snd_on, 1, __ATOMIC_RELEASE);
	dispatch_async(snd_q, ^{
	  if (!__atomic_load_n(&snd_on, __ATOMIC_ACQUIRE) ||
	      __atomic_load_n(&snd_gen, __ATOMIC_ACQUIRE) != gen)
		  return;
	  audio_set_listener(1, AUDIO_SYSTEM_OBJECT, &snd_out, snd_ocb);
	  snd_bind(1);
	  snd_read(1, 1);
	});
}

void
tray_sound_stop(void)
{
	if (!__atomic_load_n(&snd_on, __ATOMIC_ACQUIRE))
		return;
	__atomic_store_n(&snd_on, 0, __ATOMIC_RELEASE);
	__atomic_add_fetch(&snd_gen, 1, __ATOMIC_ACQ_REL);
	dispatch_sync(snd_q, ^{
	  audio_set_listener(0, AUDIO_SYSTEM_OBJECT, &snd_out, snd_ocb);
	  snd_bind(0);
	});
}

static void
r_main(id self, void (^fn)(int))
{
	CFRetain(self);
	dispatch_async(dispatch_get_main_queue(), ^{
	  void *p = objc_autoreleasePoolPush();
	  fn(radios == self && radios_data(self)->active);
	  objc_autoreleasePoolPop(p);
	  CFRelease(self);
	});
}

static void
report_wifi(id self)
{
	struct radios *r = radios_data(self);
	id ifc = r->client ? MID(r->client, "interface") : nil;
	id inm = ifc ? MID(ifc, "interfaceName") : nil;
	int on = ifc && MB(ifc, "powerOn");
	int lvl = on ? mkd_wifi_level(ML(ifc, "rssiValue")) : -2;

	pthread_mutex_lock(&wifi_lk);
	strlcpy(r->wifi_if, inm ? mkd_utf8(inm) : "", sizeof(r->wifi_if));
	r->wifi_on = on;
	r->wifi_lvl = lvl;
	pthread_mutex_unlock(&wifi_lk);
	set_app(mkd_wifi_icon(lvl), "", &applets[6]);
}

static void
report_bt(id s)
{
	id c = MC("IOBluetoothHostController", "defaultController");
	int on = c && MSG(int, c, "powerState") == BT_POWER_ON;
	const char *ic;

	if (!on)
		ic = "network-bluetooth-inactive";
	else if (mkd_count(radios_data(s)->links))
		ic = "network-bluetooth-activated";
	else
		ic = "network-bluetooth";
	set_app(ic, "", &applets[1]);
}

static void
watch_dev(id self, id dev)
{
	struct radios *r = radios_data(self);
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
	r_main(self, ^(int ok) {
	  if (ok)
		  report_wifi(self);
	});
}

static void
r_qual(id self, SEL cmd, id nm, long rssi, double rate)
{
	struct radios *r = radios_data(self);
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
		r_main(self, ^(int ok) {
		  int cur;
		  if (!ok)
			  return;
		  pthread_mutex_lock(&wifi_lk);
		  cur = radios_data(self)->wifi_on ?
			        radios_data(self)->wifi_lvl :
			        -2;
		  pthread_mutex_unlock(&wifi_lk);
		  set_app(mkd_wifi_icon(cur), "", &applets[6]);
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
	r_main(self, ^(int ok) {
	  if (ok) {
		  struct radios *r = radios_data(self);
		  id a;
		  int handle = !disc;
		  if (disc && dev && (a = MID(dev, "addressString")) &&
		      MSG1(id, r->links, "objectForKey:", id, a) == note) {
			  MV(note, "unregister");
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
r_stop_obj(id self)
{
	struct radios *r = radios_data(self);
	id vals, nc = mkd_nc();
	size_t i, n;

	pthread_mutex_lock(&wifi_lk);
	r->active = 0;
	r->wifi_on = 0;
	r->wifi_if[0] = '\0';
	pthread_mutex_unlock(&wifi_lk);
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
	if (r->client) {
		MV1(r->client, "setDelegate:", id, nil);
		MSG1(BOOL, r->client,
		     "stopMonitoringAllEventsAndReturnError:", id *, NULL);
		mkd_assign(&r->client, nil);
	}
}

static void
r_dealloc(id s, SEL c)
{
	r_stop_obj(s);
	MSUPER(void, s, objc_getClass("NSObject"), c);
}

int
tray_applets_known(const char *a)
{
	return find_app(a) != NULL;
}

int
tray_applets_active(const char *nm)
{
	Applet *a = find_app(nm);
	return a && (*a->icon || *a->label);
}

void
tray_applets_watch(const char *artdir, void (*changed)(void *), void *ctx)
{
	static const struct mkd_method_desc m[] = {
		{ "dealloc", (IMP)r_dealloc, NULL },
		{ "powerStateDidChangeForWiFiInterfaceWithName:", (IMP)r_wifi,
		  "v@:@" },
		{ "linkDidChangeForWiFiInterfaceWithName:", (IMP)r_wifi,
		  "v@:@" },
		{ "linkQualityDidChangeForWiFiInterfaceWithName:rssi:"
		  "transmitRate:",
		  (IMP)r_qual, "v@:@qd" },
		{ "connected:device:", (IMP)r_bt, "v@:@@" },
		{ "disconnected:device:", (IMP)r_bt, "v@:@@" },
	};
	static const long ev[3] = { CW_EVENT_POWER_CHANGED,
	                            CW_EVENT_LINK_CHANGED,
	                            CW_EVENT_LINK_QUALITY_CHANGED };
	id bn[2] = { IOBluetoothHostControllerPoweredOnNotification,
	             IOBluetoothHostControllerPoweredOffNotification };
	id nc = mkd_nc(), mq = MC("NSOperationQueue", "mainQueue"), paired, o;
	struct radios *r;
	Protocol *pr;
	size_t i, n;
	void *pool;

	tray_applets_unwatch();
	tray_art_root(artdir);
	notify = changed;
	notify_ctx = ctx;
	tray_battery_read(applets[0].icon, sizeof(applets[0].icon),
	                  applets[0].label, sizeof(applets[0].label));
	for (i = 0; i < 3; i++) {
		if (notify_register_dispatch(bat_ev[i], &bat_tok[i],
		                             dispatch_get_main_queue(),
		                             ^(int t) {
					       (void)t;
					       bat_post();
					     })) {
			while (i--)
				notify_cancel(bat_tok[i]);
			break;
		}
	}
	if (i == 3)
		bat_on = 1;
	tray_keyboard_start(set_app, &applets[3]);
	tray_playing_start(set_app, &applets[4]);
	tray_sound_start(set_app, &applets[5]);
	if (!r_cls &&
	    (r_cls = mkd_define_class("NSObject", "MKDTrayRadios_",
	                              sizeof(struct radios), m, LEN(m),
	                              &r_off)) &&
	    (pr = objc_getProtocol("CWEventDelegate")))
		class_addProtocol(r_cls, pr);
	if (!r_cls || !(radios = o = MID(MID((id)r_cls, "alloc"), "init")))
		return;
	r = radios_data(o);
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
			     if (radios == o && r->active)
				     report_bt(o);
			   }));
	}
	report_bt(o);
	objc_autoreleasePoolPop(pool);
}

void
tray_applets_unwatch(void)
{
	id old = radios;
	size_t i;

	if (bat_on) {
		bat_on = 0;
		for (i = 0; i < 3; i++)
			notify_cancel(bat_tok[i]);
	}
	tray_keyboard_stop();
	tray_playing_stop();
	tray_sound_stop();
	radios = nil;
	if (old) {
		r_stop_obj(old);
		CFRelease(old);
	}
	applets[3].icon[0] = '\0';
	applets[3].label[0] = '\0';
	notify = NULL;
}
