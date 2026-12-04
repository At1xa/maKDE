/*
 * Logs each status-item replica a process creates: the parent item's autosave
 * name and the creating call stack. Load into a status owner, then change
 * Spaces or displays. Writes MAK4_REPLICANT_PROBE_OUTPUT.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>

#include "../src/objc.h"

typedef id (*InitFn)(id, SEL, id, id);

static InitFn original;
static FILE *out;

static id
created(id self, SEL selector, id bar, id parent)
{
	id name = parent ? MSG(id, parent, "autosaveName") : nil;
	id syms = MSG(id, CLS("NSThread"), "callStackSymbols");
	id joined = MSG1(id, syms, "componentsJoinedByString:", id, STR("\n"));
	const char *ns = name ? MSG(const char *, name, "UTF8String") : NULL;
	const char *js = joined ? MSG(const char *, joined, "UTF8String") : "";

	fprintf(out, "replicant parent=%s\n%s\n", ns ? ns : "", js);
	fflush(out);
	return original(self, selector, bar, parent);
}

__attribute__((constructor)) static void
start(void)
{
	Method method;

	method = class_getInstanceMethod(
		objc_getClass("NSStatusItemReplicant"),
		sel_registerName("_initWithStatusBar:parent:"));
	if (!method ||
	    strcmp(method_getTypeEncoding(method), "@32@0:8@16@24") ||
	    !(out = fopen(MAK4_REPLICANT_PROBE_OUTPUT, "w")))
		return;
	fputs("start\n", out);
	fflush(out);
	original = (InitFn)method_setImplementation(method, (IMP)created);
}
