#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <ImageIO/ImageIO.h>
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

#include "../image.h"
#include "../menubar/battery-icon.h"
#include "../menubar/wifi-level.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "../text-line.h"
#include "icon-highlight.h"
#include "tray-applets.h"
#include "tray-placement.h"

typedef struct {
	uint32_t s, sc, el;
} AAddr;
typedef void (^ABlk)(uint32_t, const AAddr *);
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
extern id const kCAMediaTimingFunctionLinear,
	IOBluetoothHostControllerPoweredOnNotification,
	IOBluetoothHostControllerPoweredOffNotification;

#define EXP_K (id) CFSTR("mak4.expander.expanded")
#define DG(d, k) CFDictionaryGetValue((d), CFSTR(k))
#define IF(c, e) ((c) ? ((e), 0) : 0)
#define REL(x) IF((x), CFRelease(x))
#define DQ dispatch_get_main_queue()
#define CADD(c, o, f, n) \
        CFNotificationCenterAddObserver((c), (o), (f), (n), 0, 4)
#define CRM(c, o, n) CFNotificationCenterRemoveObserver((c), (o), (n), 0)
#define AGET(d, a, v) \
        (sz = sizeof(v), AudioObjectGetPropertyData((d), (a), 0, 0, &sz, &(v)))
#define ALSN(on, d, a, b)                             \
        ((on) ? AudioObjectAddPropertyListenerBlock : \
                AudioObjectRemovePropertyListenerBlock)((d), (a), snd_q, (b))
#define S(o, s, v) MV1((o), (s), id, (v))
#define M1(o, s, a) MSG1(id, (o), (s), id, (a))
#define M(s, f, e) { s, (IMP)(f), e }
#define ST(s) ((struct radios *)((char *)(s) + r_off))
#define SN snprintf
#define RM CGRectMake
#define N mak4_number
#define K_SEL kTISNotifySelectedKeyboardInputSourceChanged
#define K_EN kTISNotifyEnabledKeyboardInputSourcesChanged
#define SRN sel_registerName
#define AS mak4_assign
#define FN(R, n, a, ...)     \
        R n a                \
        {                    \
                __VA_ARGS__; \
        }

typedef struct {
	const char *name;
	char icon[32], label[16];
} Applet;
struct TrayCell {
	char icon[48], label[32];
	double w, h, scale;
	int hovered, drawn;
	CGColorRef color;
};
struct radios {
	id client, connect, links, bobs[2];
	char wifi_if[32];
	int active, wifi_on, wifi_lvl;
};
struct tray_cell_cache_entry {
	char icon[48], label[32];
	double w, h, scale;
	int hovered;
	CGColorRef color;
	CGImageRef img;
};
static struct tray_cell_cache_entry cell_cache[32];
static size_t cell_cache_n;
static pthread_mutex_t wifi_lk = PTHREAD_MUTEX_INITIALIZER;
static char art_root[PATH_MAX];
static CFMutableDictionaryRef art_cache;
static const char *bat_ev[3] = { "com.apple.system.powersources.percent",
                                 "com.apple.system.powersources.source",
                                 "com.apple.system.powersources.attach" };
static int bat_tok[3], bat_on, bat_q, kb_on, mr_load, mr_on, mr_busy, mr_again,
	snd_hasv, snd_hasm, snd_on;
static TrayStateChanged kb_cb, mr_cb, snd_cb;
static void *kb_ctx, *mr_ctx, *snd_ctx, *notify_ctx;
static void (*notify)(void *), (*mr_get)(dispatch_queue_t, void (^)(Boolean));
static CFStringRef mr_nm;
static const char *mr_shown, *snd_shown;
static const AAddr snd_out = { 'dOut', 'glob', 0 },
		   snd_mute = { 'mute', 'outp', 0 },
		   snd_vols[3] = { { 'volm', 'outp', 0 },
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

FN(static Applet *, find_app, (const char *nm), size_t i;
   for (i = 0; nm && i < 7;
        i++) if (!strcmp(nm, applets[i].name)) return &applets[i];
   return 0)
FN(static void, set_app, (const char *ic, const char *lb, void *ctx),
   Applet *a = ctx;
   if (strcmp(ic, a->icon) || strcmp(lb, a->label)) strlcpy(a->icon, ic, 32),
   strlcpy(a->label, lb, 16), IF(notify, notify(notify_ctx)))
FN(static CGContextRef, mk_ctx, (size_t w, size_t h, size_t bpr, uint32_t fl),
   CGColorSpaceRef sp = CGColorSpaceCreateDeviceRGB();
   CGContextRef cx = CGBitmapContextCreate(0, w, h, 8, bpr, sp, fl);
   return CGColorSpaceRelease(sp), cx)
static void
cell_cache_clear(void)
{
	size_t i;

	for (i = 0; i < cell_cache_n; i++) {
		REL(cell_cache[i].color);
		IF(cell_cache[i].img, CGImageRelease(cell_cache[i].img));
	}
	memset(cell_cache, 0, sizeof(cell_cache));
	cell_cache_n = 0;
}
static CGImageRef
cell_cache_get(const char *ic, const char *lb, double w, double h, double sc,
               int hov, CGColorRef col)
{
	size_t i;
	struct tray_cell_cache_entry e;

	for (i = cell_cache_n; i-- > 0;) {
		e = cell_cache[i];
		if (!strcmp(e.icon, ic) && !strcmp(e.label, lb) && e.w == w &&
		    e.h == h && e.scale == sc && e.hovered == hov &&
		    (e.color == col ||
		     (e.color && col && CGColorEqualToColor(e.color, col)))) {
			memmove(&cell_cache[i], &cell_cache[i + 1],
			        (cell_cache_n - i - 1) * sizeof(e));
			cell_cache[cell_cache_n - 1] = e;
			return CGImageRetain(e.img);
		}
	}
	return 0;
}
static void
cell_cache_put(const char *ic, const char *lb, double w, double h, double sc,
               int hov, CGColorRef col, CGImageRef img)
{
	struct tray_cell_cache_entry e;

	if (!img)
		return;
	if (cell_cache_n == 32) {
		REL(cell_cache[0].color);
		CGImageRelease(cell_cache[0].img);
		memmove(&cell_cache[0], &cell_cache[1], 31 * sizeof(e));
		cell_cache_n--;
	}
	memset(&e, 0, sizeof(e));
	strlcpy(e.icon, ic, sizeof(e.icon));
	strlcpy(e.label, lb, sizeof(e.label));
	e.w = w, e.h = h, e.scale = sc, e.hovered = hov;
	e.color = col ? CGColorRetain(col) : 0;
	e.img = CGImageRetain(img);
	cell_cache[cell_cache_n++] = e;
}
FN(void, tray_art_root, (const char *d), REL(art_cache), art_cache = 0,
   cell_cache_clear(), SN(art_root, PATH_MAX, "%s", d))
CGImageRef
tray_art(const char *nm, int ret, int act)
{
	CGImageRef img = 0, pl;
	CFStringRef k;
	char p[PATH_MAX];
	int sz[2] = { ret ? 44 : 22, ret ? 22 : 44 }, i;
	if (!art_cache && !(art_cache = CFDictionaryCreateMutable(
				    0, 0, &kCFTypeDictionaryKeyCallBacks,
				    &kCFTypeDictionaryValueCallBacks)))
		return 0;
	if (!(k = CFStringCreateWithFormat(0, 0, CFSTR("%s/%d/%d"), nm,
	                                   ret != 0, act != 0)))
		return 0;
	if (!(img = (void *)CFDictionaryGetValue(art_cache, k))) {
		if (act && (pl = tray_art(nm, ret, 0))) {
			size_t w = CGImageGetWidth(pl),
			       h = CGImageGetHeight(pl);
			CGContextRef cx = mk_ctx(
				w, h, w * 4, kCGImageAlphaPremultipliedLast);
			if (!cx)
				return CFRelease(k), pl;
			CGContextDrawImage(cx, RM(0, 0, w, h), pl);
			mak4_icon_highlight(CGBitmapContextGetData(cx), w * h,
			                    0.7);
			img = CGBitmapContextCreateImage(cx),
			CGContextRelease(cx);
			if (!img)
				return CFRelease(k), pl;
		} else if (!act)
			for (i = 0; i < 2 && !img; i++)
				if (SN(p, PATH_MAX, "%s/%s/%d.png", art_root,
				       nm, sz[i]) < PATH_MAX)
					img = mak4_image_load(p);
		IF(img, (CFDictionarySetValue(art_cache, k, img),
		         CGImageRelease(img)));
	}
	return CFRelease(k), img;
}
CGImageRef
tray_art_create_cell(double w, double h, double sc, CGImageRef ic,
                     const char *lb, CGColorRef col)
{
	CGContextRef cx;
	CGImageRef img;
	CGRect p;
	CTLineRef ln = 0;
	CGFloat a, d;
	double tw = 0, x;
	CFStringRef s;
	if (!isfinite(w) || !isfinite(h) || !isfinite(sc) || w <= 0 ||
	    h <= 0 || sc <= 0 ||
	    !(cx = mk_ctx((size_t)ceil(w * sc), (size_t)ceil(h * sc), 0,
	                  kCGImageAlphaPremultipliedFirst |
	                          kCGBitmapByteOrder32Little)))
		return 0;
	CGContextScaleCTM(cx, sc, sc);
	if (lb && *lb && col)
		s = CFStringCreateWithCString(0, lb, 0x8000100),
		IF((ln = mak4_text_line(s, 0, col, 13)),
		   tw = CTLineGetTypographicBounds(ln, &a, &d, 0)),
		REL(s);
	p = tray_content_rect(
		CGSizeMake(w, h),
		CGSizeMake((ic ? 22 : 0) + (ln ? tw + (ic ? 3 : 0) : 0), 22),
		sc);
	x = p.origin.x;
	IF(ln, (CGContextSetTextPosition(cx, x, round((h - a + d) / 2)),
	        CTLineDraw(ln, cx), CFRelease(ln), x += tw + 3));
	IF(ic, (CGContextSetInterpolationQuality(cx, kCGInterpolationHigh),
	        CGContextDrawImage(cx, RM(x, p.origin.y, 22, 22), ic)));
	return img = CGBitmapContextCreateImage(cx), CGContextRelease(cx), img;
}
static id
exp_glyph(id l, const char *nm, int mk)
{
	id subs = MID(l, "sublayers"), g, gn;
	size_t i, n = mak4_count(subs);
	for (i = 0; i < n; i++)
		if (mak4_kind((gn = MID((g = mak4_at(subs, i)), "name")),
		              "NSString") &&
		    !strcmp(mak4_utf8(gn), nm))
			return g;
	return mk ? (g = MC("CALayer", "layer"), S(g, "setName:", STR(nm)),
	             S(l, "addSublayer:", g), g) :
	            0;
}
static void
exp_up(id g, const char *ic, int up, double w, double h, double sc, int hov,
       int chg, double fr, double to, double dur)
{
	static const char *pk[2][2] = { { "transform.rotation.z", "rotation" },
	                                { "opacity", "opacity" } };
	CGImageRef img = tray_art(ic, sc > 1, hov);
	CGPoint c = CGPointMake(w / 2, h / 2);
	CGRect box = RM(0, 0, 22, 22);
	double off = up ? -1 : 0,
	       a[2] = { (fr + off) * M_PI, up ? fr : 1 - fr },
	       b[2] = { (to + off) * M_PI, up ? to : 1 - to };
	id lin, an;
	int i;
	if (MID(g, "contents") != (id)img)
		S(g, "setContents:", (id)img),
			MV1(g, "setContentsScale:", CGFloat,
			    img ? CGImageGetWidth(img) / 22.0 : sc);
	IF(!CGRectEqualToRect(MSG(CGRect, g, "bounds"), box),
	   MV1(g, "setBounds:", CGRect, box));
	IF(!CGPointEqualToPoint(MSG(CGPoint, g, "position"), c),
	   MV1(g, "setPosition:", CGPoint, c));
	if (!chg)
		return;
	MV2(g, "setValue:forKeyPath:", id, N(b[0]), id, STR(pk[0][0]));
	MV1(g, "setOpacity:", float, (float)b[1]);
	if (dur <= 0) {
		MV(g, "removeAllAnimations");
		return;
	}
	lin = M1(CLS("CAMediaTimingFunction"),
	         "functionWithName:", kCAMediaTimingFunctionLinear);
	for (i = 0; i < 2; i++)
		an = M1(CLS("CABasicAnimation"),
		        "animationWithKeyPath:", STR(pk[i][0])),
		S(an, "setFromValue:", N(a[i])), S(an, "setToValue:", N(b[i])),
		MV1(an, "setDuration:", double, dur),
		S(an, "setTimingFunction:", lin),
		MV2(g, "addAnimation:forKey:", id, an, id, STR(pk[i][1]));
}
void
tray_expander_show(void *t, double w, double h, double sc, int ex, int hov)
{
	id l = t, dn = exp_glyph(l, "down", 1), up = exp_glyph(l, "up", 1),
	   sh = MID(dn, "presentationLayer"),
	   was = M1(l, "valueForKey:", EXP_K);
	int wnt = ex != 0, chg = !was || MSG(int, was, "intValue") != wnt;
	double to = wnt ? 1 : 0,
	       fr = was ? 1.0 - (double)MSG(float, sh ? sh : dn, "opacity") :
	                  to;
	double dur = fabs(to - fr) * 0.1;
	mak4_tx_begin(),
		exp_up(dn, "arrow-down", 0, w, h, sc, hov, chg, fr, to, dur);
	exp_up(up, "arrow-up", 1, w, h, sc, hov, chg, fr, to, dur);
	IF(chg, MV2(l, "setValue:forKey:", id, mak4_integer(wnt), id, EXP_K)),
		mak4_tx_commit();
}
FN(void, tray_expander_clear, (void *t), id l = t; id g;
   if (!l || !M1(l, "valueForKey:", EXP_K)) return;
   mak4_tx_begin(),
   IF((g = exp_glyph(l, "down", 0)), MV(g, "removeFromSuperlayer")),
   IF((g = exp_glyph(l, "up", 0)), MV(g, "removeFromSuperlayer")),
   MV2(l, "setValue:forKey:", id, 0, id, EXP_K), mak4_tx_commit())
void
tray_battery_read(char *ic, size_t isz, char *lb, size_t lsz)
{
	CFTypeRef info = IOPSCopyPowerSourcesInfo();
	CFArrayRef list = info ? IOPSCopyPowerSourcesList(info) : 0;
	CFIndex i, n = list ? CFArrayGetCount(list) : 0;
	CFStringRef cc = CFSTR("com.apple.controlcenter");
	CFPropertyListRef pv;
	int found = 0, sh = 0;
	for (SN(lb, lsz, "%s", ""), i = 0; i < n && !found; i++) {
		CFDictionaryRef s = IOPSGetPowerSourceDescription(
			info, CFArrayGetValueAtIndex(list, i));
		CFStringRef t = s ? DG(s, "Type") : 0, st;
		CFNumberRef num;
		int cur = 0, max = 100, pct;
		if (!t || !CFEqual(t, CFSTR("InternalBattery")))
			continue;
		IF((num = DG(s, "Current Capacity")),
		   CFNumberGetValue(num, kCFNumberIntType, &cur));
		IF((num = DG(s, "Max Capacity")),
		   CFNumberGetValue(num, kCFNumberIntType, &max));
		st = DG(s, "Power Source State"),
		pct = max > 0 ? (int)lround(cur * 100.0 / max) : 0;
		battery_icon(1, pct, st && CFEqual(st, CFSTR("AC Power")), ic,
		             isz);
		CFPreferencesAppSynchronize(cc);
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
		IF(sh, SN(lb, lsz, "%d%%", pct)), found = 1;
	}
	IF(!found, battery_icon(0, 0, 0, ic, isz)), REL(list), REL(info);
}
static void
bat_post(void)
{
	if (!bat_q && (bat_q = 1))
		dispatch_async(DQ, ^{
		  char ic[32], lb[16];
		  if ((bat_q = 0, bat_on))
			  tray_battery_read(ic, 32, lb, 16),
				  set_app(ic, lb, &applets[0]);
		});
}
size_t
tray_keyboard_count(void)
{
	const void *k[2] = { kTISPropertyInputSourceCategory,
	                     kTISPropertyInputSourceIsSelectCapable },
		   *v[2] = { kTISCategoryKeyboardInputSource, kCFBooleanTrue };
	CFDictionaryRef f =
		CFDictionaryCreate(0, k, v, 2, &kCFTypeDictionaryKeyCallBacks,
		                   &kCFTypeDictionaryValueCallBacks);
	CFArrayRef s;
	size_t n = 0;
	if (!f)
		return 0;
	IF((s = TISCreateInputSourceList(f, 0)),
	   (n = (size_t)CFArrayGetCount(s), CFRelease(s)));
	return CFRelease(f), n;
}
FN(void, tray_keyboard_format,
   (size_t src, const char *lang, char *ic, size_t isz, char *lb, size_t lsz),
   char *d;
   int has = 0; IF(ic && isz, ic[0] = 0), IF(lb &&lsz, lb[0] = 0);
   if (src <= 1) return;
   if (lang && *lang)
           has = lb && lsz ? (SN(lb, lsz, "%s", lang),
                              IF((d = strchr(lb, '-')), *d = 0), lb[0] != 0) :
                             lang[0] != '-';
   IF(ic && isz, SN(ic, isz, "%s", has ? "" : "input-keyboard")))
FN(
	void, tray_keyboard_read, (char *ic, size_t isz, char *lb, size_t lsz),
	CFTypeRef src;
	char raw[64] = ""; size_t n = tray_keyboard_count();
	if (n > 1 && (src = TISCopyCurrentKeyboardInputSource())) {
		CFArrayRef l = TISGetInputSourceProperty(
			src, kTISPropertyInputSourceLanguages);
		IF(l && CFArrayGetCount(l) &&
		           !CFStringGetCString(CFArrayGetValueAtIndex(l, 0),
		                               raw, 64, 0x8000100),
		   raw[0] = 0);
		CFRelease(src);
	} tray_keyboard_format(n, raw, ic, isz, lb, lsz))
FN(static void, kb_note,
   (CFNotificationCenterRef c, void *o, CFNotificationName n, const void *obj,
    CFDictionaryRef info),
   char ic[32];
   char lb[16]; (void)c, (void)o, (void)n, (void)obj, (void)info;
   if (kb_on) tray_keyboard_read(ic, 32, lb, 16), kb_cb(ic, lb, kb_ctx))
FN(void, tray_keyboard_start, (TrayStateChanged cb, void *ctx),
   CFNotificationCenterRef c = CFNotificationCenterGetDistributedCenter();
   tray_keyboard_stop(), kb_cb = cb, kb_ctx = ctx, kb_on = 1,
   CADD(c, &kb_on, kb_note, K_SEL), CADD(c, &kb_on, kb_note, K_EN),
   kb_note(0, 0, 0, 0, 0))
FN(void, tray_keyboard_stop, (void),
   CFNotificationCenterRef c = CFNotificationCenterGetDistributedCenter();
   if (kb_on && !(kb_on = 0)) CRM(c, &kb_on, K_SEL), CRM(c, &kb_on, K_EN))
FN(const char *, tray_playing_icon, (int p),
   return p ? "media-playback-playing" : "media-playback-paused")
static void
mr_req(void)
{
	if (mr_busy) {
		mr_again = 1;
		return;
	}
	mr_busy = 1, mr_get(DQ, ^(Boolean p) {
	  const char *ic;
	  if ((mr_busy = 0, !mr_on))
		  return;
	  if (mr_again)
		  mr_again = 0, mr_req();
	  else if ((ic = tray_playing_icon(p)) != mr_shown)
		  mr_shown = ic, mr_cb(ic, "", mr_ctx);
	});
}
FN(static void, mr_note,
   (CFNotificationCenterRef c, void *o, CFNotificationName n, const void *obj,
    CFDictionaryRef info),
   (void)c, (void)o, (void)n, (void)obj, (void)info, IF(mr_on, mr_req()))
void
tray_playing_start(TrayStateChanged cb, void *ctx)
{
	void *fw;
	void (*reg)(dispatch_queue_t);
	CFStringRef *nm;
	tray_playing_stop(), mr_cb = cb, mr_ctx = ctx, mr_shown = 0, mr_on = 1;
	if (!mr_load && (mr_load = 1) &&
	    (fw = dlopen("/System/Library/PrivateFrameworks/"
	                 "MediaRemote.framework/MediaRemote",
	                 RTLD_NOW)))
		mr_get = dlsym(
			fw, "MRMediaRemoteGetNowPlayingApplicationIsPlaying"),
		reg = dlsym(fw,
		            "MRMediaRemoteRegisterForNowPlayingNotifications"),
		nm = dlsym(fw, "kMRMediaRemoteNowPlayingApplicationIsPlayingDi"
		               "dChangeNotification"),
		mr_nm = nm ? *nm : 0, IF(reg, reg(DQ));
	if (!mr_get)
		mr_shown = tray_playing_icon(1), mr_cb(mr_shown, "", mr_ctx);
	else
		IF(mr_nm, CADD(CFNotificationCenterGetLocalCenter(), &mr_on,
		               mr_note, mr_nm)),
			mr_req();
}
FN(void, tray_playing_stop, (void),
   if (mr_on && !(mr_on = mr_again = 0) && mr_nm)
           CRM(CFNotificationCenterGetLocalCenter(), &mr_on, mr_nm))
FN(const char *, tray_sound_icon, (int m, double v),
   long p = !m && isfinite(v) && v > 0 ? lround(v * 100) : 0;
   return p <= 0  ? "audio-volume-muted" :
          p <= 25 ? "audio-volume-low" :
          p <= 75 ? "audio-volume-medium" :
                    "audio-volume-high")
static void
snd_read(int rv, int rm)
{
	uint32_t sz;
	const char *ic;
	IF(rv && snd_hasv, AGET(snd_dev, &snd_vol, snd_v));
	IF(rm && snd_hasm, AGET(snd_dev, &snd_mute, snd_m));
	if ((ic = tray_sound_icon(snd_m != 0, snd_v)) != snd_shown)
		snd_shown = ic, dispatch_async(DQ, ^{
		  IF(snd_on, snd_cb(ic, "", snd_ctx));
		});
}
static void
snd_bind(int on)
{
	uint32_t sz;
	size_t i;
	if (snd_dev)
		IF(snd_hasv, ALSN(0, snd_dev, &snd_vol, snd_lcb)),
			IF(snd_hasm, ALSN(0, snd_dev, &snd_mute, snd_lcb)),
			snd_dev = snd_hasv = snd_hasm = 0;
	snd_v = 1, snd_m = 0, snd_shown = 0;
	if (!on || AGET(1, &snd_out, snd_dev) || !snd_dev) {
		snd_dev = 0;
		return;
	}
	for (i = 0; i < 3 && !snd_hasv; i++)
		IF(AudioObjectHasProperty(snd_dev, &snd_vols[i]),
		   (snd_vol = snd_vols[i], snd_hasv = 1));
	snd_hasm = AudioObjectHasProperty(snd_dev, &snd_mute);
	IF(snd_hasv, ALSN(1, snd_dev, &snd_vol, snd_lcb)),
		IF(snd_hasm, ALSN(1, snd_dev, &snd_mute, snd_lcb));
}
void
tray_sound_start(TrayStateChanged cb, void *ctx)
{
	tray_sound_stop();
	if (!snd_q) {
		snd_q = dispatch_queue_create("org.mak4.tray-sound", 0);
		snd_lcb = ^(uint32_t n, const AAddr *w) {
		  int m = 0, o = 0;
		  uint32_t i;
		  for (i = 0; i < n; i++)
			  w[i].s == 'mute' ? (m = 1) : (o = 1);
		  snd_read(o, m);
		};
		snd_ocb = ^(uint32_t n, const AAddr *w) {
		  (void)n, (void)w, snd_bind(1), snd_read(1, 1);
		};
	}
	snd_cb = cb, snd_ctx = ctx, snd_on = 1;
	dispatch_sync(snd_q, ^{
	  ALSN(1, 1, &snd_out, snd_ocb), snd_bind(1), snd_read(1, 1);
	});
}
void
tray_sound_stop(void)
{
	if (snd_on && !(snd_on = 0))
		dispatch_sync(snd_q, ^{
		  ALSN(0, 1, &snd_out, snd_ocb), snd_bind(0);
		});
}
static void
r_main(id self, void (^fn)(int))
{
	CFRetain(self), dispatch_async(DQ, ^{
	  void *p = objc_autoreleasePoolPush();
	  fn(radios == self && ST(self)->active);
	  objc_autoreleasePoolPop(p), CFRelease(self);
	});
}
static void
report_wifi(id self)
{
	struct radios *r = ST(self);
	id ifc = r->client ? MID(r->client, "interface") : 0;
	id inm = ifc ? MID(ifc, "interfaceName") : 0;
	int on = ifc && MB(ifc, "powerOn");
	int lvl = on ? mak4_wifi_level(ML(ifc, "rssiValue")) : -2;

	pthread_mutex_lock(&wifi_lk);
	strlcpy(r->wifi_if, inm ? mak4_utf8(inm) : "", sizeof(r->wifi_if));
	r->wifi_on = on;
	r->wifi_lvl = lvl;
	pthread_mutex_unlock(&wifi_lk);
	set_app(mak4_wifi_icon(lvl), "", &applets[6]);
}
FN(static void, report_bt, (id s),
   id c = MC("IOBluetoothHostController", "defaultController");
   int on = c && MSG(int, c, "powerState") == 1;
   set_app(on ? (mak4_count(ST(s)->links) ? "network-bluetooth-activated" :
                                            "network-bluetooth") :
                "network-bluetooth-inactive",
           "", &applets[1]))
static void
watch_dev(id self, id dev)
{
	struct radios *r = ST(self);
	id a, l;
	if (dev && (a = MID(dev, "addressString")) &&
	    !M1(r->links, "objectForKey:", a) && MB(dev, "isConnected") &&
	    (l = MSG2(id, dev, "registerForDisconnectNotification:selector:",
	              id, self, SEL, SRN("disconnected:device:"))))
		mak4_set(r->links, a, l);
}
static void
r_wifi(id self, SEL cmd, id nm)
{
	(void)cmd, (void)nm, r_main(self, ^(int ok) {
	  IF(ok, report_wifi(self));
	});
}
static void
r_qual(id self, SEL cmd, id nm, long rssi, double rate)
{
	struct radios *r = ST(self);
	char nbuf[32];
	int lvl = mak4_wifi_level(rssi), wake = 0;

	(void)cmd, (void)rate;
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
	if (!wake)
		return;
	r_main(self, ^(int ok) {
	  int cur;

	  if (!ok)
		  return;
	  pthread_mutex_lock(&wifi_lk);
	  cur = ST(self)->wifi_on ? ST(self)->wifi_lvl : -2;
	  pthread_mutex_unlock(&wifi_lk);
	  set_app(mak4_wifi_icon(cur), "", &applets[6]);
	});
}
static void
r_bt(id self, SEL cmd, id note, id dev)
{
	int disc = cmd == SRN("disconnected:device:");
	IF(disc && note, CFRetain(note)), IF(dev, CFRetain(dev));
	r_main(self, ^(int ok) {
	  struct radios *r;
	  id a;
	  if (ok) {
		  r = ST(self);
		  if (!disc)
			  watch_dev(self, dev), report_bt(self);
		  else if (dev && (a = MID(dev, "addressString")) &&
			   M1(r->links, "objectForKey:", a) == note)
			  MV(note, "unregister"), mak4_del(r->links, a),
				  watch_dev(self, dev), report_bt(self);
	  }
	  IF(disc, REL(note)), REL(dev);
	});
}
static void
r_stop_obj(id self)
{
	struct radios *r = ST(self);
	id vals, nc = MC("NSNotificationCenter", "defaultCenter");
	size_t i, n;
	pthread_mutex_lock(&wifi_lk);
	r->active = 0;
	r->wifi_on = 0;
	r->wifi_if[0] = 0;
	pthread_mutex_unlock(&wifi_lk);
	for (i = 0; i < 2; i++)
		IF(r->bobs[i],
		   (S(nc, "removeObserver:", r->bobs[i]), AS(&r->bobs[i], 0)));
	IF(r->connect, (MV(r->connect, "unregister"), AS(&r->connect, 0)));
	if (r->links) {
		for (vals = MID(r->links, "allValues"), i = 0,
		    n = mak4_count(vals);
		     i < n; i++)
			MV(mak4_at(vals, i), "unregister");
		MV(r->links, "removeAllObjects"), AS(&r->links, 0);
	}
	if (r->client)
		S(r->client, "setDelegate:", 0),
			MSG1(BOOL, r->client,
			     "stopMonitoringAllEventsAndReturnError:", id *,
			     0),
			AS(&r->client, 0);
}
FN(static void, r_dealloc, (id s, SEL c), r_stop_obj(s),
   MSUPER(void, s, objc_getClass("NSObject"), c))
FN(int, tray_applets_known, (const char *a), return find_app(a) != 0)
FN(int, tray_applets_active, (const char *nm), Applet *a = find_app(nm);
   return a && (*a->icon || *a->label))
void
tray_applets_watch(const char *artdir, void (*changed)(void *), void *ctx)
{
	static const struct mak4_method_desc m[] = {
		M("dealloc", r_dealloc, 0),
		M("powerStateDidChangeForWiFiInterfaceWithName:", r_wifi,
		  "v@:@"),
		M("linkDidChangeForWiFiInterfaceWithName:", r_wifi, "v@:@"),
		M("linkQualityDidChangeForWiFiInterfaceWithName:rssi:"
		  "transmitRate:",
		  r_qual, "v@:@qd"),
		M("connected:device:", r_bt, "v@:@@"),
		M("disconnected:device:", r_bt, "v@:@@")
	};
	static const long ev[3] = { 1, 5, 6 };
	id bn[2] = { IOBluetoothHostControllerPoweredOnNotification,
	             IOBluetoothHostControllerPoweredOffNotification };
	id nc = MC("NSNotificationCenter", "defaultCenter"),
	   mq = MC("NSOperationQueue", "mainQueue"), paired, o;
	struct radios *r;
	Protocol *pr;
	size_t i, n;
	void *pool;
	tray_applets_unwatch(), tray_art_root(artdir), notify = changed,
						       notify_ctx = ctx;
	tray_battery_read(applets[0].icon, 32, applets[0].label, 16);
	for (i = 0; i < 3; i++)
		if (notify_register_dispatch(bat_ev[i], &bat_tok[i], DQ,
		                             ^(int t) {
					       (void)t, bat_post();
					     })) {
			while (i--)
				notify_cancel(bat_tok[i]);
			break;
		}
	IF(i == 3, (bat_on = 1, bat_post()));
	tray_keyboard_start(set_app, &applets[3]),
		tray_playing_start(set_app, &applets[4]);
	tray_sound_start(set_app, &applets[5]);
	if (!r_cls &&
	    (r_cls = mak4_define_class("NSObject", "MAK4TrayRadios_",
	                               sizeof(struct radios), m, 6, &r_off)) &&
	    (pr = objc_getProtocol("CWEventDelegate")))
		class_addProtocol(r_cls, pr);
	if (!r_cls || !(radios = o = MID(MID((id)r_cls, "alloc"), "init")))
		return;
	r = ST(o), pool = objc_autoreleasePoolPush();
	pthread_mutex_lock(&wifi_lk);
	r->active = 1;
	r->wifi_lvl = -99;
	pthread_mutex_unlock(&wifi_lk);
	if ((r->client = MC("CWWiFiClient", "new")))
		for (S(r->client, "setDelegate:", o), i = 0; i < 3; i++)
			MSG2(BOOL, r->client,
			     "startMonitoringEventWithType:error:", long,
			     ev[i], id *, 0);
	report_wifi(o), r->links = MC("NSMutableDictionary", "new");
	AS(&r->connect, MSG2(id, CLS("IOBluetoothDevice"),
	                     "registerForConnectNotifications:selector:", id,
	                     o, SEL, SRN("connected:device:")));
	for (paired = MC("IOBluetoothDevice", "pairedDevices"), i = 0,
	    n = mak4_count(paired);
	     i < n; i++)
		watch_dev(o, mak4_at(paired, i));
	for (i = 0; i < 2; i++)
		AS(&r->bobs[i], mak4_addobs(nc, bn[i], 0, mq, ^(id note) {
		  (void)note, IF(radios == o && r->active, report_bt(o));
		}));
	report_bt(o), objc_autoreleasePoolPop(pool);
}
void
tray_applets_unwatch(void)
{
	id old = radios;
	size_t i;
	if (bat_on && !(bat_on = 0))
		for (i = 0; i < 3; i++)
			notify_cancel(bat_tok[i]);
	tray_keyboard_stop(), tray_playing_stop(), tray_sound_stop();
	radios = 0, IF(old, (r_stop_obj(old), CFRelease(old)));
	applets[3].icon[0] = applets[3].label[0] = 0, notify = 0;
}
FN(TrayCell *, tray_cell_new, (void), return calloc(1, sizeof(TrayCell)))
FN(void, tray_cell_free, (TrayCell * c), IF(c, (REL(c->color), free(c))))
FN(const char *, tray_cell_icon, (const TrayCell *c),
   return *c->icon ? c->icon : c->label)
CGImageRef
tray_cell_draw(TrayCell *c, const char *ap, const char *ic, const char *lb,
               double w, double h, double sc, int hov, CGColorRef col)
{
	Applet *a;
	CGImageRef img, art;
	if (!ic) {
		if (!(a = find_app(ap)))
			return 0;
		ic = a->icon, lb = a->label;
	}
	IF(!lb, lb = "");
	if ((!*ic && !*lb) ||
	    (c->drawn && !strcmp(c->icon, ic) && !strcmp(c->label, lb) &&
	     c->w == w && c->h == h && c->scale == sc && c->hovered == hov &&
	     (c->color == col ||
	      (c->color && col && CGColorEqualToColor(c->color, col)))))
		return 0;
	if (!(img = cell_cache_get(ic, lb, w, h, sc, hov, col))) {
		art = *ic ? tray_art(ic, sc > 1, hov) : 0;
		if (!(img = tray_art_create_cell(w, h, sc, art, lb, col)))
			return 0;
		cell_cache_put(ic, lb, w, h, sc, hov, col, img);
	}
	strlcpy(c->icon, ic, 48), strlcpy(c->label, lb, 32), c->w = w,
							     c->h = h;
	c->scale = sc, c->hovered = hov, c->drawn = 1, REL(c->color);
	return c->color = col ? CGColorRetain(col) : 0, img;
}
