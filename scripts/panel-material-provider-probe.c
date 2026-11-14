#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/objc.h"

struct parameters {
	long long material, blending;
	double radius;
	unsigned char flags[8];
};

static unsigned updates, native_materials;
static char backdrop_key;

static void
layers(id layer, unsigned depth)
{
	id children, filters;
	unsigned long i, count;

	if (!layer || depth > 12)
		return;
	filters = MSG(id, layer, "filters");
	printf("%*s%s name=%s filters=%s\n", depth * 2, "",
	    object_getClassName(layer),
	    MSG(const char *, MSG(id, MSG(id, layer, "name"), "description"),
	    "UTF8String"),
	    MSG(const char *, MSG(id, filters, "description"), "UTF8String"));
	if (MSG1(BOOL, layer, "respondsToSelector:", SEL,
	    sel_registerName("groupName")))
		printf("group=%s scale=%f margin=%f\n",
		    MSG(const char *, MSG(id, layer, "groupName"), "UTF8String"),
		    MSG(double, layer, "scale"),
		    MSG(double, layer, "marginWidth"));
	children = MSG(id, layer, "sublayers");
	count = MSG(unsigned long, children, "count");
	for (i = 0; i < count; i++)
		layers(MSG1(id, children, "objectAtIndex:", unsigned long, i),
		    depth + 1);
}

static void
update(id self, SEL cmd, id layer, struct parameters parameters)
{
	id backdrop, filter, radius, yes, filters, group;

	(void)cmd;
	(void)parameters;
	updates++;
	if (!layer)
		return;
	backdrop = objc_getAssociatedObject(self, &backdrop_key);
	if (!backdrop) {
		backdrop = MSG(id, CLS("CABackdropLayer"), "layer");
		MSG1(void, backdrop, "setName:", id, STR("mak4-own-backdrop"));
		group = MSG(id, CLS("NSVisualEffectView"),
		    "_behindWindowBackdropGroupName");
		MSG1(void, backdrop, "setGroupName:", id, group);
		MSG1(void, backdrop, "setScale:", double, 1);
		MSG1(void, backdrop, "setMarginWidth:", double, 0);
		filter = MSG1(id, CLS("CAFilter"), "filterWithType:", id,
		    STR("gaussianBlur"));
		radius = MSG1(id, CLS("NSNumber"), "numberWithDouble:", double, 20);
		yes = MSG1(id, CLS("NSNumber"), "numberWithBool:", BOOL, YES);
		MSG2(void, filter, "setValue:forKey:", id, radius, id,
		    STR("inputRadius"));
		MSG2(void, filter, "setValue:forKey:", id, yes, id,
		    STR("inputNormalizeEdges"));
		filters = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, filter);
		MSG1(void, backdrop, "setFilters:", id, filters);
		objc_setAssociatedObject(self, &backdrop_key, backdrop,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	}
	MSG1(void, backdrop, "setFrame:", CGRect, MSG(CGRect, layer, "bounds"));
	if (MSG(id, backdrop, "superlayer") != layer)
		MSG1(void, layer, "addSublayer:", id, backdrop);
}

static id
material(id self, SEL cmd, struct parameters parameters, id appearance)
{
	(void)self;
	(void)cmd;
	(void)parameters;
	(void)appearance;
	native_materials++;
	return nil;
}

#define CHECK(e) do { if (!(e)) { \
	fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #e); \
	return 1; \
} } while (0)

int
main(void)
{
	void *pool;
	Class own, base;
	Method method;
	Ivar field;
	id view, provider, baseline;
	unsigned i;

	pool = objc_autoreleasePoolPush();
	MSG(id, CLS("NSApplication"), "sharedApplication");
	baseline = MSG(id, CLS("NSVisualEffectView"), "new");
	MSG1(void, baseline, "setWantsLayer:", BOOL, YES);
	MSG1(void, baseline, "setState:", long, 1);
	MSG1(void, baseline, "setBlendingMode:", long, 0);
	MSG(void, baseline, "updateLayer");
	layers(MSG(id, baseline, "layer"), 0);
	MSG(void, baseline, "release");
	base = objc_getClass("NSVisualEffectViewCoreUIImpl");
	field = class_getInstanceVariable(objc_getClass("NSVisualEffectView"),
	    "_impl");
	{
		Ivar *ivars;
		unsigned count, n;

		ivars = class_copyIvarList(objc_getClass("NSVisualEffectView"), &count);
		for (n = 0; n < count; n++)
			printf("ivar %s %s offset=%td\n", ivar_getName(ivars[n]),
			    ivar_getTypeEncoding(ivars[n]), ivar_getOffset(ivars[n]));
		free(ivars);
	}
	CHECK(base && field && ivar_getTypeEncoding(field)[0] == '@');
	view = MSG(id, CLS("NSVisualEffectView"), "new");
	CHECK(view && !object_getIvar(view, field));
	own = objc_allocateClassPair(base, "MAK4OwnMaterialProviderProbe", 0);
	CHECK(own);
	method = class_getInstanceMethod(base,
	    sel_registerName("updateLayer:withParameters:"));
	CHECK(method && class_addMethod(own, method_getName(method), (IMP)update,
	    method_getTypeEncoding(method)));
	method = class_getInstanceMethod(base,
	    sel_registerName("makeMaterialLayerWithParameters:appearance:"));
	CHECK(method && class_addMethod(own, method_getName(method), (IMP)material,
	    method_getTypeEncoding(method)));
	objc_registerClassPair(own);
	provider = MSG(id, (id)own, "new");
	CHECK(provider);
	MSG1(void, provider, "setVisualEffectView:", id, view);
	object_setIvar(view, field, provider);
	MSG1(void, view, "setWantsLayer:", BOOL, YES);
	for (i = 0; i < 4; i++) {
		MSG1(void, view, "setBlendingMode:", long, i % 2);
		MSG1(void, view, "setState:", long, 1);
		MSG(void, view, "_resetImplIfNeeded");
		CHECK(object_getIvar(view, field) == provider);
		MSG(void, view, "updateLayer");
	}
	CHECK(updates == 4 && !native_materials);
	layers(MSG(id, view, "layer"), 0);
	printf("PASS: own provider survives reset; updates=%u nativeMaterial=%u\n",
	    updates, native_materials);
	/* The view owns the manually stored +1 provider. */
	MSG(void, view, "release");
	objc_autoreleasePoolPop(pool);
	return 0;
}
