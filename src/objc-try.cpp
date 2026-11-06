/*
 * Objective-C exceptions are C++ exceptions on Darwin, so catch (...) stops
 * one thrown by Cocoa without @try, whose metadata would pin the image. The
 * caller compiles with -fexceptions so the throw unwinds through C frames.
 */
extern "C" int
mak4_try(void (*work)(void *), void *context)
{
	try {
		work(context);
	} catch (...) {
		return 1;
	}
	return 0;
}
