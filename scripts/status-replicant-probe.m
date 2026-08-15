/*
 * Logs each status-item replica a process creates: the parent item's autosave
 * name and the creating call stack. Load into a status owner, then change
 * Spaces or displays. Writes MAK4_REPLICANT_PROBE_OUTPUT.
 */
#import <AppKit/AppKit.h>
#include <objc/runtime.h>
#include <stdio.h>

#ifndef MAK4_REPLICANT_PROBE_OUTPUT
#error "Define MAK4_REPLICANT_PROBE_OUTPUT to a file under build/probe"
#endif

typedef id (*Init)(id, SEL, id, id);

static Init original;
static FILE *out;

static id
created(id self, SEL selector, id bar, id parent)
{
	NSStatusItem *item = parent;

	fprintf(out, "replicant parent=%s\n%s\n", item.autosaveName.UTF8String ?:
	    "", [NSThread.callStackSymbols componentsJoinedByString:@"\n"]
	    .UTF8String);
	fflush(out);
	return original(self, selector, bar, parent);
}

__attribute__((constructor)) static void
start(void)
{
	Method method;

	method = class_getInstanceMethod(objc_getClass("NSStatusItemReplicant"),
	    sel_registerName("_initWithStatusBar:parent:"));
	if (!method || strcmp(method_getTypeEncoding(method), "@32@0:8@16@24") ||
	    !(out = fopen(MAK4_REPLICANT_PROBE_OUTPUT, "w")))
		return;
	fputs("start\n", out);
	fflush(out);
	original = (Init)method_setImplementation(method, (IMP)created);
}
