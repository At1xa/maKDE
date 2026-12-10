#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../objc-hook.h"
#include "../objc.h"
#include "retired-keys.h"
#include "source-layout-state.h"
#include "source-layout.h"

extern id NSStringFromRect(CGRect rect);
extern id NSStringFromSize(CGSize size);

struct snap_box {
	struct mak4_layout_snapshot *state;
};

struct layouts_data {
	CFMutableDictionaryRef sent;
	uint64_t generation;
};

struct objc_class_stub {
	uintptr_t isa;
	Class (*__ptrauth(ptrauth_key_function_pointer, 1, 0xc671)
	               initializer)(void *, uintptr_t);
};

static Class snap_class;
static ptrdiff_t snap_offset;
static Class layouts_class;
static ptrdiff_t layouts_offset;

static struct snap_box *
snap_state(id self)
{
	return (struct snap_box *)((char *)self + snap_offset);
}

static struct layouts_data *
layouts_state(id self)
{
	return (struct layouts_data *)((char *)self + layouts_offset);
}

static void
snap_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSObject") };

	mak4_layout_snapshot_free(snap_state(self)->state);
	snap_state(self)->state = NULL;
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static Class
ensure_snap_class(void)
{
	Class type;

	if (snap_class)
		return snap_class;
	type = mak4_class_allocate(objc_getClass("NSObject"),
	                           "MAK4SourceSnapshot_", &snap_class);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct snap_box),
	                     "{Mak4SourceSnapshot=}") ||
	    !mak4_class_method(type, "dealloc", (IMP)snap_dealloc, NULL)) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	snap_offset = ivar_getOffset(class_getInstanceVariable(type, "data"));
	snap_class = type;
	return type;
}

static id
snap_create(struct mak4_layout_snapshot *st)
{
	Class cls = ensure_snap_class();
	id obj;

	if (!cls || !(obj = MSG(id, MSG(id, (id)cls, "alloc"), "init")))
		return nil;
	snap_state(obj)->state = st;
	return obj;
}

static id
layouts_init(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSObject") };
	struct layouts_data *s;

	self = ((id (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super,
	                                                             cmd);
	if (!self)
		return nil;
	s = layouts_state(self);
	s->sent = CFDictionaryCreateMutable(NULL, 0,
	                                    &kCFTypeDictionaryKeyCallBacks,
	                                    &kCFTypeDictionaryValueCallBacks);
	s->generation = 0;
	return self;
}

static void
layouts_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSObject") };
	struct layouts_data *s = layouts_state(self);

	if (s->sent) {
		CFRelease(s->sent);
		s->sent = NULL;
	}
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static void
forget_port(id self, SEL cmd, id port)
{
	struct layouts_data *s = layouts_state(self);

	(void)cmd;
	if (!port)
		return;
	CFDictionaryRemoveValue(s->sent, port);
	s->generation++;
}

static void
clear_layouts(id self, SEL cmd)
{
	struct layouts_data *s = layouts_state(self);

	(void)cmd;
	CFDictionaryRemoveAllValues(s->sent);
	s->generation++;
}

static void
publish_layouts(id self, SEL cmd, id layouts, BOOL (^sender)(id, id))
{
	struct layouts_data *s = layouts_state(self);
	CFArrayRef retired;
	CFIndex ri, rcount;
	uint64_t gen;
	id keys, port, frames, snap, new_snap, wire, f, enc, fv, cv;
	struct mak4_layout_snapshot *st;
	unsigned long i, n, j, fn;

	(void)cmd;
	retired = mak4_retired_dictionary_keys(s->sent,
	                                       (CFDictionaryRef)layouts);
	if (retired) {
		rcount = CFArrayGetCount(retired);
		for (ri = 0; ri < rcount; ri++) {
			port = (id)CFArrayGetValueAtIndex(retired, ri);
			if (!layouts ||
			    !MSG1(id, layouts, "objectForKey:", id, port))
				forget_port(self, NULL, port);
		}
		CFRelease(retired);
	}
	gen = ++s->generation;
	keys = layouts ? MSG(id, layouts, "allKeys") : nil;
	n = mak4_count(keys);
	for (i = 0; i < n; i++) {
		if (gen != s->generation)
			return;
		port = mak4_at(keys, i);
		frames = MSG1(id, layouts, "objectForKey:", id, port);
		snap = (id)CFDictionaryGetValue(s->sent, port);
		if (mak4_layout_snapshot_matches(
			    snap ? snap_state(snap)->state : NULL,
			    (CFArrayRef)frames))
			continue;
		if (!(st = mak4_layout_snapshot_create((CFArrayRef)frames)))
			continue;
		if (!(new_snap = snap_create(st))) {
			mak4_layout_snapshot_free(st);
			continue;
		}
		wire = MSG(id, CLS("NSMutableArray"), "new");
		fn = mak4_count(frames);
		for (j = 0; j < fn; j++) {
			f = mak4_at(frames, j);
			enc = MSG(id, f, "mutableCopy");
			fv = mak4_get(f, "frame");
			if (mak4_kind(fv, "NSValue") &&
			    !mak4_kind(fv, "NSNumber"))
				mak4_put(enc, "frame",
				         NSStringFromRect(MSG(CGRect, fv,
				                              "rectValue")));
			cv = mak4_get(f, "cell");
			if (mak4_kind(cv, "NSValue") &&
			    !mak4_kind(cv, "NSNumber"))
				mak4_put(enc, "cell",
				         NSStringFromSize(MSG(CGSize, cv,
				                              "sizeValue")));
			MSG1(void, wire, "addObject:", id, enc);
			CFRelease(enc);
		}
		if (sender && sender(port, wire) && gen == s->generation)
			CFDictionarySetValue(s->sent, port, new_snap);
		CFRelease(wire);
		CFRelease(new_snap);
	}
}

static Class
init_layouts_class(void *stub, uintptr_t arg)
{
	Class type;

	(void)stub;
	(void)arg;
	if (layouts_class)
		return layouts_class;
	if ((type = objc_lookUpClass("MAK4SourceLayouts"))) {
		layouts_offset = ivar_getOffset(
			class_getInstanceVariable(type, "data"));
		layouts_class = type;
		return type;
	}
	type = objc_allocateClassPair(objc_getClass("NSObject"),
	                              "MAK4SourceLayouts", 0);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct layouts_data),
	                     "{Mak4SourceLayouts=}") ||
	    !mak4_class_method(type, "init", (IMP)layouts_init, NULL) ||
	    !mak4_class_method(type, "dealloc", (IMP)layouts_dealloc, NULL) ||
	    !mak4_class_method(type, "forgetPort:", (IMP)forget_port,
	                       "v@:@") ||
	    !mak4_class_method(type, "clear", (IMP)clear_layouts, "v@:") ||
	    !mak4_class_method(type, "publish:sender:", (IMP)publish_layouts,
	                       "v@:@@?")) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	layouts_offset =
		ivar_getOffset(class_getInstanceVariable(type, "data"));
	layouts_class = type;
	return type;
}

const struct objc_class_stub mak4_source_layouts_stub __asm(
	"_OBJC_CLASS_$_MAK4SourceLayouts") = { 1, init_layouts_class };
