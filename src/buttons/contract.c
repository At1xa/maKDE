#include <objc/runtime.h>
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
	static const char *const types[] = {
		"@", ":", "{CGRect={CGPoint=dd}{CGSize=dd}}", "@"
	};
	return method_matches(method, "v", 4, types);
}

Method
mak4_buttons_update_method(void)
{
	Method method;

	method = class_getInstanceMethod(objc_getClass("_NSThemeWidgetCell"),
	    sel_registerName("updateLayerWithFrame:inView:"));
	return mak4_buttons_update_matches(method) ? method : NULL;
}

int
mak4_buttons_vp_named_contract(const char *name,
    struct mak4_buttons_vp_contract *out)
{
	static const char *const void0[] = { "@", ":" };
	static const char *const bool1[] = { "@", ":", "B" };
	Class cls;
	struct mak4_buttons_vp_contract vp;

	if (!out)
		return 0;
	memset(&vp, 0, sizeof(vp));
	cls = objc_getClass(name);
	if (!cls)
		return 0;
	vp.layout = class_getInstanceMethod(cls, sel_registerName("layout"));
	vp.layout_anim = class_getInstanceMethod(cls,
	    sel_registerName("layoutWithAnimation"));
	vp.update_layer = class_getInstanceMethod(cls,
	    sel_registerName("updateLayer"));
	vp.update_subviews = class_getInstanceMethod(cls,
	    sel_registerName("updateSubviewsIncludeTitleTextField:"));
	vp.update_subviews_anim = class_getInstanceMethod(cls,
	    sel_registerName("updateSubviewsWithAnimation"));
	vp.remove_subviews = class_getInstanceMethod(cls,
	    sel_registerName("removeSubviews"));
	vp.has_subviews = class_getInstanceMethod(cls,
	    sel_registerName("hasSubviews"));
	vp.button_cell = class_getInstanceMethod(cls,
	    sel_registerName("buttonCell"));
	if (!method_matches(vp.layout, "v", 2, void0) ||
	    !method_matches(vp.layout_anim, "v", 2, void0) ||
	    !method_matches(vp.update_layer, "v", 2, void0) ||
	    !method_matches(vp.update_subviews, "v", 3, bool1) ||
	    !method_matches(vp.update_subviews_anim, "v", 2, void0) ||
	    !method_matches(vp.remove_subviews, "v", 2, void0) ||
	    !method_matches(vp.has_subviews, "B", 2, void0) ||
	    !method_matches(vp.button_cell, "@", 2, void0))
		return 0;
	*out = vp;
	return 1;
}

int
mak4_buttons_vp_contract(struct mak4_buttons_vp_contract *out)
{
	return mak4_buttons_vp_named_contract(
	    "NSThemeWidgetAquaduckVisualProvider", out);
}
