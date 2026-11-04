#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <string.h>

#include "layer-roots.h"

static id
get(id object, const char *selector)
{
	return ((id (*)(id, SEL))objc_msgSend)(object,
	    sel_registerName(selector));
}

int
mak4_layer_named(id layer, const char *name)
{
	CFStringRef value;
	char buffer[128];

	value = (CFStringRef)get(layer, "name");
	return value && CFStringGetCString(value, buffer, sizeof(buffer),
	    kCFStringEncodingUTF8) && !strcmp(buffer, name);
}

id
mak4_layer_child(id layer, const char *name)
{
	CFArrayRef children;
	CFIndex i, count;
	id child;

	children = (CFArrayRef)get(layer, "sublayers");
	count = children ? CFArrayGetCount(children) : 0;
	for (i = 0; i < count; i++) {
		child = (id)CFArrayGetValueAtIndex(children, i);
		if (mak4_layer_named(child, name))
			return child;
	}
	return nil;
}

static void
collect(id layer, id top, CFMutableArrayRef roots, CFMutableArrayRef owners,
    int depth)
{
	CFArrayRef children;
	CFIndex i, count;

	if (mak4_layer_named(layer, "SLMenuBarOnScreenRootLayer")) {
		CFArrayAppendValue(roots, layer);
		CFArrayAppendValue(owners, top);
		return;
	}
	if (depth > 40)
		return;
	children = (CFArrayRef)get(layer, "sublayers");
	count = children ? CFArrayGetCount(children) : 0;
	for (i = 0; i < count; i++)
		collect((id)CFArrayGetValueAtIndex(children, i), top, roots,
		    owners, depth + 1);
}

static int
valid(const struct mak4_layer_roots *cache, CFArrayRef contexts)
{
	CFIndex i, count;
	id context, layer, top;
	int depth;

	if (cache->dirty || !cache->contexts || !contexts)
		return 0;
	count = CFArrayGetCount(contexts);
	if (count != CFArrayGetCount(cache->contexts))
		return 0;
	for (i = 0; i < count; i++) {
		context = (id)CFArrayGetValueAtIndex(contexts, i);
		if (context != (id)CFArrayGetValueAtIndex(cache->contexts, i))
			return 0;
		top = get(context, "layer");
		if ((top ? (const void *)top : kCFNull) !=
		    CFArrayGetValueAtIndex(cache->tops, i))
			return 0;
	}
	count = CFArrayGetCount(cache->roots);
	for (i = 0; i < count; i++) {
		layer = (id)CFArrayGetValueAtIndex(cache->roots, i);
		if (!mak4_layer_named(layer, "SLMenuBarOnScreenRootLayer"))
			return 0;
		top = (id)CFArrayGetValueAtIndex(cache->owners, i);
		for (depth = 0; layer && layer != top && depth <= 41; depth++)
			layer = get(layer, "superlayer");
		if (layer != top)
			return 0;
	}
	return 1;
}

void
mak4_layer_roots_clear(struct mak4_layer_roots *cache)
{
	if (cache->contexts)
		CFRelease(cache->contexts);
	if (cache->tops)
		CFRelease(cache->tops);
	if (cache->roots)
		CFRelease(cache->roots);
	if (cache->owners)
		CFRelease(cache->owners);
	memset(cache, 0, sizeof(*cache));
}

CFArrayRef
mak4_layer_roots_get(struct mak4_layer_roots *cache)
{
	CFArrayRef contexts, snapshot;
	CFMutableArrayRef tops, roots, owners;
	CFIndex i, count;
	id top;
	unsigned long scans;

	contexts = (CFArrayRef)get((id)objc_getClass("CAContext"),
	    "allContexts");
	if (valid(cache, contexts))
		return cache->roots;
	count = contexts ? CFArrayGetCount(contexts) : 0;
	snapshot = contexts ? CFArrayCreateCopy(NULL, contexts) :
	    CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
	tops = CFArrayCreateMutable(NULL, count, &kCFTypeArrayCallBacks);
	roots = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	owners = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	if (!snapshot || !tops || !roots || !owners) {
		if (snapshot)
			CFRelease(snapshot);
		if (tops)
			CFRelease(tops);
		if (roots)
			CFRelease(roots);
		if (owners)
			CFRelease(owners);
		return NULL;
	}
	for (i = 0; i < count; i++) {
		top = get((id)CFArrayGetValueAtIndex(snapshot, i), "layer");
		CFArrayAppendValue(tops, top ? (const void *)top : kCFNull);
		if (top)
			collect(top, top, roots, owners, 0);
	}
	scans = cache->scans;
	mak4_layer_roots_clear(cache);
	cache->contexts = snapshot;
	cache->tops = tops;
	cache->roots = roots;
	cache->owners = owners;
	cache->scans = scans + 1;
	return roots;
}
