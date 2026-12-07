#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../objc.h"
#include "image-uuid.h"
#include "panel-blur.h"
#include "panel-material.h"

struct parameters {
	long long material, blending;
	double radius;
	unsigned char flags[8];
};
struct material {
	id backdrop, fill;
	int strength;
	struct mak4_contrast contrast;
};

static Class provider_class;
static Ivar implementation, storage;
static char backdrop_key, fill_key;

static struct material *
state(id p)
{
	return p ? (struct material *)((char *)p + ivar_getOffset(storage)) :
	           NULL;
}

static id
provider(id view)
{
	id own;
	if (!view || !implementation || !provider_class ||
	    !MSG1(BOOL, view, "isKindOfClass:", Class,
	          objc_getClass("NSVisualEffectView")))
		return nil;
	own = object_getIvar(view, implementation);
	return own && object_getClass(own) == provider_class ? own : nil;
}

static int
contrast_equal(struct mak4_contrast a, struct mak4_contrast b)
{
	if (mak4_panel_contrast_is_identity(a) &&
	    mak4_panel_contrast_is_identity(b))
		return 1;
	return a.enabled == b.enabled && a.contrast == b.contrast &&
	       a.intensity == b.intensity && a.saturation == b.saturation;
}

static id
filters(double sigma, struct mak4_contrast contrast)
{
	id result = MSG(id, CLS("NSMutableArray"), "new"), filter;

	if (sigma > 0.0) {
		if (!(filter = MSG1(id, CLS("CAFilter"), "filterWithType:", id,
		                    STR("gaussianBlur"))))
			goto failed;
		MSG1(void, filter, "setName:", id, STR("mak4.panel.kawase"));
		MSG2(void, filter, "setValue:forKey:", id,
		     MSG1(id, CLS("NSNumber"), "numberWithDouble:", double,
		          sigma),
		     id, STR("inputRadius"));
		MSG2(void, filter, "setValue:forKey:", id,
		     MSG1(id, CLS("NSNumber"), "numberWithBool:", BOOL, YES),
		     id, STR("inputNormalizeEdges"));
		MSG1(void, result, "addObject:", id, filter);
	}
	if (!mak4_panel_contrast_is_identity(contrast)) {
		struct mak4_color_matrix color = mak4_panel_contrast_matrix(
			contrast.contrast, contrast.intensity,
			contrast.saturation);

		if (!(filter = MSG1(id, CLS("CAFilter"), "filterWithType:", id,
		                    STR("colorMatrix"))))
			goto failed;
		MSG2(void, filter, "setValue:forKey:", id,
		     MSG1(id, CLS("NSValue"), "valueWithCAColorMatrix:",
		          struct mak4_color_matrix, color),
		     id, STR("inputColorMatrix"));
		MSG1(void, result, "addObject:", id, filter);
	}
	return result;
failed:
	MSG(void, result, "release");
	return nil;
}

static void
place_frame(id sublayer, id layer, CGRect frame)
{
	if (!sublayer)
		return;
	MSG1(void, sublayer, "setFrame:", CGRect, frame);
	if (MSG(id, sublayer, "superlayer") != layer)
		MSG1(void, layer, "addSublayer:", id, sublayer);
}

static void
update(id self, SEL cmd, id layer, struct parameters parameters)
{
	struct material *m = state(self);
	CGRect bounds;
	id mask;
	(void)cmd;
	(void)parameters;
	if (!layer || !m || !m->backdrop)
		return;
	bounds = MSG(CGRect, layer, "bounds");
	place_frame(m->backdrop, layer, bounds);
	if ((mask = MSG(id, m->backdrop, "mask")))
		MSG1(void, mask, "setFrame:", CGRect, bounds);
	place_frame(m->fill, layer, bounds);
}

static void
changed(id self, SEL cmd, BOOL discard)
{
	id layer = MSG(id, MSG(id, self, "visualEffectView"), "layer");
	struct parameters p = { 0 };
	(void)cmd;
	(void)discard;
	if (layer)
		update(self, NULL, layer, p);
}

static int
admit(void)
{
	static const uint8_t appkit[16] = { 0x84, 0xd3, 0x42, 0x9a, 0x07, 0x5d,
	                                    0x36, 0x6d, 0x95, 0xd1, 0x36, 0xb2,
	                                    0xd4, 0x4e, 0x8b, 0x5d };
	static const uint8_t quartzcore[16] = { 0x65, 0x64, 0xb2, 0x06,
	                                        0x08, 0x13, 0x35, 0xd3,
	                                        0xbd, 0xb4, 0x91, 0xa2,
	                                        0x7b, 0x73, 0x41, 0x90 };
	Class view = objc_getClass("NSVisualEffectView"),
	      base = objc_getClass("NSVisualEffectViewCoreUIImpl");
	Class bd = objc_getClass("CABackdropLayer");
	Method method, reset, change, aware, ns;
	char name[96];

	if (provider_class && storage)
		return 1;
	implementation = class_getInstanceVariable(view, "_impl");
	method = class_getInstanceMethod(
		base, sel_registerName("updateLayer:withParameters:"));
	reset = class_getInstanceMethod(
		view, sel_registerName("_resetImplIfNeeded"));
	change = class_getInstanceMethod(
		base,
		sel_registerName("reactToMaterialChangeDiscardingLayers:"));
	aware = class_getInstanceMethod(
		bd, sel_registerName("setWindowServerAware:"));
	ns = class_getInstanceMethod(bd,
	                             sel_registerName("setGroupNamespace:"));
	if (!implementation || !method || !reset || !change || !aware || !ns ||
	    strcmp(ivar_getTypeEncoding(implementation),
	           "@\"NSObject<NSVisualEffectViewImpl>\"") ||
	    strcmp(method_getTypeEncoding(method),
	           "v56@0:8@16{?=qqdb1b1b1b1b1b1b1b1}24") ||
	    strcmp(method_getTypeEncoding(reset), "v16@0:8") ||
	    strcmp(method_getTypeEncoding(change), "v20@0:8B16") ||
	    strcmp(method_getTypeEncoding(aware), "v20@0:8B16") ||
	    strcmp(method_getTypeEncoding(ns), "v24@0:8@16") ||
	    !mak4_symbol_uuid((const void *)method_getImplementation(aware),
	                      quartzcore) ||
	    !mak4_symbol_uuid((const void *)method_getImplementation(ns),
	                      quartzcore) ||
	    !mak4_symbol_uuid((const void *)method_getImplementation(reset),
	                      appkit))
		return 0;
	snprintf(name, sizeof(name), "MAK4PanelMaterial2_%lx",
	         (unsigned long)(uintptr_t)admit);
	if (!(provider_class = objc_lookUpClass(name))) {
		if (!(provider_class = objc_allocateClassPair(base, name, 0)))
			return 0;
		if (!class_addIvar(provider_class, "_mak4Material",
		                   sizeof(struct material), 3,
		                   "{mak4Material=@@i{mak4_contrast=iddd}}")) {
			objc_disposeClassPair(provider_class);
			provider_class = Nil;
			return 0;
		}
		objc_registerClassPair(provider_class);
	}
	if (!(storage = class_getInstanceVariable(provider_class,
	                                          "_mak4Material"))) {
		provider_class = Nil;
		return 0;
	}
	class_replaceMethod(provider_class, method_getName(method),
	                    (IMP)update, method_getTypeEncoding(method));
	class_replaceMethod(provider_class, method_getName(change),
	                    (IMP)changed, method_getTypeEncoding(change));
	return 1;
}

int
mak4_panel_material_install(id view)
{
	struct mak4_contrast identity = { 0, 1.0, 1.0, 1.0 };
	struct material *m;
	id own, backdrop, group, initial;
	if (!view || !admit() ||
	    !MSG1(BOOL, view, "isKindOfClass:", Class,
	          objc_getClass("NSVisualEffectView")) ||
	    provider(view) || object_getIvar(view, implementation))
		return provider(view) != nil;
	if (!(own = MSG(id, (id)provider_class, "new")))
		return 0;
	m = state(own);
	backdrop = MSG(id, CLS("CABackdropLayer"), "layer");
	group = MSG(id, CLS("NSVisualEffectView"),
	            "_behindWindowBackdropGroupName");
	initial = filters(0, identity);
	if (!backdrop || !group || !initial) {
		MSG(void, initial, "release");
		MSG(void, own, "release");
		return 0;
	}
	MSG1(void, backdrop, "setName:", id, STR("mak4.panel.backdrop"));
	MSG1(void, backdrop, "setGroupName:", id, group);
	MSG1(void, backdrop, "setGroupNamespace:", id,
	     STR("hostingNamespacedContext"));
	MSG1(void, backdrop, "setWindowServerAware:", BOOL, YES);
	MSG1(void, backdrop, "setScale:", double, 1);
	MSG1(void, backdrop, "setMarginWidth:", double, 0);
	MSG1(void, backdrop, "setFilters:", id, initial);
	MSG(void, initial, "release");
	objc_setAssociatedObject(own, &backdrop_key, backdrop,
	                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	m->backdrop = backdrop;
	m->strength = 0;
	m->contrast = identity;
	MSG1(void, own, "setVisualEffectView:", id, view);
	object_setIvar(view, implementation, own);
	MSG(void, own, "release");
	return 1;
}

int
mak4_panel_material_configure(id view, int strength,
                              struct mak4_contrast contrast, CGImageRef image,
                              CGSize size, CGFloat scale)
{
	id own = provider(view), list, mask, layer;
	struct material *m;
	CGRect center = CGRectMake(0, 0, 1, 1);
	if (!own)
		return 0;
	m = state(own);
	if (m->strength != strength ||
	    !contrast_equal(m->contrast, contrast)) {
		if (!(list = filters(mak4_panel_blur_sigma(strength),
		                     contrast)))
			return 0;
		MSG1(void, m->backdrop, "setFilters:", id, list);
		MSG(void, list, "release");
		m->strength = strength;
		m->contrast = contrast;
	}
	if (!image)
		MSG1(void, m->backdrop, "setMask:", id, nil);
	else {
		double width;
		if (!isfinite(scale) || scale <= 0 || size.width <= 0 ||
		    size.height <= 0)
			return 0;
		if (!(mask = MSG(id, m->backdrop, "mask"))) {
			if (!(mask = MSG(id, CLS("CALayer"), "layer")))
				return 0;
			MSG1(void, m->backdrop, "setMask:", id, mask);
		}
		width = CGImageGetWidth(image);
		if (width < lround(size.width * scale) && width > 2)
			center = CGRectMake(((width - 2) / 2) / width, 0,
			                    2 / width, 1);
		if (MSG(id, mask, "contents") != (id)image)
			MSG1(void, mask, "setContents:", CGImageRef, image);
		if (MSG(CGFloat, mask, "contentsScale") != scale)
			MSG1(void, mask, "setContentsScale:", CGFloat, scale);
		if (!CGRectEqualToRect(MSG(CGRect, mask, "contentsCenter"),
		                       center))
			MSG1(void, mask, "setContentsCenter:", CGRect, center);
		MSG1(void, mask, "setFrame:", CGRect,
		     CGRectMake(0, 0, size.width, size.height));
	}
	if (!(layer = MSG(id, view, "layer"))) {
		MSG1(void, view, "setWantsLayer:", BOOL, YES);
		layer = MSG(id, view, "layer");
	}
	if (layer)
		place_frame(m->backdrop, layer,
		            (size.width > 0 && size.height > 0) ?
		                    CGRectMake(0, 0, size.width, size.height) :
		                    MSG(CGRect, layer, "bounds"));
	return 1;
}

int
mak4_panel_material_resize(id view, CGSize size)
{
	id own = provider(view), layer, mask;
	struct material *m;
	CGRect bounds;
	if (!own || !isfinite(size.width) || !isfinite(size.height) ||
	    size.width <= 0 || size.height <= 0)
		return 0;
	m = state(own);
	if (!m || !m->backdrop)
		return 0;
	if (!(layer = MSG(id, view, "layer"))) {
		MSG1(void, view, "setWantsLayer:", BOOL, YES);
		layer = MSG(id, view, "layer");
	}
	if (!layer)
		return 0;
	bounds = CGRectMake(0, 0, size.width, size.height);
	place_frame(m->backdrop, layer, bounds);
	if ((mask = MSG(id, m->backdrop, "mask")))
		MSG1(void, mask, "setFrame:", CGRect, bounds);
	place_frame(m->fill, layer, bounds);
	return 1;
}

int
mak4_panel_material_owned(id view)
{
	return provider(view) != nil;
}

void
mak4_panel_material_refresh(id root)
{
	id own, children;
	unsigned long i, count;
	if (!root)
		return;
	if ((own = provider(root))) {
		MSG(void, state(own)->backdrop, "setNeedsDisplay");
		return;
	}
	children = MSG(id, root, "subviews");
	for (i = 0, count = mak4_count(children); i < count; i++)
		mak4_panel_material_refresh(mak4_at(children, i));
}

int
mak4_panel_material_fill(id view, CGColorRef color)
{
	id own = provider(view), layer;
	struct material *m;
	struct parameters p = { 0 };
	if (!own)
		return 0;
	m = state(own);
	if (!color) {
		MSG(void, m->fill, "removeFromSuperlayer");
		m->fill = nil;
		objc_setAssociatedObject(own, &fill_key, nil,
		                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		return 1;
	}
	if (!m->fill) {
		if (!(layer = MSG(id, CLS("CALayer"), "layer")))
			return 0;
		MSG1(void, layer, "setName:", id, STR("mak4.material.fill"));
		objc_setAssociatedObject(own, &fill_key, layer,
		                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		m->fill = layer;
	}
	MSG1(void, m->fill, "setBackgroundColor:", CGColorRef, color);
	if ((layer = MSG(id, view, "layer")))
		update(own, NULL, layer, p);
	return 1;
}

int
mak4_panel_material_remove(id view)
{
	id own = provider(view);
	struct material *m;
	if (!own)
		return 0;
	m = state(own);
	MSG(void, m->backdrop, "removeFromSuperlayer");
	MSG(void, m->fill, "removeFromSuperlayer");
	object_setIvar(view, implementation, nil);
	return 1;
}
