#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/objc.h"

#ifndef MAK4_PROBE_OUTPUT
#error "Define MAK4_PROBE_OUTPUT under build/probe"
#endif

static const char *
utf8(id s)
{
	return s ? MSG(const char *, s, "UTF8String") : "";
}

static id
ivar_obj(id obj, const char *name, const char *enc)
{
	Ivar iv = class_getInstanceVariable(object_getClass(obj), name);

	return iv && !strcmp(ivar_getTypeEncoding(iv), enc) ? object_getIvar(obj, iv) : nil;
}

static void
fields(FILE *out, Class type)
{
	unsigned int i, n;
	Ivar *ivars = class_copyIvarList(type, &n);

	fprintf(out, "CLASS %s parent=%s size=%zu\n", class_getName(type),
	    class_getName(class_getSuperclass(type)), class_getInstanceSize(type));
	for (i = 0; i < n; i++)
		fprintf(out, "  %s +%lx %s\n", ivar_getName(ivars[i]),
		    (unsigned long)ivar_getOffset(ivars[i]), ivar_getTypeEncoding(ivars[i]));
	free(ivars);
}

static void
views(FILE *out, id view, unsigned depth)
{
	id children, scene, identifier;
	CGRect frame;
	unsigned long i;

	if (!view || depth > 5)
		return;
	frame = MSG(CGRect, view, "frame");
	fprintf(out, "%*s%s %.0f,%.0f %.0fx%.0f\n", depth * 2, "",
	    object_getClassName(view), frame.origin.x, frame.origin.y,
	    frame.size.width, frame.size.height);
	if (MSG1(BOOL, view, "isKindOfClass:", Class, objc_getClass("NSSceneHostingView"))) {
		scene = MSG(id, view, "scene");
		if (object_getClass(scene) == objc_getClass("FBSComponentScene")) {
			id inner = ivar_obj(scene, "_scene", "@");
			if (inner)
				scene = inner;
		}
		identifier = MSG1(BOOL, scene, "isKindOfClass:", Class, objc_getClass("FBSScene")) ?
		    MSG(id, scene, "identifier") : nil;
		if (!identifier && object_getClass(scene) == objc_getClass("FBScene"))
			identifier = ivar_obj(scene, "_identifier", "@\"NSString\"");
		fprintf(out, "%*sSCENE %s %s\n", depth * 2, "",
		    object_getClassName(scene), utf8(identifier));
	}
	children = MSG(id, view, "subviews");
	for (i = 0; i < mak4_count(children); i++)
		views(out, mak4_at(children, i), depth + 1);
}

static void
report(FILE *out, int metadata)
{
	const struct mach_header_64 *image = (const void *)_dyld_get_image_header(0);
	const struct load_command *cmd = (const void *)(image + 1);
	Class type, *classes;
	id bar, slots, all, item, window, actual;
	Ivar field;
	unsigned int i, n, count = 0;
	unsigned long j;

	for (i = 0; i < image->ncmds; i++, cmd = (const void *)((const char *)cmd + cmd->cmdsize)) {
		if (cmd->cmd != LC_UUID)
			continue;
		fputs("UUID ", out);
		for (n = 0; n < 16; n++)
			fprintf(out, "%02x", ((const struct uuid_command *)cmd)->uuid[n]);
		fputc('\n', out);
	}
	for (type = (metadata & 1) ? objc_getClass("ControlCenterApp.StatusItem") : Nil; type;
	    type = class_getSuperclass(type))
		fields(out, type);
	classes = (metadata & 1) ? objc_copyClassList(&count) : NULL;
	for (i = 0; i < count; i++) {
		const char *cn = class_getName(classes[i]);
		if (strstr(cn, "StatusItem") || strstr(cn, "MenuBarClient") ||
		    strstr(cn, "HostedViewScene"))
			fields(out, classes[i]);
	}
	free(classes);
	bar = MSG(id, CLS("NSStatusBar"), "systemStatusBar");
	slots = MSG(id, bar, "_statusItems");
	all = MSG(id, slots, "allObjects");
	fprintf(out, "BAR %s slots=%s count=%lu\n", object_getClassName(bar),
	    object_getClassName(slots), mak4_count(all));
	for (j = 0; j < mak4_count(all); j++) {
		item = mak4_at(all, j);
		fprintf(out, "  ITEM %s name=%s view=%s window=%s\n",
		    object_getClassName(item), utf8(MSG(id, item, "autosaveName")),
		    object_getClassName(MSG(id, item, "view")),
		    object_getClassName(MSG(id, item, "_window")));
	}
	all = MSG(id, MSG(id, CLS("NSApplication"), "sharedApplication"), "windows");
	field = class_getInstanceVariable(objc_getClass("NSStatusItem"), "_fStatusBar");
	for (j = 0; j < mak4_count(all); j++) {
		window = mak4_at(all, j);
		if ((metadata & 2) && j != (unsigned)(metadata >> 2))
			continue;
		fprintf(out, "WINDOW %s number=%ld visible=%d\n", object_getClassName(window),
		    MSG(long, window, "windowNumber"), MSG(BOOL, window, "isVisible"));
		if (metadata & 2) {
			views(out, MSG(id, window, "contentView"), 0);
			continue;
		}
		if (!MSG1(BOOL, window, "respondsToSelector:", SEL, sel_registerName("statusItem")))
			continue;
		item = MSG(id, window, "statusItem");
		actual = item && field ? object_getIvar(item, field) : nil;
		slots = MSG(id, actual, "_statusItems");
		fprintf(out, "  owner=%s name=%s bar=%s system=%d count=%lu\n",
		    object_getClassName(item), utf8(MSG(id, item, "autosaveName")),
		    object_getClassName(actual), actual == bar,
		    mak4_count(MSG(id, slots, "allObjects")));
	}
	all = MSG(id, CLS("NSStatusItemHost"), "allHosts");
	fprintf(out, "HOSTS %s count=%lu\n", object_getClassName(all), mak4_count(all));
	for (j = 0; j < mak4_count(all); j++) {
		int pid = 0;

		item = mak4_at(all, j);
		field = class_getInstanceVariable(object_getClass(item), "_pid");
		if (field && !strcmp(ivar_getTypeEncoding(field), "i"))
			memcpy(&pid, (const char *)item + ivar_getOffset(field), sizeof(pid));
		fprintf(out, "  HOST %s pid=%d id=%s\n", object_getClassName(item), pid,
		    utf8(MSG(id, item, "persistentIdentifier")));
	}
}

struct report_context { FILE *out; int flags; };

static void
brief(void *value)
{
	struct report_context *c = value;

	report(c->out, c->flags);
}

const char *
mak4_runtime_labels_call(const char *filter, const char *image)
{
	static char *response;
	size_t length;
	FILE *out;
	struct report_context ctx;

	(void)image;
	free(response);
	if (!(out = open_memstream(&response, &length)))
		return "ERROR: cannot open memory report\n";
	fputs("PASS: native status owner inventory\n", out);
	ctx = (struct report_context){out,
	    filter && !strncmp(filter, "views", 5) ? 2 + 4 * atoi(filter + 5) : 0};
	if (pthread_main_np())
		brief(&ctx);
	else
		dispatch_sync_f(dispatch_get_main_queue(), &ctx, brief);
	fclose(out);
	if (length > 3700)
		response[3700] = '\0';
	return response;
}

static void
inspect(void *unused)
{
	FILE *out;

	(void)unused;
	if ((out = fopen(MAK4_PROBE_OUTPUT, "w"))) {
		report(out, 1);
		fclose(out);
	}
}

__attribute__((constructor)) static void
start(void)
{
	dispatch_async_f(dispatch_get_main_queue(), NULL, inspect);
}
