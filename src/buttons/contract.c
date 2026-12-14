#include <objc/runtime.h>
#include <string.h>
#include "contract.h"
static int
mchk(Method m, const char *e)
{
	const char *p = m ? method_getTypeEncoding(m) : 0;
	for (; p && *p; p++)
		if (*p < '0' || *p > '9')
			if (*p != *e++)
				return 0;
	return p && !*e;
}
int
mak4_buttons_update_matches(Method m)
{
	return mchk(m, "v@:{CGRect={CGPoint=dd}{CGSize=dd}}@");
}
Method
mak4_buttons_update_method(void)
{
	Method m = class_getInstanceMethod(
		objc_getClass("_NSThemeWidgetCell"),
		sel_registerName("updateLayerWithFrame:inView:"));
	return mak4_buttons_update_matches(m) ? m : 0;
}
int
mak4_buttons_vp_named_contract(const char *n,
                               struct mak4_buttons_vp_contract *o)
{
	static const char sp[] =
		"layout\0v@:\0layoutWithAnimation\0v@:\0updateLayer\0v@:\0"
		"updateSubviewsIncludeTitleTextField:\0v@:B\0"
		"updateSubviewsWithAnimation\0v@:\0removeSubviews\0v@:\0"
		"hasSubviews\0B@:\0buttonCell\0@@:\0";
	Class c;
	Method ms[8];
	const char *p = sp, *e;
	int i;
	if (!o || !(c = objc_getClass(n)))
		return 0;
	for (i = 0; i < 8; i++, p = e + strlen(e) + 1)
		if (e = p + strlen(p) + 1,
		    !mchk((ms[i] = class_getInstanceMethod(
				   c, sel_registerName(p))),
		          e))
			return 0;
	memcpy(o, ms, sizeof(ms));
	return 1;
}
int
mak4_buttons_vp_contract(struct mak4_buttons_vp_contract *o)
{
	return mak4_buttons_vp_named_contract(
		"NSThemeWidgetAquaduckVisualProvider", o);
}
