#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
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
struct transformer { float build; int64_t direction; bool tiny; };

static CFMessagePortRef registry;
static pthread_mutex_t targets_lock = PTHREAD_MUTEX_INITIALIZER;
static struct Mak4MinimizeTarget *targets;
static size_t ntargets;
static Method transition, frame_method, end_method;
static IMP original, frame_original, end_original;
static Ivar rectangle;
static ptrdiff_t bounds_offset, now_offset, from_offset, to_offset;
static ptrdiff_t image_offset;
static ptrdiff_t transformer_offset;
static Class rectangle_class;
static char target_key;
static char direction_key;
static char active_key;
static id live;
static id live_snapshot;
static unsigned pending;
static int (*windowbounds)(uint32_t, uint32_t, CGRect *);
static uint32_t (*connection)(void);
static unsigned long routed, missing_targets;
static uint32_t lastwindow;
static CGRect lasticon;
static FloatRect lastframe;
static unsigned long frames;

static void
snapshot_live(void)
{
	id snapshot = MSG(id, MSG(id, live, "allObjects"), "retain");

	MSG(void, live_snapshot, "release");
	live_snapshot = snapshot;
}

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

static int
route(id tile)
{
	FloatRect frame;
	id property;
	id direction;
	CGRect bounds, icon, overlap;
	double best, area;
	size_t i, selected;
	int found;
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
		missing_targets++;
		objc_setAssociatedObject(tile, &target_key, nil,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		objc_setAssociatedObject(tile, &direction_key, nil,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	} else {
		icon = targets[selected].icon;
		frame = (FloatRect){CGRectGetMinX(icon), CGRectGetMinY(icon),
		    CGRectGetMaxX(icon), CGRectGetMaxY(icon)};
		property = MSG(id, (id)rectangle_class, "new");
		if (!property) {
			objc_setAssociatedObject(tile, &target_key, nil,
			    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
			objc_setAssociatedObject(tile, &direction_key, nil,
			    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
			pthread_mutex_unlock(&targets_lock);
			return 0;
		}
		memcpy((char *)property + now_offset, &frame, sizeof(frame));
		memcpy((char *)property + from_offset, &frame, sizeof(frame));
		memcpy((char *)property + to_offset, &frame, sizeof(frame));
		objc_setAssociatedObject(tile, &target_key, property,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		direction = MSG1(id, CLS("NSNumber"), "numberWithLongLong:",
		    long long, CGRectGetMidY(icon) <
		    CGRectGetMidY(targets[selected].screen) ? 1 : 2);
		objc_setAssociatedObject(tile, &direction_key, direction,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		MSG(void, property, "release");
		lasticon = icon;
		lastwindow = window;
		routed++;
	}
	found = selected != ntargets;
	pthread_mutex_unlock(&targets_lock);
	return found;
}

static void
update_frame(id self, SEL selector)
{
	id target, native;
	int64_t saved_direction, direction;
	void *direction_address;

	dispatch_group_enter(mak4_calls());
	target = objc_getAssociatedObject(self, &target_key);
	if (target) {
		MSG(void, target, "retain");
		native = MSG(id, object_getIvar(self, rectangle), "retain");
		direction = MSG(long long,
		    objc_getAssociatedObject(self, &direction_key), "longLongValue");
		direction_address = (char *)self + transformer_offset +
		    offsetof(struct transformer, direction);
		memcpy(&saved_direction, direction_address, sizeof(saved_direction));
		memcpy(direction_address, &direction, sizeof(direction));
		object_setIvar(self, rectangle, target);
		((void (*)(id, SEL))frame_original)(self, selector);
		object_setIvar(self, rectangle, native);
		memcpy(direction_address, &saved_direction, sizeof(saved_direction));
		MSG(void, native, "release");
		MSG(void, target, "release");
		pthread_mutex_lock(&targets_lock);
		memcpy(&lastframe, (char *)self + image_offset,
		    sizeof(lastframe));
		frames++;
		pthread_mutex_unlock(&targets_lock);
	} else {
		((void (*)(id, SEL))frame_original)(self, selector);
	}
	dispatch_group_leave(mak4_calls());
}

static void
end(id self, SEL selector)
{
	dispatch_group_enter(mak4_calls());
	pthread_mutex_lock(&targets_lock);
	if (objc_getAssociatedObject(self, &active_key)) {
		objc_setAssociatedObject(self, &active_key, nil,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		__atomic_sub_fetch(&pending, 1, __ATOMIC_RELEASE);
		MSG1(void, live, "removeObject:", id, self);
		snapshot_live();
	}
	objc_setAssociatedObject(self, &target_key, nil,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	objc_setAssociatedObject(self, &direction_key, nil,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	pthread_mutex_unlock(&targets_lock);
	((void (*)(id, SEL))end_original)(self, selector);
	dispatch_group_leave(mak4_calls());
}

static void
begin(id self, SEL selector, double duration, bool minimizing, bool animate)
{
	dispatch_group_enter(mak4_calls());
	/* An unannounced panel icon must never use the retired Dock target. */
	animate = route(self) && animate;
	pthread_mutex_lock(&targets_lock);
	if (!objc_getAssociatedObject(self, &active_key)) {
		objc_setAssociatedObject(self, &active_key,
		    MSG(id, CLS("NSNull"), "null"),
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		MSG1(void, live, "addObject:", id, self);
		snapshot_live();
		__atomic_add_fetch(&pending, 1, __ATOMIC_RELEASE);
	}
	pthread_mutex_unlock(&targets_lock);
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
	    "minimize targets=%zu routed=%lu missing=%lu last=%u "
	    "icon=%g,%g %gx%g hook=%d frames=%lu "
	    "rendered=%g,%g,%g,%g pending=%u",
	    ntargets, routed, missing_targets, lastwindow, lasticon.origin.x,
	    lasticon.origin.y, lasticon.size.width, lasticon.size.height,
	    transition && method_getImplementation(transition) == (IMP)begin,
	    frames, lastframe.left, lastframe.top, lastframe.right,
	    lastframe.bottom, mak4_minimize_pending());
	pthread_mutex_unlock(&targets_lock);
	return text;
}

static int
start(const char **error, CFStringRef registry_name, CFStringRef host_name)
{
	Class tile;
	Ivar bounds, now, from, to, image, transformer;
	Method method, frame, finish;
	CFRunLoopSourceRef source;
	CFMessagePortRef host;
	CFDataRef snapshot = NULL;

	if (registry)
		return 0;
	tile = objc_getClass("DOCKWindowTile");
	bounds = class_getInstanceVariable(tile, "_windowRect");
	rectangle = class_getInstanceVariable(objc_getClass("Tile"), "_rect");
	rectangle_class = objc_getClass("DockFloatRectAnimatedProperty");
	now = class_getInstanceVariable(rectangle_class, "_now");
	from = class_getInstanceVariable(rectangle_class, "_from");
	to = class_getInstanceVariable(rectangle_class, "_to");
	image = class_getInstanceVariable(tile, "_imageRect");
	transformer = class_getInstanceVariable(tile, "_transformer");
	method = dock_method(tile, "beginMinMax:minimizing:animate:", "v32@0:8d16B24B28");
	frame = dock_method(tile, "updateTransition", "v16@0:8");
	finish = dock_method(tile, "endMinMax", "v16@0:8");
	connection = dlsym(RTLD_DEFAULT, "CGSMainConnectionID");
	windowbounds = dlsym(RTLD_DEFAULT, "CGSGetScreenRectForWindow");
	if (!bounds || !rectangle || !now || !from || !to || !image ||
	    !transformer ||
	    !method || !frame || !finish || !connection || !windowbounds ||
	    !dock_method(tile, "updateTransing", "v16@0:8") ||
	    strncmp(ivar_getTypeEncoding(bounds), "{CGRect=", 8) ||
	    strcmp(ivar_getTypeEncoding(rectangle),
	    "@\"DockFloatRectAnimatedProperty\"") ||
	    strcmp(ivar_getTypeEncoding(now),
	    "{FloatRect=\"left\"f\"top\"f\"right\"f\"bottom\"f}") ||
	    strcmp(ivar_getTypeEncoding(from), ivar_getTypeEncoding(now)) ||
	    strcmp(ivar_getTypeEncoding(to), ivar_getTypeEncoding(now)) ||
	    strcmp(ivar_getTypeEncoding(image), ivar_getTypeEncoding(now)) ||
	    strcmp(ivar_getTypeEncoding(transformer),
	    "{Transformer=\"tileBuild\"f\"direction\"q\"tinyWindow\"B}") ||
	    !dock_method(tile, "wid", "I16@0:8") ||
	    !dock_method(tile, "owner", "{CPSProcessSerNum=II}16@0:8")) {
		*error = "Dock minimize target contract unavailable";
		return -1;
	}
	bounds_offset = ivar_getOffset(bounds);
	now_offset = ivar_getOffset(now);
	from_offset = ivar_getOffset(from);
	to_offset = ivar_getOffset(to);
	image_offset = ivar_getOffset(image);
	transformer_offset = ivar_getOffset(transformer);

	registry = CFMessagePortCreateLocal(NULL, registry_name,
	    receive, NULL, NULL);
	if (!registry) {
		*error = "Panel minimize target registry already owned";
		return -1;
	}
	live = MSG(id, CLS("NSMutableSet"), "new");
	if (!live) {
		mak4_minimize_stop();
		*error = "Cannot create panel transition registry";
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
	frame_method = frame;
	frame_original = method_getImplementation(frame);
	end_method = finish;
	end_original = method_getImplementation(finish);
	method_setImplementation(frame_method, (IMP)update_frame);
	method_setImplementation(end_method, (IMP)end);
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

unsigned
mak4_minimize_pending(void)
{
	return __atomic_load_n(&pending, __ATOMIC_ACQUIRE);
}

unsigned
mak4_minimize_service(void)
{
	id snapshot, tile;
	unsigned long i, count;

	dispatch_group_enter(mak4_calls());
	pthread_mutex_lock(&targets_lock);
	snapshot = MSG(id, live_snapshot, "retain");
	pthread_mutex_unlock(&targets_lock);
	count = MSG(unsigned long, snapshot, "count");
	for (i = 0; i < count; i++) {
		tile = MSG1(id, snapshot, "objectAtIndex:", unsigned long, i);
		MSG(void, tile, "updateTransing");
		MSG(void, tile, "updateTransition");
	}
	MSG(void, snapshot, "release");
	dispatch_group_leave(mak4_calls());
	return (unsigned)count;
}

int
mak4_minimize_stop(void)
{
	id tiles, tile;
	unsigned long i, count;

	if (!registry)
		return 0;
	if (transition) {
		method_setImplementation(transition, original);
		method_setImplementation(frame_method, frame_original);
		method_setImplementation(end_method, end_original);
		transition = NULL;
	}
	CFMessagePortInvalidate(registry);
	CFRelease(registry);
	registry = NULL;
	pthread_mutex_lock(&targets_lock);
	tiles = MSG(id, live, "allObjects");
	count = MSG(unsigned long, tiles, "count");
	for (i = 0; i < count; i++) {
		tile = MSG1(id, tiles, "objectAtIndex:", unsigned long, i);
		objc_setAssociatedObject(tile, &active_key, nil,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		objc_setAssociatedObject(tile, &target_key, nil,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		objc_setAssociatedObject(tile, &direction_key, nil,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	}
	MSG(void, live, "release");
	live = nil;
	MSG(void, live_snapshot, "release");
	live_snapshot = nil;
	__atomic_store_n(&pending, 0, __ATOMIC_RELEASE);
	free(targets);
	targets = NULL;
	ntargets = 0;
	pthread_mutex_unlock(&targets_lock);
	return 0;
}
