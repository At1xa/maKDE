/*
 * Read-only: lists AppKit/SkyLight-linked Objective-C classes and methods whose
 * names contain every given substring (case-insensitive). Calls nothing found.
 */
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>

static int
matches(NSString *s, int argc, char **argv)
{
	int i;

	for (i = 1; i < argc; i++)
		if ([s rangeOfString:@(argv[i])
		    options:NSCaseInsensitiveSearch].location == NSNotFound)
			return 0;
	return 1;
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		unsigned count = 0, i, j;
		Class *classes;

		[NSApplication sharedApplication];
		classes = objc_copyClassList(&count);
		for (i = 0; i < count; i++) {
			NSString *name = @(class_getName(classes[i]));
			int meta;

			for (meta = 0; meta < 2; meta++) {
				unsigned n = 0;
				Method *methods = class_copyMethodList(
				    meta ? object_getClass(classes[i]) :
				    classes[i], &n);

				for (j = 0; j < n; j++) {
					NSString *sel = NSStringFromSelector(
					    method_getName(methods[j]));

					if (matches(sel, argc, argv) ||
					    matches([name
					    stringByAppendingString:sel],
					    argc, argv))
						printf("%c[%s %s] %s\n",
						    meta ? '+' : '-',
						    name.UTF8String,
						    sel.UTF8String,
						    method_getTypeEncoding(
						    methods[j]));
				}
				free(methods);
			}
		}
		free(classes);
	}
	return 0;
}
