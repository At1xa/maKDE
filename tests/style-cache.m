#import <AppKit/AppKit.h>
#include <fcntl.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../src/menubar/title-controller.h"

extern char **environ;

static void
check(int condition, const char *message)
{
	if (!condition) {
		fprintf(stderr, "%s\n", message);
		exit(1);
	}
}

static void
put(NSString *path, const char *text)
{
	NSFileManager *fm = NSFileManager.defaultManager;
	NSError *error = nil;
	FILE *file;

	check([fm createDirectoryAtPath:path.stringByDeletingLastPathComponent
	    withIntermediateDirectories:YES attributes:nil error:&error],
	    "fixture mkdir failed");
	file = fopen(path.UTF8String, "wb");
	check(file && fputs(text, file) >= 0, "fixture write failed");
	check(!fclose(file), "fixture close failed");
}

static void
complete(NSString *cached)
{
	const char *names[] = {
		"pieces.tsv", "piece.png",
		"solid/pieces.tsv", "solid/piece.png",
		"menu/pieces.tsv", "menu/piece.png"
	};
	NSData *expected = [@"pixels" dataUsingEncoding:NSUTF8StringEncoding];

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		NSString *p = [cached stringByAppendingPathComponent:@(names[i])];
		NSData *data = [NSData dataWithContentsOfFile:p];
		check([data isEqualToData:expected],
		    "cached artwork is incomplete or corrupt");
	}
}

int
main(int argc, char **argv)
{
	if (argc == 4 && !strcmp(argv[1], "--publish")) {
		char token;
		char err[512] = "";
		NSString *lib;

		check(read(STDIN_FILENO, &token, 1) == 1,
		    "publisher barrier failed");
		@autoreleasepool {
			lib = [@(argv[2]) stringByAppendingPathComponent:@"runtime.dylib"];
			if (mak4_title_copy_style(argv[2], lib.UTF8String,
			    argv[3], "/config/panel.json", "bar.json",
			    err, sizeof(err)) != 0) {
				fprintf(stderr, "%s\n", err[0] ? err : "copy failed");
				return 1;
			}
		}
		return 0;
	}
	@autoreleasepool {
		char pattern[] = "/private/tmp/mak4-style.XXXXXX";
		char *created = mkdtemp(pattern);
		char err[512] = "";
		NSFileManager *fm = NSFileManager.defaultManager;
		NSString *root, *assets, *state, *lib, *jsonPath, *cached;
		NSData *json;
		NSDictionary *config;
		const char *names[] = {
			"pieces.tsv", "piece.png",
			"solid/pieces.tsv", "solid/piece.png",
			"menu/pieces.tsv", "menu/piece.png"
		};
		int gate[2];
		posix_spawn_file_actions_t actions;
		pid_t children[8];
		char *resolved;
		NSArray<NSString *> *entries;

		check(created != NULL, "fixture directory failed");
		root = @(created);
		assets = [root stringByAppendingPathComponent:@"assets/panel"];
		state = [root stringByAppendingPathComponent:@"state"];
		lib = [root stringByAppendingPathComponent:@"runtime.dylib"];
		check([fm createDirectoryAtPath:state
		    withIntermediateDirectories:YES attributes:nil error:nil],
		    "fixture state mkdir failed");
		for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
			put([assets stringByAppendingPathComponent:@(names[i])], "pixels");
		put([root stringByAppendingPathComponent:@"config/panel.json"], "{}");
		check(setenv("MAK4_MENU_CONFIG",
		    [root stringByAppendingPathComponent:@"config/panel.json"].UTF8String,
		    1) == 0, "fixture config failed");

		check(mak4_title_copy_style(root.UTF8String, lib.UTF8String,
		    state.UTF8String, "/config/panel.json", "bar.json",
		    err, sizeof(err)) == 0, err[0] ? err : "copyStyle failed");
		jsonPath = [state stringByAppendingPathComponent:@"bar.json"];
		json = [NSData dataWithContentsOfFile:jsonPath];
		config = [NSJSONSerialization JSONObjectWithData:json options:0 error:nil];
		check([config[@"panelAssets"] isKindOfClass:NSString.class],
		    "cached asset path missing");
		cached = config[@"panelAssets"];
		complete(cached);

		[fm removeItemAtPath:[cached stringByAppendingPathComponent:@"pieces.tsv"] error:nil];
		[fm removeItemAtPath:[cached stringByAppendingPathComponent:@"solid"] error:nil];
		put([cached stringByAppendingPathComponent:@"orphan.png"], "old");
		check(mak4_title_copy_style(root.UTF8String, lib.UTF8String,
		    state.UTF8String, "/config/panel.json", "bar.json",
		    err, sizeof(err)) == 0, err[0] ? err : "repair copyStyle failed");
		complete(cached);
		check(![fm fileExistsAtPath:[cached stringByAppendingPathComponent:@"orphan.png"]],
		    "incomplete cache was retained");

		put([cached stringByAppendingPathComponent:@"piece.png"], "broken");
		check(mak4_title_copy_style(root.UTF8String, lib.UTF8String,
		    state.UTF8String, "/config/panel.json", "bar.json",
		    err, sizeof(err)) == 0, err[0] ? err : "repair broken failed");
		complete(cached);

		[fm removeItemAtPath:[cached stringByAppendingPathComponent:@"pieces.tsv"] error:nil];
		check(pipe(gate) == 0, "publisher pipe failed");
		check(fcntl(gate[0], F_SETFD, FD_CLOEXEC) == 0 &&
		    fcntl(gate[1], F_SETFD, FD_CLOEXEC) == 0,
		    "publisher pipe flags failed");
		check(posix_spawn_file_actions_init(&actions) == 0,
		    "publisher actions failed");
		check(posix_spawn_file_actions_adddup2(&actions, gate[0],
		    STDIN_FILENO) == 0, "publisher input failed");
		resolved = realpath(argv[0], NULL);
		check(resolved != NULL, "fixture executable missing");
		{
			char *args[] = {
				resolved, (char *)"--publish",
				(char *)root.UTF8String,
				(char *)state.UTF8String, NULL
			};
			for (size_t i = 0; i < 8; i++) {
				check(posix_spawn(&children[i], args[0], &actions,
				    NULL, args, environ) == 0,
				    "publisher spawn failed");
			}
		}
		check(posix_spawn_file_actions_destroy(&actions) == 0,
		    "publisher actions cleanup failed");
		close(gate[0]);
		check(write(gate[1], "xxxxxxxx", 8) == 8,
		    "publisher release failed");
		close(gate[1]);
		for (size_t i = 0; i < 8; i++) {
			int status = 0;
			check(waitpid(children[i], &status, 0) == children[i] &&
			    WIFEXITED(status) && WEXITSTATUS(status) == 0,
			    "concurrent artwork publication failed");
		}
		free(resolved);
		complete(cached);

		entries = [fm contentsOfDirectoryAtPath:state error:nil];
		for (NSString *name in entries) {
			NSString *full = [state stringByAppendingPathComponent:name];
			check([full isEqualToString:cached] ||
			    [name isEqualToString:@"bar.json"] ||
			    [full hasPrefix:[cached stringByAppendingString:@".retired."]],
			    "unpublished artwork directory retained");
		}
		[fm removeItemAtPath:root error:nil];
		puts("PASS: real cache builder repairs incomplete artwork and concurrent owners");
	}
	return 0;
}
