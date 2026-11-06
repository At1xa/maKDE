/*
 * Objective-C exceptions are C++ exceptions on Darwin, so catch (...) stops
 * one thrown by Cocoa without @try, whose metadata would pin the image. The
 * caller compiles with -fexceptions so the throw unwinds through C frames.
 * Each converted module links its own private copy (ld -r), and the object
 * asks the final link for the C++ runtime it catches with.
 */
__asm__(".linker_option \"-lc++\"");

extern "C" __attribute__((visibility("hidden"))) int
mak4_try(void (*work)(void *), void *context)
{
	try {
		work(context);
	} catch (...) {
		return 1;
	}
	return 0;
}
