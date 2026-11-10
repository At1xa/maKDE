#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef MAK4_MINIMIZE_PROBE
#include <unistd.h>
#endif

#include "../inject/calls.h"
#include "../objc.h"
#include "lifecycle.h"
#include "minimize-target.h"

typedef struct { uint32_t high, low; } Psn;
typedef struct { float left, top, right, bottom; } FloatRect;

static CFMessagePortRef registry;
static pthread_mutex_t targets_lock = PTHREAD_MUTEX_INITIALIZER;
static struct Mak4MinimizeTarget *targets;
static size_t ntargets;
static Method transition;
static IMP original;
static ptrdiff_t bounds_offset, icon_offset;
static int (*windowbounds)(uint32_t, uint32_t, CGRect *);
static uint32_t (*connection)(void);
static unsigned long routed, fallbacks;
static uint32_t lastwindow;
static CGRect lasticon;

static int
validrect(CGRect rect)
{
	return isfinite(rect.origin.x) && isfinite(rect.origin.y) &&
	    isfinite(CGRectGetMaxX(rect)) && isfinite(CGRectGetMaxY(rect)) &&
	    rect.size.width > 0 && rect.size.height > 0;
}

static CFDataRef
receive(CFMessagePortRef port, SInt32 message, CFDataRef data, void *context)
{
	struct Mak4MinimizeTarget *copy;
	CFIndex size;
	size_t i, count;

	(void)port;
	(void)message;
	(void)context;
	if (!data || (size = CFDataGetLength(data)) < 0 ||
	    size % sizeof(*copy) || (size_t)size > 1024 * sizeof(*copy))
		return NULL;
	count = (size_t)size / sizeof(*copy);
	copy = size ? malloc((size_t)size) : NULL;
	if (size && !copy)
		return NULL;
	if (size)
		memcpy(copy, CFDataGetBytePtr(data), (size_t)size);
	for (i = 0; i < count; i++) {
		if (!validrect(copy[i].icon) || !validrect(copy[i].screen)) {
			free(copy);
			return NULL;
		}
	}
	pthread_mutex_lock(&targets_lock);
	free(targets);
	targets = copy;
	ntargets = count;
	pthread_mutex_unlock(&targets_lock);
	return NULL;
}

static void
route(id tile)
{
	FloatRect frame;
	CGRect bounds, icon, overlap;
	double best, area;
	size_t i, selected;
	uint32_t window;
	Psn psn;

	window = MSG(uint32_t, tile, "wid");
	psn = MSG(Psn, tile, "owner");
	if (windowbounds(connection(), window, &bounds))
		memcpy(&bounds, (char *)tile + bounds_offset, sizeof(bounds));

	pthread_mutex_lock(&targets_lock);
	best = -1;
	selected = ntargets;
	for (i = 0; i < ntargets; i++) {
		if (memcmp(targets[i].psn, &psn, sizeof(psn)))
			continue;
		overlap = CGRectIntersection(bounds, targets[i].screen);
		area = CGRectIsNull(overlap) ? 0 : overlap.size.width * overlap.size.height;
		if (area > best) {
			best = area;
			selected = i;
		}
	}
	if (selected == ntargets) {
		fallbacks++;
	} else {
		icon = targets[selected].icon;
		frame = (FloatRect){CGRectGetMinX(icon), CGRectGetMinY(icon),
		    CGRectGetMaxX(icon), CGRectGetMaxY(icon)};
		memcpy((char *)tile + icon_offset, &frame, sizeof(frame));
		lasticon = icon;
		lastwindow = window;
		routed++;
	}
	pthread_mutex_unlock(&targets_lock);
}

static void
begin(id self, SEL selector, double duration, bool minimizing, bool animate)
{
	dispatch_group_enter(mak4_calls());
	route(self);
	((void (*)(id, SEL, double, bool, bool))original)(self, selector,
	    duration, minimizing, animate);
	dispatch_group_leave(mak4_calls());
}

const char *
mak4_minimize_status(void)
{
	static char text[256];

	pthread_mutex_lock(&targets_lock);
	snprintf(text, sizeof(text),
	    "minimize targets=%zu routed=%lu fallback=%lu last=%u icon=%g,%g %gx%g",
	    ntargets, routed, fallbacks, lastwindow, lasticon.origin.x,
	    lasticon.origin.y, lasticon.size.width, lasticon.size.height);
	pthread_mutex_unlock(&targets_lock);
	return text;
}

static int
start(const char **error, CFStringRef registry_name, CFStringRef host_name)
{
	Class tile;
	Ivar bounds, icon;
	Method method;
	CFRunLoopSourceRef source;
	CFMessagePortRef host;
	CFDataRef snapshot = NULL;

	if (registry)
		return 0;
	tile = objc_getClass("DOCKWindowTile");
	bounds = class_getInstanceVariable(objc_getClass("Tile"), "_globalBounds");
	icon = class_getInstanceVariable(tile, "_iconRect");
	method = dock_method(tile, "beginMinMax:minimizing:animate:", "v32@0:8d16B24B28");
	connection = dlsym(RTLD_DEFAULT, "CGSMainConnectionID");
	windowbounds = dlsym(RTLD_DEFAULT, "CGSGetScreenRectForWindow");
	if (!bounds || !icon || !method || !connection || !windowbounds ||
	    strncmp(ivar_getTypeEncoding(bounds), "{CGRect=", 8) ||
	    strcmp(ivar_getTypeEncoding(icon), "{FloatRect=\"left\"f\"top\"f\"right\"f\"bottom\"f}") ||
	    !dock_method(tile, "wid", "I16@0:8") ||
	    !dock_method(tile, "owner", "{CPSProcessSerNum=II}16@0:8")) {
		*error = "Dock minimize target contract unavailable";
		return -1;
	}
	bounds_offset = ivar_getOffset(bounds);
	icon_offset = ivar_getOffset(icon);

	registry = CFMessagePortCreateLocal(NULL, registry_name,
	    receive, NULL, NULL);
	if (!registry) {
		*error = "Panel minimize target registry already owned";
		return -1;
	}
	source = CFMessagePortCreateRunLoopSource(NULL, registry, 0);
	if (!source) {
		mak4_minimize_stop();
		*error = "Cannot create minimize target source";
		return -1;
	}
	CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
	CFRelease(source);
	host = host_name ? CFMessagePortCreateRemote(NULL, host_name) : NULL;
	if (host) {
		if (CFMessagePortSendRequest(host, 8, NULL, .01, .05,
		    kCFRunLoopDefaultMode, &snapshot) == kCFMessagePortSuccess &&
		    snapshot)
			receive(NULL, 0, snapshot, NULL);
		if (snapshot)
			CFRelease(snapshot);
		CFRelease(host);
	}
	transition = method;
	original = method_getImplementation(transition);
	method_setImplementation(transition, (IMP)begin);
	return 0;
}

int
mak4_minimize_start(const char **error)
{
	return start(error, CFSTR("org.mak4.panel.minimize"),
	    CFSTR("org.mak4.panel.host"));
}

#ifdef MAK4_MINIMIZE_PROBE
int
mak4_minimize_probe_start(const char **error)
{
	CFStringRef name;
	int result;

	name = CFStringCreateWithFormat(NULL, NULL,
	    CFSTR("org.mak4.test.minimize.%ld"), (long)getpid());
	if (!name) {
		*error = "Cannot create minimize test port name";
		return -1;
	}
	result = start(error, name, NULL);
	CFRelease(name);
	return result;
}

void
mak4_minimize_probe_snapshot(CFDataRef data)
{
	receive(NULL, 0, data, NULL);
}
#endif

int
mak4_minimize_active(void)
{
	return registry != NULL;
}

int
mak4_minimize_stop(void)
{
	if (!registry)
		return 0;
	if (transition) {
		method_setImplementation(transition, original);
		transition = NULL;
	}
	CFMessagePortInvalidate(registry);
	CFRelease(registry);
	registry = NULL;
	pthread_mutex_lock(&targets_lock);
	free(targets);
	targets = NULL;
	ntargets = 0;
	pthread_mutex_unlock(&targets_lock);
	return 0;
}
