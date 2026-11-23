#define TEST_APPKIT
#include "helpers.h"
#include <spawn.h>

#include "../src/menubar/title-controller.h"

extern char **environ;

static const char *const art_names[] = {
	"pieces.tsv", "piece.png", "solid/pieces.tsv", "solid/piece.png", "menu/pieces.tsv", "menu/piece.png"
};

static void
complete(NSString *cached)
{
	NSData *expected = [@"pixels" dataUsingEncoding:NSUTF8StringEncoding];

	for (size_t i = 0; i < TEST_LEN(art_names); i++)
		REQUIRE([[NSData dataWithContentsOfFile:[cached stringByAppendingPathComponent:@(art_names[i])]]
		    isEqualToData:expected], "cached artwork is incomplete or corrupt");
}

int
main(int argc, char **argv)
{
	if (argc == 4 && !strcmp(argv[1], "--publish")) {
		char token, err[512] = "";
		REQUIRE(read(STDIN_FILENO, &token, 1) == 1, "publisher barrier failed");
		@autoreleasepool {
			NSString *lib = [@(argv[2]) stringByAppendingPathComponent:@"runtime.dylib"];
			if (mak4_title_copy_style(argv[2], lib.UTF8String, argv[3],
			    "/config/panel.json", "bar.json", err, sizeof(err)) != 0) {
				fprintf(stderr, "%s\n", err[0] ? err : "copy failed");
				return 1;
			}
		}
		return 0;
	}
	@autoreleasepool {
		char root_buf[PATH_MAX], err[512] = "";
		NSFileManager *fm = NSFileManager.defaultManager;
		NSString *root, *assets, *state, *lib, *cached;
		NSDictionary *config;
		int gate[2];
		posix_spawn_file_actions_t actions;
		pid_t children[8];
		char *resolved;

		test_mkdtemp(root_buf, sizeof(root_buf), "mak4-style");
		root = @(root_buf);
		assets = [root stringByAppendingPathComponent:@"assets/panel"];
		state = [root stringByAppendingPathComponent:@"state"];
		lib = [root stringByAppendingPathComponent:@"runtime.dylib"];
		test_mkdir_p(state.UTF8String);
		for (size_t i = 0; i < TEST_LEN(art_names); i++)
			test_write_textf(assets.UTF8String, art_names[i], "pixels");
		test_write_textf(root.UTF8String, "config/panel.json", "{}");
		REQUIRE(setenv("MAK4_MENU_CONFIG",
		    [root stringByAppendingPathComponent:@"config/panel.json"].UTF8String, 1) == 0,
		    "fixture config failed");

		REQUIRE(mak4_title_copy_style(root.UTF8String, lib.UTF8String, state.UTF8String,
		    "/config/panel.json", "bar.json", err, sizeof(err)) == 0, err[0] ? err : "copyStyle failed");
		config = [NSJSONSerialization JSONObjectWithData:
		    [NSData dataWithContentsOfFile:[state stringByAppendingPathComponent:@"bar.json"]]
		    options:0 error:nil];
		REQUIRE([config[@"panelAssets"] isKindOfClass:NSString.class], "cached asset path missing");
		cached = config[@"panelAssets"];
		complete(cached);

		[fm removeItemAtPath:[cached stringByAppendingPathComponent:@"pieces.tsv"] error:nil];
		[fm removeItemAtPath:[cached stringByAppendingPathComponent:@"solid"] error:nil];
		test_write_textf(cached.UTF8String, "orphan.png", "old");
		REQUIRE(mak4_title_copy_style(root.UTF8String, lib.UTF8String, state.UTF8String,
		    "/config/panel.json", "bar.json", err, sizeof(err)) == 0, err[0] ? err : "repair copyStyle failed");
		complete(cached);
		REQUIRE(![fm fileExistsAtPath:[cached stringByAppendingPathComponent:@"orphan.png"]],
		    "incomplete cache was retained");

		test_write_textf(cached.UTF8String, "piece.png", "broken");
		REQUIRE(mak4_title_copy_style(root.UTF8String, lib.UTF8String, state.UTF8String,
		    "/config/panel.json", "bar.json", err, sizeof(err)) == 0, err[0] ? err : "repair broken failed");
		complete(cached);

		[fm removeItemAtPath:[cached stringByAppendingPathComponent:@"pieces.tsv"] error:nil];
		REQUIRE(pipe(gate) == 0, "publisher pipe failed");
		REQUIRE(fcntl(gate[0], F_SETFD, FD_CLOEXEC) == 0 && fcntl(gate[1], F_SETFD, FD_CLOEXEC) == 0,
		    "publisher pipe flags failed");
		REQUIRE(posix_spawn_file_actions_init(&actions) == 0 &&
		    posix_spawn_file_actions_adddup2(&actions, gate[0], STDIN_FILENO) == 0,
		    "publisher actions failed");
		resolved = realpath(argv[0], NULL);
		REQUIRE(resolved != NULL, "fixture executable missing");
		{
			char *args[] = {resolved, (char *)"--publish", (char *)root.UTF8String, (char *)state.UTF8String, NULL};
			for (size_t i = 0; i < 8; i++)
				REQUIRE(posix_spawn(&children[i], args[0], &actions, NULL, args, environ) == 0,
				    "publisher spawn failed");
		}
		REQUIRE(posix_spawn_file_actions_destroy(&actions) == 0, "publisher actions cleanup failed");
		close(gate[0]);
		REQUIRE(write(gate[1], "xxxxxxxx", 8) == 8, "publisher release failed");
		close(gate[1]);
		for (size_t i = 0; i < 8; i++)
			REQUIRE(test_wait_pid(children[i]) == 0, "concurrent artwork publication failed");
		free(resolved);
		complete(cached);

		for (NSString *name in [fm contentsOfDirectoryAtPath:state error:nil]) {
			NSString *full = [state stringByAppendingPathComponent:name];
			REQUIRE([full isEqualToString:cached] || [name isEqualToString:@"bar.json"] ||
			    [full hasPrefix:[cached stringByAppendingString:@".retired."]],
			    "unpublished artwork directory retained");
		}
		test_rmtree(root_buf);
		puts("PASS: real cache builder repairs incomplete artwork and concurrent owners");
	}
	return 0;
}
