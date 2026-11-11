#include <objc/runtime.h>
#include <stdlib.h>
#include <string.h>

#include "contract.h"

int
mak4_buttons_update_matches(Method method)
{
	static const char *types[] = {
		"@", ":", "{CGRect={CGPoint=dd}{CGSize=dd}}", "@"
	};
	char *type;
	unsigned i;
	int matches;

	if (!method || method_getNumberOfArguments(method) != 4)
		return 0;
	type = method_copyReturnType(method);
	matches = type && strcmp(type, "v") == 0;
	free(type);
	for (i = 0; matches && i < 4; i++) {
		type = method_copyArgumentType(method, i);
		matches = type && strcmp(type, types[i]) == 0;
		free(type);
	}
	return matches;
}

Method
mak4_buttons_update_method(void)
{
	Method method;

	method = class_getInstanceMethod(objc_getClass("_NSThemeWidgetCell"),
	    sel_registerName("updateLayerWithFrame:inView:"));
	return mak4_buttons_update_matches(method) ? method : NULL;
}
