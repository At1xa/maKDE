#include <objc/runtime.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "contract.h"

static int
method_matches(Method method, const char *ret, unsigned nargs,
    const char *const *args)
{
	char *type;
	unsigned i;
	int matches;

	if (!method || method_getNumberOfArguments(method) != nargs)
		return 0;
	type = method_copyReturnType(method);
	matches = type && strcmp(type, ret) == 0;
	free(type);
	for (i = 0; matches && i < nargs; i++) {
		type = method_copyArgumentType(method, i);
		matches = type && strcmp(type, args[i]) == 0;
		free(type);
	}
	return matches;
}

int
mak4_buttons_update_matches(Method method)
{
	static const char *const types[] = { "@", ":", "{CGRect={CGPoint=dd}{CGSize=dd}}", "@" };
	return method_matches(method, "v", 4, types);
}

Method
mak4_buttons_update_method(void)
{
	Method m = class_getInstanceMethod(objc_getClass("_NSThemeWidgetCell"),
	    sel_registerName("updateLayerWithFrame:inView:"));
	return mak4_buttons_update_matches(m) ? m : NULL;
}

int
mak4_buttons_vp_named_contract(const char *name,
    struct mak4_buttons_vp_contract *out)
{
	static const char *const void0[] = { "@", ":" };
	static const char *const bool1[] = { "@", ":", "B" };
	static const struct { size_t off; const char *sel, *ret; unsigned n; const char *const *args; } spec[] = {
		{ offsetof(struct mak4_buttons_vp_contract, layout), "layout", "v", 2, void0 },
		{ offsetof(struct mak4_buttons_vp_contract, layout_anim), "layoutWithAnimation", "v", 2, void0 },
		{ offsetof(struct mak4_buttons_vp_contract, update_layer), "updateLayer", "v", 2, void0 },
		{ offsetof(struct mak4_buttons_vp_contract, update_subviews), "updateSubviewsIncludeTitleTextField:", "v", 3, bool1 },
		{ offsetof(struct mak4_buttons_vp_contract, update_subviews_anim), "updateSubviewsWithAnimation", "v", 2, void0 },
		{ offsetof(struct mak4_buttons_vp_contract, remove_subviews), "removeSubviews", "v", 2, void0 },
		{ offsetof(struct mak4_buttons_vp_contract, has_subviews), "hasSubviews", "B", 2, void0 },
		{ offsetof(struct mak4_buttons_vp_contract, button_cell), "buttonCell", "@", 2, void0 },
	};
	Class cls;
	struct mak4_buttons_vp_contract vp;
	size_t i;

	if (!out || !(cls = objc_getClass(name)))
		return 0;
	memset(&vp, 0, sizeof(vp));
	for (i = 0; i < sizeof(spec) / sizeof(spec[0]); i++) {
		Method m = class_getInstanceMethod(cls, sel_registerName(spec[i].sel));
		if (!method_matches(m, spec[i].ret, spec[i].n, spec[i].args))
			return 0;
		*(Method *)((char *)&vp + spec[i].off) = m;
	}
	*out = vp;
	return 1;
}

int
mak4_buttons_vp_contract(struct mak4_buttons_vp_contract *out)
{
	return mak4_buttons_vp_named_contract("NSThemeWidgetAquaduckVisualProvider", out);
}
