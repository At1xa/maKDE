#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../objc-hook.h"
#include "../objc.h"
#include "fade-sources.h"
#include "window-query.h"

struct fade_data {
	id declared;
	id accepted;
	id windows;
	int dirty;
	int pending;
	Mak4FadeSnapshotFn snapshot_fn;
	void *snapshot_ctx;
};

struct objc_class_stub {
	uintptr_t isa;
	Class (*__ptrauth(ptrauth_key_function_pointer, 1, 0xc671)
	               initializer)(void *, uintptr_t);
};

static Class fade_class;
static ptrdiff_t fade_offset;

static struct fade_data *
state(id self)
{
	return (struct fade_data *)((char *)self + fade_offset);
}

static int
identifier(id v, uint64_t max)
{
	double n;

	if (!mak4_kind(v, "NSNumber"))
		return 0;
	n = mak4_double(v);
	return isfinite(n) && n > 0 && n <= (double)max && floor(n) == n;
}

static void
fade_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSObject") };
	struct fade_data *s = state(self);

	mak4_assign(&s->declared, nil);
	mak4_assign(&s->accepted, nil);
	mak4_assign(&s->windows, nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static BOOL
get_pending(id self, SEL cmd)
{
	(void)cmd;
	return state(self)->pending != 0;
}

static void
set_pending(id self, SEL cmd, BOOL value)
{
	(void)cmd;
	state(self)->pending = value != 0;
}

static id
take_snapshot(id self, SEL cmd, id windows)
{
	struct fade_data *s = state(self);
	CFArrayRef arr;

	(void)cmd;
	arr = s->snapshot_fn ?
	              s->snapshot_fn((CFArrayRef)windows, s->snapshot_ctx) :
	              mak4_window_descriptions((CFArrayRef)windows);
	return arr ? MSG(id, (id)arr, "autorelease") : nil;
}

static BOOL
update_surfaces(id self, SEL cmd, id surfaces)
{
	struct fade_data *s = state(self);
	id declared, conflicts, keys, pid, group, item, raster, win, w, prev;
	id accepted, snap, owners, info, wnum, opid, dkeys, want, owner;
	id windows, dcopy, acopy;
	unsigned long i, n, j, gn;
	int retry = 0, changed;

	(void)cmd;
	declared = MSG(id, CLS("NSMutableDictionary"), "new");
	conflicts = MSG(id, CLS("NSMutableSet"), "new");
	keys = surfaces ? MSG(id, surfaces, "allKeys") : nil;
	n = mak4_count(keys);
	for (i = 0; i < n; i++) {
		pid = mak4_at(keys, i);
		group = MSG1(id, surfaces, "objectForKey:", id, pid);
		if (!identifier(pid, INT_MAX) || !mak4_kind(group, "NSArray"))
			continue;
		gn = mak4_count(group);
		for (j = 0; j < gn; j++) {
			item = mak4_at(group, j);
			if (!mak4_kind(item, "NSDictionary"))
				continue;
			raster = mak4_get(item, "raster");
			if ((raster && !mak4_kind(raster, "NSNumber")) ||
			    mak4_flag(raster) ||
			    !identifier(mak4_get(item, "context"),
			                UINT32_MAX) ||
			    !identifier((win = mak4_get(item, "window")),
			                UINT32_MAX))
				continue;
			w = MSG1(id, CLS("NSNumber"),
			         "numberWithUnsignedInt:", unsigned int,
			         MSG(unsigned int, win, "unsignedIntValue"));
			prev = MSG1(id, declared, "objectForKey:", id, w);
			if (prev && !MSG1(BOOL, prev, "isEqual:", id, pid))
				MSG1(void, conflicts, "addObject:", id, w);
			MSG2(void, declared, "setObject:forKey:", id, pid, id,
			     w);
		}
	}
	MSG1(void, declared, "removeObjectsForKeys:", id,
	     MSG(id, conflicts, "allObjects"));
	CFRelease(conflicts);
	if (!s->dirty && s->declared &&
	    MSG1(BOOL, s->declared, "isEqual:", id, declared)) {
		CFRelease(declared);
		return s->pending != 0;
	}
	accepted = MSG(id, CLS("NSMutableDictionary"), "new");
	if (s->accepted) {
		keys = MSG(id, s->accepted, "allKeys");
		n = mak4_count(keys);
		for (i = 0; i < n; i++) {
			w = mak4_at(keys, i);
			want = MSG1(id, declared, "objectForKey:", id, w);
			prev = MSG1(id, s->accepted, "objectForKey:", id, w);
			if (want && prev &&
			    MSG1(BOOL, prev, "isEqual:", id, want))
				MSG2(void, accepted, "setObject:forKey:", id,
				     want, id, w);
		}
	}
	dkeys = MSG(id, declared, "allKeys");
	snap = mak4_count(declared) ? MSG1(id, self, "snapshot:", id, dkeys) :
	                              MSG(id, CLS("NSArray"), "array");
	if (snap) {
		owners = MSG(id, CLS("NSMutableDictionary"), "new");
		n = mak4_count(snap);
		for (i = 0; i < n; i++) {
			info = mak4_at(snap, i);
			wnum = mak4_get_key(info, kCGWindowNumber);
			opid = mak4_get_key(info, kCGWindowOwnerPID);
			if (wnum && opid)
				MSG2(void, owners, "setObject:forKey:", id,
				     opid, id, wnum);
		}
		MSG(void, accepted, "removeAllObjects");
		n = mak4_count(dkeys);
		for (i = 0; i < n; i++) {
			w = mak4_at(dkeys, i);
			want = MSG1(id, declared, "objectForKey:", id, w);
			owner = MSG1(id, owners, "objectForKey:", id, w);
			if (owner && MSG1(BOOL, owner, "isEqual:", id, want))
				MSG2(void, accepted, "setObject:forKey:", id,
				     want, id, w);
			else if (!owner)
				retry = 1;
		}
		CFRelease(owners);
	}
	dcopy = MSG(id, declared, "copy");
	acopy = MSG(id, accepted, "copy");
	mak4_assign(&s->declared, dcopy);
	mak4_assign(&s->accepted, acopy);
	CFRelease(dcopy);
	CFRelease(acopy);
	CFRelease(declared);
	windows = MSG1(id, MSG(id, accepted, "allKeys"),
	               "sortedArrayUsingSelector:", SEL,
	               sel_registerName("compare:"));
	CFRelease(accepted);
	changed = !(s->windows &&
	            MSG1(BOOL, s->windows, "isEqual:", id, windows));
	mak4_assign(&s->windows, windows);
	s->dirty = snap == nil || retry;
	if (changed)
		s->pending = 1;
	return s->pending != 0;
}

static id
windows_on_space(id self, SEL cmd, uint64_t space)
{
	struct fade_data *s = state(self);
	CFMutableStringRef res = CFStringCreateMutable(NULL, 0);
	unsigned long i, n;
	unsigned int wid;

	(void)cmd;
	if (!res)
		return nil;
	if (space && s->windows) {
		n = mak4_count(s->windows);
		for (i = 0; i < n; i++) {
			wid = MSG(unsigned int, mak4_at(s->windows, i),
			          "unsignedIntValue");
			CFStringAppendFormat(res, NULL, CFSTR("%u %llu\n"),
			                     wid, (unsigned long long)space);
		}
	}
	return MSG(id, (id)res, "autorelease");
}

static Class
init_fade_class(void *stub, uintptr_t arg)
{
	Class type;

	(void)stub;
	(void)arg;
	if (fade_class)
		return fade_class;
	if ((type = objc_lookUpClass("MAK4FadeSources"))) {
		fade_offset = ivar_getOffset(
			class_getInstanceVariable(type, "data"));
		fade_class = type;
		return type;
	}
	type = objc_allocateClassPair(objc_getClass("NSObject"),
	                              "MAK4FadeSources", 0);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct fade_data),
	                     "{Mak4FadeSources=}") ||
	    !mak4_class_method(type, "dealloc", (IMP)fade_dealloc, NULL) ||
	    !mak4_class_method(type, "publicationPending", (IMP)get_pending,
	                       "B@:") ||
	    !mak4_class_method(type, "setPublicationPending:",
	                       (IMP)set_pending, "v@:B") ||
	    !mak4_class_method(type, "snapshot:", (IMP)take_snapshot,
	                       "@@:@") ||
	    !mak4_class_method(type, "updateSurfaces:", (IMP)update_surfaces,
	                       "B@:@") ||
	    !mak4_class_method(type, "windowsOnSpace:", (IMP)windows_on_space,
	                       "@@:Q")) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	fade_offset = ivar_getOffset(class_getInstanceVariable(type, "data"));
	fade_class = type;
	return type;
}

id
mak4_fade_sources_create(void)
{
	Class cls = init_fade_class(NULL, 0);
	id obj;

	if (!cls || !(obj = MSG(id, MSG(id, (id)cls, "alloc"), "init")))
		return nil;
	return MSG(id, obj, "autorelease");
}

void
mak4_fade_sources_set_snapshot(id sources, Mak4FadeSnapshotFn fn, void *ctx)
{
	struct fade_data *s;

	if (!sources)
		return;
	s = state(sources);
	s->snapshot_fn = fn;
	s->snapshot_ctx = ctx;
}

int
mak4_fade_sources_pending(id sources)
{
	return sources ? state(sources)->pending : 0;
}

void
mak4_fade_sources_set_pending(id sources, int pending)
{
	if (sources)
		state(sources)->pending = pending != 0;
}

int
mak4_fade_sources_update(id sources, id surfaces)
{
	return sources ? update_surfaces(sources, NULL, surfaces) : 0;
}

id
mak4_fade_sources_windows(id sources, uint64_t space)
{
	return sources ? windows_on_space(sources, NULL, space) : nil;
}

const struct objc_class_stub mak4_fade_sources_stub __asm(
	"_OBJC_CLASS_$_MAK4FadeSources") = { 1, init_fade_class };
