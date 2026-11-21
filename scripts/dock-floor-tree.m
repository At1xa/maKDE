#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <string.h>

#include "dock-theme-build.h"

#ifndef MAK4_DOCK_PROBE_OUTPUT
#error "Define MAK4_DOCK_PROBE_OUTPUT under build/probe"
#endif

static void
layers(CALayer *layer, FILE *out, unsigned depth)
{
	if (!layer || depth > 8)
		return;
	fprintf(out, "%*s%s name=%s frame=%s\n", depth * 2, "",
	    object_getClassName(layer), layer.name.UTF8String,
	    NSStringFromRect(NSRectFromCGRect(layer.frame)).UTF8String);
	for (CALayer *child in layer.sublayers)
		layers(child, out, depth + 1);
}

static void
inspect(void *unused)
{
	FILE *out;
	id transaction;
	NSArray *rows;
	CALayer *layer;
	id tile;
	int ident;

	(void)unused;
	if (!dock_theme_build() ||
	    !(out = fopen(MAK4_DOCK_PROBE_OUTPUT, "w")))
		return;
	@try {
		transaction = [[NSClassFromString(@"DOCKInstallTransaction") alloc]
		    init];
		rows = ((id (*)(id, SEL))objc_msgSend)(transaction,
		    sel_registerName("dockContents"));
		fprintf(out, "rows %s\n", rows.description.UTF8String);
		for (NSDictionary *row in rows) {
			if (![row[@"type"] isEqual:@"finder"])
				continue;
			ident = [row[@"id"] intValue];
			tile = ((id (*)(id, SEL, int))objc_msgSend)(transaction,
			    sel_registerName("tileForIdentifer:"), ident);
			fprintf(out, "tile %s\n", object_getClassName(tile));
			layer = object_getIvar(tile,
			    class_getInstanceVariable(object_getClass(tile), "_layer"));
			while (layer.superlayer)
				layer = layer.superlayer;
			layers(layer, out, 0);
#ifdef MAK4_DOCK_TEST_REPLACEMENT
			layer = object_getIvar(tile,
			    class_getInstanceVariable(object_getClass(tile), "_layer"));
			CALayer *imageLayer = ((id (*)(id, SEL))objc_msgSend)(layer,
			    sel_registerName("imageLayer"));
			id original = [imageLayer.contents retain];
			@try {
				((void (*)(id, SEL, id, BOOL, id))objc_msgSend)(tile,
				    sel_registerName("setReplacementAppImage:usesIconServices:glassCompositingFilter:"),
				    original, NO, nil);
				[CATransaction flush];
				fprintf(out, "replacement contents identical=%d\n",
				    imageLayer.contents == original);
			} @finally {
				((void (*)(id, SEL))objc_msgSend)(tile,
				    sel_registerName("removeReplacementAppImage"));
				[CATransaction flush];
				fprintf(out, "restored contents identical=%d\n",
				    imageLayer.contents == original);
				[original release];
			}
#endif
		}
		[transaction release];
	} @catch (NSException *exception) {
		fprintf(out, "%s: %s\n", exception.name.UTF8String,
		    exception.reason.UTF8String);
	}
	fclose(out);
}

__attribute__((constructor)) static void
start(void)
{
	dispatch_async_f(dispatch_get_main_queue(), NULL, inspect);
}
