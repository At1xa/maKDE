#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../menubar/code-page.h"
#include "../menubar/image-uuid.h"
#include "../objc.h"
#include "background-layers.h"
#include "floor-producer.h"

/*
 * Exact-build contract for Dock.app arm64e (macOS 27.2.1 build 26B131):
 * LC_UUID C53975B1-2956-3ED4-B699-D4CE2E6A602C.
 * ModernFloorLayer.initWithCoder: sits at +0x000ea1b4; ModernFloorLayer's
 * sole call to DLMaterialLayerController.update(...) is at +0x000ea4a4.
 */
enum {
	FLOOR_INIT_CODER_OFF = 0x000ea1b4u,
	FLOOR_GLASS_CALL_OFF = 0x000ea4a4u,
	ARM64_NOP = 0xd503201fu,
	FLOOR_GLASS_CALL_WORD = 0x97ff42a3u,
	LUMA_SIZE = 5,
	LUMA_TAG_OFF = 4,
	LAYOUT_SIZE = 0x30,
	LAYOUT_ELEMENTS_OFF = 0x28,
	ENV_SIZE = 0x39,
	ENV_GROUP_OFF = 0x18,
	ENV_OBJ_OFF = 0x28
};

struct ctrl_fields {
	size_t luma, layout, env, root_view, subviews, mask;
	id view;
};

static const uint8_t dock_uuid[16] = { 0xc5, 0x39, 0x75, 0xb1, 0x29, 0x56,
                                       0x3e, 0xd4, 0xb6, 0x99, 0xd4, 0xce,
                                       0x2e, 0x6a, 0x60, 0x2c };

static uint32_t *gate_site;
static uint32_t gate_original;
static int gate_active;

static int
set_err(char *err, size_t err_size, const char *fmt, ...)
{
	va_list ap;

	if (!err || !err_size)
		return -1;
	va_start(ap, fmt);
	vsnprintf(err, err_size, fmt, ap);
	va_end(ap);
	if (!err[0])
		snprintf(err, err_size, "Floor producer failure");
	return -1;
}

static void
release_objc(const struct mak4_floor_swift_ops *ops, void *obj)
{
	if (!obj)
		return;
	if (ops->objc_release_fn)
		ops->objc_release_fn(obj);
	else
		MSG(void, (id)obj, "release");
}

static int
resolve_swift_ops(const struct mak4_floor_swift_ops *in,
                  struct mak4_floor_swift_ops *out, char *err, size_t err_size)
{
	void *sym;

	if (in) {
		*out = *in;
		if (!out->empty_array || !out->bridge_release)
			return set_err(err, err_size,
			               "Incomplete Swift runtime hooks");
		return 0;
	}
	sym = dlsym(RTLD_DEFAULT, "_swiftEmptyArrayStorage");
	out->empty_array = sym;
	sym = dlsym(RTLD_DEFAULT, "swift_bridgeObjectRelease");
	out->bridge_release = (void (*)(void *))sym;
	out->objc_release_fn = NULL;
	if (!out->empty_array || !out->bridge_release)
		return set_err(
			err, err_size,
			"Missing Swift runtime symbols for floor disposal");
	return 0;
}

static int
field_in_bounds(Class cls, const char *name, size_t size, size_t inst_size,
                size_t *out_off)
{
	Ivar iv = class_getInstanceVariable(cls, name);
	ptrdiff_t off;

	if (!iv)
		return 0;
	off = ivar_getOffset(iv);
	if (off < (ptrdiff_t)sizeof(void *))
		return 0;
	if ((size_t)off > inst_size || size > inst_size - (size_t)off)
		return 0;
	*out_off = (size_t)off;
	return 1;
}

static int
ranges_disjoint(const size_t *offs, const size_t *sizes, size_t count)
{
	size_t i, j;

	for (i = 0; i < count; i++)
		for (j = i + 1; j < count; j++)
			if (offs[i] < offs[j] + sizes[j] &&
			    offs[j] < offs[i] + sizes[i])
				return 0;
	return 1;
}

static int
resolve_controller_fields(id gc, struct ctrl_fields *f, char *err,
                          size_t err_size)
{
	Class cls, view_cls;
	size_t inst_size, view_size, root_off;
	size_t offs[5], sizes[5];

	if (!gc)
		return set_err(err, err_size,
		               "Missing Dock floor glassController");
	cls = object_getClass(gc);
	inst_size = class_getInstanceSize(cls);
	if (!field_in_bounds(cls, "rootLayer", sizeof(void *), inst_size,
	                     &root_off) ||
	    !field_in_bounds(cls, "backdropLuma", LUMA_SIZE, inst_size,
	                     &f->luma) ||
	    !field_in_bounds(cls, "layoutConfiguration", LAYOUT_SIZE,
	                     inst_size, &f->layout) ||
	    !field_in_bounds(cls, "environment", ENV_SIZE, inst_size,
	                     &f->env) ||
	    !field_in_bounds(cls, "rootView", sizeof(void *), inst_size,
	                     &f->root_view))
		return set_err(
			err, err_size,
			"Unsupported DLMaterialLayerController field layout");
	offs[0] = root_off;
	sizes[0] = sizeof(void *);
	offs[1] = f->luma;
	sizes[1] = LUMA_SIZE;
	offs[2] = f->layout;
	sizes[2] = LAYOUT_SIZE;
	offs[3] = f->env;
	sizes[3] = ENV_SIZE;
	offs[4] = f->root_view;
	sizes[4] = sizeof(void *);
	if (!ranges_disjoint(offs, sizes, 5))
		return set_err(
			err, err_size,
			"Overlapping DLMaterialLayerController field offsets");
	memcpy(&f->view, (const char *)gc + f->root_view, sizeof(f->view));
	f->subviews = 0;
	f->mask = 0;
	if (!f->view)
		return 0;
	view_cls = object_getClass(f->view);
	view_size = class_getInstanceSize(view_cls);
	if (!field_in_bounds(view_cls, "subviews", sizeof(void *), view_size,
	                     &f->subviews) ||
	    !field_in_bounds(view_cls, "mask", sizeof(void *), view_size,
	                     &f->mask) ||
	    f->subviews == f->mask)
		return set_err(err, err_size,
		               "Unsupported Dock DLView field layout");
	return 0;
}

int
mak4_floor_producer_gate_site(uint32_t *site, uint32_t expected, char *err,
                              size_t err_size)
{
	uint32_t nop = ARM64_NOP;
	const char *patch_err;
	int kerr = 0;

	if (!site || expected == ARM64_NOP)
		return set_err(err, err_size,
		               "Invalid floor producer gate address");
	if (gate_active) {
		if (gate_site == site && *site == ARM64_NOP)
			return 0;
		return set_err(
			err, err_size,
			"Floor producer gate already active at another site");
	}
	if (*site != expected)
		return set_err(
			err, err_size,
			"Unexpected instruction at Dock floor producer site "
			"(got 0x%08x, expected 0x%08x)",
			*site, expected);
	patch_err = mak4_code_page_patch(site, &nop, 1, &kerr);
	if (patch_err)
		return set_err(err, err_size,
		               "Cannot gate Dock floor producer: %s (%d)",
		               patch_err, kerr);
	gate_site = site;
	gate_original = expected;
	gate_active = 1;
	return 0;
}

int
mak4_floor_producer_gate_dock(char *err, size_t err_size)
{
	Class floor_cls;
	Method init_coder;
	const void *raw;
	Dl_info info;
	uintptr_t off;
	uint32_t *site;

	floor_cls = objc_getClass("_TtC8DockCore16ModernFloorLayer");
	init_coder = floor_cls ? class_getInstanceMethod(
					 floor_cls,
					 sel_registerName("initWithCoder:")) :
	                         NULL;
	if (!init_coder)
		return set_err(
			err, err_size,
			"Missing ModernFloorLayer initWithCoder: method");
	raw = ptrauth_strip((void *)method_getImplementation(init_coder),
	                    ptrauth_key_function_pointer);
	if (!raw || !dladdr(raw, &info) || !info.dli_fbase ||
	    !mak4_symbol_uuid(raw, dock_uuid))
		return set_err(err, err_size,
		               "Unsupported Dock build for floor producer "
		               "retirement");
	off = (uintptr_t)raw - (uintptr_t)info.dli_fbase;
	if (off != FLOOR_INIT_CODER_OFF)
		return set_err(err, err_size,
		               "ModernFloorLayer offset mismatch (0x%lx)",
		               (unsigned long)off);
	site = (uint32_t *)((uintptr_t)info.dli_fbase + FLOOR_GLASS_CALL_OFF);
	if (site[-3] != 0x910183e0u || site[-2] != 0x910283e1u ||
	    site[-1] != 0xd2800002u || site[1] != 0xaa1603e0u ||
	    site[2] != 0x94053b5cu)
		return set_err(
			err, err_size,
			"ModernFloorLayer layout prologue signature mismatch");
	if (gate_active && gate_site == site && *site == ARM64_NOP)
		return 0;
	return mak4_floor_producer_gate_site(site, FLOOR_GLASS_CALL_WORD, err,
	                                     err_size);
}

int
mak4_floor_producer_restore_gate(char *err, size_t err_size)
{
	const char *patch_err;
	int kerr = 0;

	if (!gate_active)
		return 0;
	if (!gate_site || *gate_site != ARM64_NOP)
		return set_err(err, err_size,
		               "Another plug-in modified the Dock floor "
		               "producer site");
	patch_err = mak4_code_page_patch(gate_site, &gate_original, 1, &kerr);
	if (patch_err)
		return set_err(err, err_size,
		               "Cannot restore Dock floor producer: %s (%d)",
		               patch_err, kerr);
	gate_site = NULL;
	gate_original = 0;
	gate_active = 0;
	return 0;
}

int
mak4_floor_producer_gated(void)
{
	return gate_active && gate_site && *gate_site == ARM64_NOP;
}

int
mak4_floor_controller_dispose(void *controller, void *root_layer,
                              const struct mak4_floor_swift_ops *ops,
                              char *err, size_t err_size)
{
	struct mak4_floor_swift_ops resolved;
	struct ctrl_fields f;
	char *base, *vbase, *luma, *layout, *env;
	void *old_subviews, *old_mask, *old_elements, *old_group, *old_obj;
	uintptr_t none_tag = 1;

	if (!root_layer)
		return set_err(err, err_size, "Missing Dock floor rootLayer");
	if (resolve_swift_ops(ops, &resolved, err, err_size) ||
	    resolve_controller_fields((id)controller, &f, err, err_size))
		return -1;
	mak4_background_dispose_sublayers(root_layer);
	if (f.view) {
		vbase = (char *)f.view;
		memcpy(&old_subviews, vbase + f.subviews,
		       sizeof(old_subviews));
		memcpy(vbase + f.subviews, &resolved.empty_array,
		       sizeof(old_subviews));
		if (old_subviews && old_subviews != resolved.empty_array)
			resolved.bridge_release(old_subviews);
		memcpy(&old_mask, vbase + f.mask, sizeof(old_mask));
		memset(vbase + f.mask, 0, sizeof(old_mask));
		if (old_mask)
			release_objc(&resolved, old_mask);
	}
	base = (char *)controller;
	luma = base + f.luma;
	memset(luma, 0, LUMA_TAG_OFF);
	luma[LUMA_TAG_OFF] = 1;
	layout = base + f.layout;
	memcpy(&old_elements, layout + LAYOUT_ELEMENTS_OFF,
	       sizeof(old_elements));
	memset(layout, 0, LAYOUT_SIZE);
	if (old_elements)
		resolved.bridge_release(old_elements);
	env = base + f.env;
	memcpy(&old_group, env + ENV_GROUP_OFF, sizeof(old_group));
	memcpy(&old_obj, env + ENV_OBJ_OFF, sizeof(old_obj));
	memset(env, 0, ENV_SIZE);
	memcpy(env + ENV_GROUP_OFF, &none_tag, sizeof(none_tag));
	if ((uintptr_t)old_group != 1) {
		if (old_group)
			resolved.bridge_release(old_group);
		if (old_obj)
			release_objc(&resolved, old_obj);
	}
	return 0;
}

int
mak4_floor_controller_disposed(void *controller, void *root_layer,
                               const struct mak4_floor_swift_ops *ops,
                               char *err, size_t err_size)
{
	struct mak4_floor_swift_ops resolved;
	struct ctrl_fields f;
	char *base, *vbase;
	void *subviews = NULL, *mask = NULL, *elements = NULL;
	uintptr_t group_tag = 0;

	if (!mak4_background_sublayers_empty(root_layer))
		return set_err(
			err, err_size,
			"Native floor background sublayers are still present");
	if (resolve_swift_ops(ops, &resolved, err, err_size) ||
	    resolve_controller_fields((id)controller, &f, err, err_size))
		return -1;
	if (f.view) {
		vbase = (char *)f.view;
		memcpy(&subviews, vbase + f.subviews, sizeof(subviews));
		memcpy(&mask, vbase + f.mask, sizeof(mask));
		if (subviews != resolved.empty_array || mask)
			return set_err(err, err_size,
			               "Native floor DLView subviews were not "
			               "disposed");
	}
	base = (char *)controller;
	memcpy(&elements, base + f.layout + LAYOUT_ELEMENTS_OFF,
	       sizeof(elements));
	memcpy(&group_tag, base + f.env + ENV_GROUP_OFF, sizeof(group_tag));
	if ((unsigned char)base[f.luma + LUMA_TAG_OFF] != 1 || elements ||
	    group_tag != 1)
		return set_err(
			err, err_size,
			"Native floor controller cached layout/environment is "
			"active");
	return 0;
}
