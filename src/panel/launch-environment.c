#include <CoreFoundation/CoreFoundation.h>

#include "launch-environment.h"

CFDictionaryRef
mak4_launch_environment(CFDictionaryRef environment)
{
	CFMutableDictionaryRef copy;

	copy = environment ? CFDictionaryCreateMutableCopy(NULL, 0, environment) :
	    CFDictionaryCreateMutable(NULL, 1, &kCFTypeDictionaryKeyCallBacks,
	                              &kCFTypeDictionaryValueCallBacks);
	/* LaunchServices merges overrides with the launcher's environment. */
	if (copy)
		CFDictionarySetValue(copy, CFSTR("ELECTRON_RUN_AS_NODE"),
		                     CFSTR(""));
	return copy;
}
