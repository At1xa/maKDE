#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <spawn.h>
#include <sys/stat.h>
#include "helpers.h"

#include "../src/menubar/owner-ctl.h"
#include "../src/objc.h"

extern char **environ;

static const char *const art_names[] = {
	"pieces.tsv",      "piece.png",       "solid/pieces.tsv",
	"solid/piece.png", "menu/pieces.tsv", "menu/piece.png"
};

static void
complete(const char *cached)
{
	size_t i, len;
	char path[PATH_MAX];
	char *buf;

	for (i = 0; i < TEST_LEN(art_names); i++) {
		REQUIRE(snprintf(path, sizeof(path), "%s/%s", cached,
		                 art_names[i]) < (int)sizeof(path),
		        "cached path too long");
		buf = test_read_alloc(path, &len);
		REQUIRE(len == 6 && !memcmp(buf, "pixels", 6),
		        "cached artwork is incomplete or corrupt");
		free(buf);
	}
}

int
main(int argc, char **argv)
{
	void *pool;
	char root[PATH_MAX], assets[PATH_MAX], state[PATH_MAX], lib[PATH_MAX];
	char cfg_path[PATH_MAX], bar_path[PATH_MAX], cached[PATH_MAX];
	char item_path[PATH_MAX], retired_prefix[PATH_MAX], err[512] = "";
	id data, config, cached_obj;
	int gate[2];
	posix_spawn_file_actions_t actions;
	pid_t children[8];
	char *resolved;
	char *args[5];
	DIR *dir;
	struct dirent *ent;
	size_t i;

	if (argc == 4 && !strcmp(argv[1], "--publish")) {
		char token;

		REQUIRE(read(STDIN_FILENO, &token, 1) == 1,
		        "publisher barrier failed");
		pool = objc_autoreleasePoolPush();
		REQUIRE(snprintf(lib, sizeof(lib), "%s/runtime.dylib",
		                 argv[2]) < (int)sizeof(lib),
		        "lib path too long");
		if (mkd_title_copy_style(argv[2], lib, argv[3],
		                          "/config/panel.json", "bar.json",
		                          err, sizeof(err)) != 0) {
			fprintf(stderr, "%s\n", err[0] ? err : "copy failed");
			objc_autoreleasePoolPop(pool);
			return 1;
		}
		objc_autoreleasePoolPop(pool);
		return 0;
	}

	pool = objc_autoreleasePoolPush();
	test_mkdtemp(root, sizeof(root), "mkd-style");
	REQUIRE(snprintf(assets, sizeof(assets), "%s/build/assets/panel",
	                 root) < (int)sizeof(assets),
	        "assets path too long");
	REQUIRE(snprintf(state, sizeof(state), "%s/state", root) <
	                (int)sizeof(state),
	        "state path too long");
	REQUIRE(snprintf(lib, sizeof(lib), "%s/runtime.dylib", root) <
	                (int)sizeof(lib),
	        "lib path too long");
	REQUIRE(snprintf(cfg_path, sizeof(cfg_path), "%s/config/panel.json",
	                 root) < (int)sizeof(cfg_path),
	        "config path too long");
	REQUIRE(snprintf(bar_path, sizeof(bar_path), "%s/bar.json", state) <
	                (int)sizeof(bar_path),
	        "bar path too long");

	test_mkdir_p(state);
	for (i = 0; i < TEST_LEN(art_names); i++)
		test_write_textf(assets, art_names[i], "pixels");
	test_write_textf(root, "config/panel.json", "{}");
	REQUIRE(setenv("MKD_MENU_CONFIG", cfg_path, 1) == 0,
	        "fixture config failed");
	REQUIRE(setenv("MKD_DATA_DIR", "/nonexistent", 1) == 0,
	        "fixture data dir failed");

	REQUIRE(mkd_title_copy_style(root, lib, state, "/config/panel.json",
	                              "bar.json", err, sizeof(err)) == 0,
	        err[0] ? err : "copyStyle failed");
	data = MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id,
	            STR(bar_path));
	config = data ? MSG3(id, CLS("NSJSONSerialization"),
	                     "JSONObjectWithData:options:error:", id, data,
	                     unsigned long, 0UL, id *, NULL) :
	                nil;
	cached_obj = mkd_get(config, "panelAssets");
	REQUIRE(mkd_kind(cached_obj, "NSString"),
	        "cached asset path missing");
	REQUIRE(snprintf(cached, sizeof(cached), "%s",
	                 MSG(const char *, cached_obj, "UTF8String")) <
	                (int)sizeof(cached),
	        "cached path too long");
	complete(cached);

	{
		struct stat before_st, after_st;
		char piece_p[PATH_MAX];

		REQUIRE(snprintf(piece_p, sizeof(piece_p), "%s/pieces.tsv",
		                 cached) < (int)sizeof(piece_p) &&
		                stat(piece_p, &before_st) == 0,
		        "cached pieces.tsv stat failed");
		REQUIRE(mkd_title_copy_style(root, lib, state,
		                              "/config/panel.json", "bar.json",
		                              err, sizeof(err)) == 0,
		        err[0] ? err : "hit copyStyle failed");
		REQUIRE(stat(piece_p, &after_st) == 0 &&
		                before_st.st_ino == after_st.st_ino,
		        "streaming cache check republished matching assets");
		data = MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id,
		            STR(bar_path));
		config = data ? MSG3(id, CLS("NSJSONSerialization"),
		                     "JSONObjectWithData:options:error:", id,
		                     data, unsigned long, 0UL, id *, NULL) :
		                nil;
		cached_obj = mkd_get(config, "panelAssets");
		REQUIRE(mkd_kind(cached_obj, "NSString") &&
		                !strcmp(MSG(const char *, cached_obj,
		                            "UTF8String"),
		                        cached),
		        "streaming cache hit path mismatch");
	}

	snprintf(item_path, sizeof(item_path), "%s/pieces.tsv", cached);
	unlink(item_path);
	snprintf(item_path, sizeof(item_path), "%s/solid", cached);
	test_rmtree(item_path);
	test_write_textf(cached, "orphan.png", "old");
	REQUIRE(mkd_title_copy_style(root, lib, state, "/config/panel.json",
	                              "bar.json", err, sizeof(err)) == 0,
	        err[0] ? err : "repair copyStyle failed");
	complete(cached);
	REQUIRE(test_absentf(cached, "orphan.png"),
	        "incomplete cache was retained");

	test_write_textf(cached, "piece.png", "broken");
	REQUIRE(mkd_title_copy_style(root, lib, state, "/config/panel.json",
	                              "bar.json", err, sizeof(err)) == 0,
	        err[0] ? err : "repair broken failed");
	complete(cached);

	snprintf(item_path, sizeof(item_path), "%s/pieces.tsv", cached);
	unlink(item_path);
	REQUIRE(pipe(gate) == 0, "publisher pipe failed");
	REQUIRE(fcntl(gate[0], F_SETFD, FD_CLOEXEC) == 0 &&
	                fcntl(gate[1], F_SETFD, FD_CLOEXEC) == 0,
	        "publisher pipe flags failed");
	REQUIRE(posix_spawn_file_actions_init(&actions) == 0 &&
	                posix_spawn_file_actions_adddup2(&actions, gate[0],
	                                                 STDIN_FILENO) == 0,
	        "publisher actions failed");
	resolved = realpath(argv[0], NULL);
	REQUIRE(resolved != NULL, "fixture executable missing");
	args[0] = resolved;
	args[1] = "--publish";
	args[2] = root;
	args[3] = state;
	args[4] = NULL;
	for (i = 0; i < 8; i++)
		REQUIRE(posix_spawn(&children[i], args[0], &actions, NULL,
		                    args, environ) == 0,
		        "publisher spawn failed");
	REQUIRE(posix_spawn_file_actions_destroy(&actions) == 0,
	        "publisher actions cleanup failed");
	close(gate[0]);
	REQUIRE(write(gate[1], "xxxxxxxx", 8) == 8,
	        "publisher release failed");
	close(gate[1]);
	for (i = 0; i < 8; i++)
		REQUIRE(test_wait_pid(children[i]) == 0,
		        "concurrent artwork publication failed");
	free(resolved);
	complete(cached);

	snprintf(retired_prefix, sizeof(retired_prefix), "%s.retired.",
	         cached);
	dir = opendir(state);
	REQUIRE(dir != NULL, "state directory unreadable");
	while ((ent = readdir(dir)) != NULL) {
		if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, ".."))
			continue;
		snprintf(item_path, sizeof(item_path), "%s/%s", state,
		         ent->d_name);
		REQUIRE(!strcmp(item_path, cached) ||
		                !strcmp(ent->d_name, "bar.json") ||
		                !strncmp(item_path, retired_prefix,
		                         strlen(retired_prefix)),
		        "unpublished artwork directory retained");
	}
	closedir(dir);

	/* Unified config.json without "panel" falls back to config/panel.json,
	 * and partial "panel" merges over config/panel.json defaults. */
	test_write_textf(root, "config/panel.json",
	                 "{\"integrated\":true,\"thickness\":48}\n");
	test_write_textf(root, "config.json",
	                 "{\"theme\":\"oxygen\",\"windowButtons\":{"
	                 "\"enabled\":true}}\n");
	snprintf(item_path, sizeof(item_path), "%s/config.json", root);
	setenv("MKD_MENU_CONFIG", item_path, 1);
	REQUIRE(mkd_title_copy_style(root, lib, state, "/config/menubar.json",
	                             "bar.json", err, sizeof(err)) == 0,
	        err[0] ? err : "config.json fallback failed");
	data = MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id,
	            STR(bar_path));
	config = data ? MSG3(id, CLS("NSJSONSerialization"),
	                     "JSONObjectWithData:options:error:", id, data,
	                     unsigned long, 0UL, id *, NULL) :
	                nil;
	REQUIRE(mkd_kind(config, "NSDictionary") &&
	                mkd_flag(mkd_get(config, "integrated")),
	        "config.json without panel lost integrated=true");

	test_write_textf(root, "config.json",
	                 "{\"panel\":{\"thickness\":64}}\n");
	REQUIRE(mkd_title_copy_style(root, lib, state, "/config/menubar.json",
	                             "bar.json", err, sizeof(err)) == 0,
	        err[0] ? err : "partial config.json merge failed");
	data = MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id,
	            STR(bar_path));
	config = data ? MSG3(id, CLS("NSJSONSerialization"),
	                     "JSONObjectWithData:options:error:", id, data,
	                     unsigned long, 0UL, id *, NULL) :
	                nil;
	REQUIRE(mkd_kind(config, "NSDictionary") &&
	                mkd_flag(mkd_get(config, "integrated")) &&
	                mkd_int(mkd_get(config, "thickness")) == 64,
	        "partial config.json panel did not merge with defaults");
	unsetenv("MKD_MENU_CONFIG");

	test_rmtree(root);
	puts("PASS: real cache builder repairs incomplete artwork and "
	     "concurrent owners");
	objc_autoreleasePoolPop(pool);
	return 0;
}
