#import "dock-items.h"
#import "preview.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../dock/frame.h"
#include "../menubar/panel-geometry.h"
#include "../menubar/panel-image.h"
#include "../menubar/surface.h"
#include "server-settings.h"

static void
render_need(BOOL cond, const char *reason)
{
	if (!cond)
		[NSException raise:NSGenericException format:@"%s", reason];
}

static void
renderTaskApplet(NSString *root, NSString *output, int height)
{
	MAK4DockItems *model;
	MAK4PanelPreview *view;
	int width, scale = 2;
	NSWindow *window;
	CGContextRef context;
	NSGraphicsContext *graphics;
	CGImageRef rendered;
	char err[256] = "";

	render_need(height >= 20 && height <= 256,
	    "Task render height must be 20..256 points");
	[NSApplication sharedApplication];
	[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
	model = [MAK4DockItems new];
	[model refresh];
	view = [[MAK4PanelPreview alloc] initWithRoot:root model:model];
	view.renderingScale = 2;
	view.frame = NSMakeRect(0, 0, 800, height);
	width = (int)ceil(view.intrinsicContentSize.width);
	render_need(width > 0 && width <= 8192, "Task snapshot is too wide");
	window = [[NSWindow alloc]
	    initWithContentRect:NSMakeRect(0, 0, width, height)
	              styleMask:NSWindowStyleMaskBorderless
	                backing:NSBackingStoreBuffered
	                  defer:YES];
	window.releasedWhenClosed = NO;
	window.contentView = view;
	[view layoutSubtreeIfNeeded];
	render_need(view.contentFits, "Task and clock allocation overflow");

	context = mak4_frame_context((size_t)(width * scale),
	    (size_t)(height * scale));
	render_need(context != NULL, "Cannot allocate panel image");
	CGContextScaleCTM(context, scale, scale);
	graphics = [NSGraphicsContext graphicsContextWithCGContext:context
	                                                   flipped:NO];
	[view displayRectIgnoringOpacity:view.bounds inContext:graphics];
	rendered = CGBitmapContextCreateImage(context);
	CGContextRelease(context);
	render_need(rendered != NULL, "Cannot create task snapshot image");
	if (!mak4_frame_save_png(rendered, output.fileSystemRepresentation, err,
	    sizeof(err))) {
		CGImageRelease(rendered);
		render_need(NO, err[0] ? err : "PNG export failed");
	}
	CGImageRelease(rendered);
	[window close];
	mak4_panel_cache_clear();
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		BOOL action;
		MAK4DockItems *model;
		void (^output)(NSArray *, NSUInteger);

		if (argc == 2 && !strcmp(argv[1], "status"))
			return panelHostStatus(1, nil);
		if (argc == 3 && !strcmp(argv[1], "snapshot"))
			return panelHostStatus(2, @(argv[2]));
		if (argc == 3) {
			int result = mak4_panel_server_settings(argv[1],
			    argv[2]);
			if (result >= 0)
				return result;
		}
		if (argc == 3 && !strcmp(argv[1], "size")) {
			const char *err;
			id parsed = mak4_surface_configuration(@(argv[2]), 0);
			if (![parsed isKindOfClass:NSDictionary.class])
				return 1;
			if ((err = mak4_surface_validate(parsed))) {
				fputs(err, stderr);
				return 1;
			}
			printf("%d\n", mak4_surface_config(parsed).thickness);
			return 0;
		}
		if (argc == 5 && !strcmp(argv[1], "configure")) {
			char *end = NULL;
			long height = strtol(argv[4], &end, 10);
			id parsed;
			NSData *data;

			if (!*argv[4] || *end || height < 20 || height > 256)
				return 2;
			parsed = mak4_surface_configuration(@(argv[2]),
			    NSJSONReadingMutableContainers);
			if (![parsed isKindOfClass:NSMutableDictionary.class])
				return 1;
			parsed[@"thickness"] = @(height);
			data = [NSJSONSerialization dataWithJSONObject:parsed
			    options:NSJSONWritingPrettyPrinted error:nil];
			return data && [data writeToFile:@(argv[3])
			    atomically:YES] ? 0 : 1;
		}
		if (argc >= 2 && (!strcmp(argv[1], "preview") ||
		    !strcmp(argv[1], "component-preview"))) {
			char *end = NULL;
			long height;
			double duration = 0;

			if (argc < 3 || argc > 5) {
				fputs("usage: panel-items preview ROOT [HEIGHT] "
				    "[SECONDS]\n", stderr);
				return 2;
			}
			height = argc >= 4 ? strtol(argv[3], &end, 10) : 24;
			if (height < 20 || height > 256 ||
			    (argc >= 4 && (!*argv[3] || *end))) {
				fputs("Invalid height\n", stderr);
				return 2;
			}
			if (argc == 5) {
				duration = strtod(argv[4], &end);
				if (!*argv[4] || *end || !isfinite(duration) ||
				    duration <= 0) {
					fputs("Invalid duration\n", stderr);
					return 2;
				}
			}
			@try {
				return !strcmp(argv[1], "component-preview") ?
				    runPanelPreview(
				    [NSString stringWithUTF8String:argv[2]],
				    (int)height, duration) :
				    runIntegratedPanel(
				    [NSString stringWithUTF8String:argv[2]],
				    duration, (int)height);
			} @catch (NSException *error) {
				fprintf(stderr, "%s\n",
				    error.reason.UTF8String);
				return 1;
			}
		}
		if ((argc == 3 || argc == 4) &&
		    (!strcmp(argv[1], "panel") || !strcmp(argv[1], "menubar"))) {
			BOOL menubar = !strcmp(argv[1], "menubar");
			char *end = NULL;
			double duration = argc == 4 ? strtod(argv[3], &end) : 0;
			NSString *root;

			if (argc == 4 && (!*argv[3] || *end ||
			    !isfinite(duration) || duration <= 0)) {
				fputs("Invalid duration\n", stderr);
				return 2;
			}
			root = [NSString stringWithUTF8String:argv[2]];
			@try {
				return menubar ?
				    runMenuBarPanel(root, duration, 0) :
				    runIntegratedPanel(root, duration, 0);
			} @catch (NSException *error) {
				fprintf(stderr, "%s\n",
				    error.reason.UTF8String);
				return 1;
			}
		}
		if (argc >= 2 && !strcmp(argv[1], "render")) {
			char *end = NULL;
			long height;

			if (argc < 4 || argc > 5) {
				fputs("usage: panel-items render ROOT OUTPUT "
				    "[HEIGHT]\n", stderr);
				return 2;
			}
			height = argc == 5 ? strtol(argv[4], &end, 10) : 24;
			if (height < 20 || height > 256 ||
			    (argc == 5 && (!*argv[4] || *end))) {
				fputs("Invalid height\n", stderr);
				return 2;
			}
			@try {
				renderTaskApplet(
				    [NSString stringWithUTF8String:argv[2]],
				    [NSString stringWithUTF8String:argv[3]],
				    (int)height);
				return 0;
			} @catch (NSException *error) {
				fprintf(stderr, "%s\n",
				    error.reason.UTF8String);
				return 1;
			}
		}
		action = argc >= 2 && (!strcmp(argv[1], "open") ||
		    !strcmp(argv[1], "reveal"));
		if (argc < 2 || argc > 3 ||
		    (strcmp(argv[1], "list") && strcmp(argv[1], "watch") &&
		    !action) || (action ? argc != 3 : argc != 2)) {
			fputs("usage: panel-items list | watch | open ITEM_ID | "
			    "reveal ITEM_ID | render ROOT OUTPUT [HEIGHT] | "
			    "preview ROOT [HEIGHT] [SECONDS] | "
			    "panel ROOT [SECONDS] | menubar ROOT [SECONDS]\n",
			    stderr);
			return 2;
		}
		model = [MAK4DockItems new];
		output = ^(NSArray *items, NSUInteger revision) {
			NSData *data = [NSJSONSerialization
			    dataWithJSONObject:@{
			        @"revision": @(revision),
			        @"items": items
			    }
			               options:NSJSONWritingSortedKeys
			                 error:nil];
			fwrite(data.bytes, 1, data.length, stdout);
			fputc('\n', stdout);
			fflush(stdout);
		};
		if (!strcmp(argv[1], "watch")) {
			model.changed = output;
			[model start];
			[NSRunLoop.mainRunLoop run];
		} else {
			[model refresh];
			if (!strcmp(argv[1], "list")) {
				output(model.items, model.revision);
			} else {
				__block BOOL done = NO;
				__block int result = 0;
				[model performAction:!strcmp(argv[1], "reveal") ?
				    MAK4DockActionReveal : MAK4DockActionOpen
				                item:[NSString
				    stringWithUTF8String:argv[2]]
				          completion:^(NSError *error) {
					if (error) {
						fprintf(stderr, "%s\n",
						    error.localizedDescription
						    .UTF8String);
						result = 1;
					}
					done = YES;
				}];
				while (!done)
					[NSRunLoop.mainRunLoop
					    runUntilDate:[NSDate
					    dateWithTimeIntervalSinceNow:0.1]];
				return result;
			}
		}
		[model stop];
		return 0;
	}
}
