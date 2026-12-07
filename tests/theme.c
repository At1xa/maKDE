#include "helpers.h"
#define main mak4_main
#include "../src/mak4.c"
#undef main

static int fixture(int argc, char **argv) {
	const char *name = strrchr(argv[0], '/'), *trace = getenv("MAK4_THEME_TRACE");
	FILE *file = fopen(trace, "a");
	char *path, *body;
	int i, result = 0;

	name = name ? name + 1 : argv[0];
	CHECK(file);
	fprintf(file, "%s", name);
	for (i = 1; i < argc; i++) fprintf(file, "\t%s", argv[i]);
	fputc('\n', file);
	CHECK(fclose(file) == 0);
	if (!strcmp(name, "mak4-root")) {
		if (argc == 3) return 0;
		CHECK(argc > 3);
		execv(argv[3], argv + 3);
		return 127;
	}
	if (!strcmp(name, "sysctl")) { puts("2"); return 0; }
	CHECK(argc >= 3);
	if (!strcmp(argv[1], "status")) {
		for (i = 2; i < argc; i++) {
			char *partial = pathf("%s/partial", argv[i]);
			path = pathf("%s/applied", argv[i]);
			printf("%s\t%s\n", file_exists(partial) ? "partial" : file_exists(path) ? "applied" : "none", argv[i]);
			free(partial); free(path);
		}
		return 0;
	}
	if (!strcmp(argv[1], "prepare")) {
		int is_app = !strcmp(name, "appicon-core");
		const char *target = is_app ? argv[2] : argv[5], *image = is_app ? argv[3] : argv[2], *dir = is_app ? argv[4] : argv[3];
		CHECK(argc == 6);
		body = pathf("match\n%s\n%s\n", image, target);
		test_write_textf(dir, "fit.txt", body); free(body);
		body = pathf("shared\tbefore\t%s\nunique-%s\tbefore\tafter\n", strrchr(image, '/') + 1, strrchr(dir, '/') + 1);
		test_write_textf(dir, "manifest.tsv", body); free(body);
		return 0;
	}
	if (!strcmp(argv[1], "forget")) {
		char *text, *save = NULL;
		struct vec lines = {0};
		CHECK(argc >= 4);
		path = pathf("%s/manifest.tsv", argv[2]);
		text = read_text(path);
		CHECK(text);
		for (char *line = strtok_r(text, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
			for (i = 3; i < argc; i++)
				if (!strncmp(line, argv[i], strlen(argv[i])) && line[strlen(argv[i])] == '\t') break;
			if (i == argc) vpush(&lines, line);
		}
		file = fopen(path, "w"); CHECK(file);
		for (size_t j = 0; j < lines.n; j++) fprintf(file, "%s\n", lines.v[j]);
		CHECK(fclose(file) == 0);
		vfree(&lines); free(text); free(path);
		return 0;
	}
	if (!strcmp(argv[1], "expand")) return 0;
	if (!strcmp(argv[1], "apply")) {
		path = pathf("%s/retry", getenv("MAK4_THEME_ROOT"));
		if (file_exists(path)) {
			unlink(path); free(path);
			fputs("ERROR: fixture regenerated cache variant\n", stderr);
			return 1;
		}
		free(path);
		for (i = 2; i < argc; i++) test_write_textf(argv[i], "applied", "1\n");
		return 0;
	}
	if (!strcmp(argv[1], "restore")) {
		for (i = 2; i < argc; i++) { path = pathf("%s/applied", argv[i]); unlink(path); free(path); }
		return 0;
	}
	if (!strcmp(argv[1], "verify") || !strcmp(argv[1], "verify-size")) {
		for (i = 2; i < argc; i++) {
			path = pathf("%s/applied", argv[i]);
			if (!file_exists(path)) result = 1;
			free(path);
		}
		puts(result ? "ERROR: fixture bitmap mismatch" : "PASS: fixture bitmap audit");
		return result;
	}
	if (!strcmp(argv[1], "update-cached")) {
		for (i = 2; i < argc; i++) printf("same\t%s\n", argv[i]);
		return 0;
	}
	if (!strcmp(argv[1], "update")) {
		int had;
		path = pathf("%s/partial", argv[2]);
		had = file_exists(path);
		if (had) unlink(path);
		free(path);
		return had ? 0 : 3;
	}
	CHECK(!strcmp(argv[1], "check-size"));
	return 0;
}

int main(int argc, char **argv) {
	char tmp[PATH_MAX], binary[PATH_MAX], *table, *state, *data_dir, *trace, *app, *body, *path;
	const char *tools[] = {"build/foldericon-core", "build/appicon-core", "build/mak4-root", "bin/sysctl"};

	if (getenv("MAK4_THEME_TRACE") && strcmp(argv[0], getenv("MAK4_THEME_BINARY"))) return fixture(argc, argv);
	argv0 = "theme-test";
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc >= 4 && !strcmp(argv[1], "--run")) { root = argv[2]; return theme_run(root, argv[3], argc - 4, argv + 4); }
	CHECK(realpath(argv[0], binary));
	test_mkdtemp(tmp, sizeof(tmp), "mak4-theme");
	root = tmp;
	data_dir = pathf("%s/data", tmp);
	table = pathf("%s/themes/test.tsv", tmp); state = pathf("%s/backups/test-theme", data_dir);
	trace = pathf("%s/trace", tmp); app = pathf("%s/Example App.app", tmp);
	mkdir_p(app);
	body = pathf("# fixture\nplace\tfolder\tplaces/red\nplace\ttype:test\tplaces/blue\n"
	    "app\t%s\tplaces/blue\napp\t/nonexistent/app\tplaces/red\n", app);
	test_write_text(table, body); free(body);
	test_write_textf(tmp, "assets/icons/places/red/16.png", "red");
	test_write_textf(tmp, "assets/icons/places/blue/16.png", "blue");
	test_symlink_tools(binary, tmp, tools, LEN(tools));
	path = pathf("%s/bin:/usr/bin:/bin:/usr/sbin:/sbin", tmp);
	unsetenv("XDG_DATA_HOME");
	CHECK(!setenv("MAK4_THEME_TRACE", trace, 1) && !setenv("MAK4_THEME_ROOT", tmp, 1) &&
	    !setenv("MAK4_THEME_BINARY", binary, 1) && !setenv("MAK4_ROOT", tmp, 1) &&
	    !setenv("MAK4_DATA_DIR", data_dir, 1) && !setenv("THEME", table, 1) &&
	    !setenv("STATE", state, 1) && !setenv("PATH", path, 1));
	free(path);

	CHECK(setenv("DRY_RUN", "1", 1) == 0);
	CHECK(theme_run(root, "apply", 0, NULL) == 0);
	TEST_EXPECT_TRACE(trace, "\tforget\t"); TEST_REJECT_TRACE(trace, "\tapply\t"); TEST_EXPECT_TRACE(trace, "\tcheck-size\t");
	unsetenv("DRY_RUN");
	test_write_textf(tmp, "retry", "1\n");
	CHECK(theme_run(root, "apply", 0, NULL) == 0);
	TEST_EXPECT_TRACE(trace, "\tupdate-cached\t"); TEST_REJECT_TRACE(trace, "\tverify\t"); TEST_EXPECT_TRACE(trace, "\texpand\t");
	CHECK(theme_run(root, "verify", 0, NULL) == 0);
	test_write_text(trace, "");
	CHECK(theme_run(root, "status", 0, NULL) == 0);
	TEST_EXPECT_TRACE(trace, "\tstatus\t"); TEST_REJECT_TRACE(trace, "\tverify-size\t"); TEST_REJECT_TRACE(trace, "mak4-root");
	CHECK(theme_run(root, "list", 1, (char *[]){"type:test"}) == 0);
	CHECK(theme_run(root, "restore", 1, (char *[]){"type:test"}) == 0);
	CHECK(theme_run(root, "verify", 1, (char *[]){"type:test"}) != 0);
	CHECK(theme_run(root, "status", 1, (char *[]){"type:test"}) != 0);
	CHECK(theme_run(root, "apply", 1, (char *[]){"type:test"}) == 0);
	CHECK(theme_run(root, "restore", 0, NULL) == 0);
	CHECK(theme_run(root, "apply", 0, NULL) == 0);
	CHECK(theme_run(root, "update", 0, NULL) == 0);
	test_write_textf(state, "type-test/partial", "1\n");
	CHECK(theme_run(root, "status", 0, NULL) != 0);
	CHECK(theme_run(root, "verify", 0, NULL) != 0);
	test_write_text(trace, "");
	CHECK(theme_run(root, "apply", 0, NULL) == 0);
	TEST_EXPECT_TRACE(trace, "\tupdate\t"); TEST_EXPECT_TRACE(trace, "\tapply\t");
	CHECK(theme_run(root, "status", 0, NULL) == 0);
	CHECK(theme_run(root, "restore", 0, NULL) == 0);

	CHECK(theme_run(root, "apply", 1, (char *[]){"folder"}) == 0);
	test_write_text(table, "place\tfolder\tplaces/blue\n");
	CHECK(theme_run(root, "apply", 0, NULL) != 0);
	CHECK(theme_run(root, "restore", 0, NULL) == 0);
	CHECK(theme_run(root, "apply", 0, NULL) == 0);
	test_write_textf(tmp, "assets/icons/places/blue/16.png", "new blue artwork");
	CHECK(theme_run(root, "apply", 0, NULL) != 0);
	CHECK(theme_run(root, "restore", 0, NULL) == 0);
	CHECK(theme_run(root, "apply", 0, NULL) == 0);
	CHECK(theme_run(root, "restore", 0, NULL) == 0);
	test_write_textf(data_dir, "backups/foreign/manifest.tsv", "shared\tbefore\tforeign\n");
	test_write_textf(data_dir, "backups/foreign/fit.txt", "match\nforeign image\nfolder\n");
	test_write_textf(data_dir, "backups/foreign/applied", "1\n");
	test_write_text(trace, "");
	CHECK(theme_run(root, "apply", 0, NULL) == 0);
	TEST_REJECT_TRACE(trace, "\tapply\t"); TEST_REJECT_TRACE(trace, "\tprepare\t");

	/* Legacy <root>/backups/foreign also blocks conflicting targets. */
	path = pathf("%s/backups/foreign", data_dir);
	remove_tree(path);
	free(path);
	test_write_textf(tmp, "backups/foreign/manifest.tsv", "shared\tbefore\tforeign\n");
	test_write_textf(tmp, "backups/foreign/fit.txt", "match\nforeign image\nfolder\n");
	test_write_textf(tmp, "backups/foreign/applied", "1\n");
	test_write_text(trace, "");
	CHECK(theme_run(root, "apply", 0, NULL) == 0);
	TEST_REJECT_TRACE(trace, "\tapply\t"); TEST_REJECT_TRACE(trace, "\tprepare\t");
	path = pathf("%s/backups/foreign", tmp);
	remove_tree(path);
	free(path);

	/* Unset STATE defaults to MAK4_DATA_DIR/backups/<theme>-theme, falling back to legacy on restore. */
	unsetenv("STATE");
	CHECK(theme_run(root, "apply", 0, NULL) == 0);
	CHECK(file_exists(path = pathf("%s/backups/test-theme/folder/applied", data_dir)));
	free(path);
	CHECK(theme_run(root, "restore", 0, NULL) == 0);
	path = pathf("%s/backups/test-theme", data_dir);
	remove_tree(path);
	free(path);
	test_write_textf(tmp, "backups/test-theme/folder/manifest.tsv", "shared\tbefore\tred\n");
	test_write_textf(tmp, "backups/test-theme/folder/fit.txt", "match\nred\nfolder\n");
	test_write_textf(tmp, "backups/test-theme/folder/applied", "1\n");
	CHECK(theme_run(root, "status", 0, NULL) == 0);
	CHECK(theme_run(root, "restore", 0, NULL) == 0);
	CHECK(!file_exists(path = pathf("%s/backups/test-theme/folder/applied", tmp)));
	free(path);

	/* mak4_resolve_icon_table: $THEME, root, search_dirs, and default
	 * icons.tsv. */
	{
		char *res, *sdir = pathf("%s/search", tmp);
		const char *sdirs[1];

		sdirs[0] = sdir;
		CHECK(setenv("THEME", "/custom/theme.tsv", 1) == 0);
		res = mak4_resolve_icon_table(tmp, "breeze", sdirs, 1);
		CHECK(res && !strcmp(res, "/custom/theme.tsv"));
		free(res);
		unsetenv("THEME");

		res = mak4_resolve_icon_table(tmp, "missing", sdirs, 1);
		path = pathf("%s/themes/icons.tsv", tmp);
		CHECK(res && !strcmp(res, path));
		free(res);
		free(path);

		test_write_textf(sdir, "themes/breeze.tsv",
		                 "place\tfolder\tred\n");
		res = mak4_resolve_icon_table(tmp, "breeze", sdirs, 1);
		path = pathf("%s/themes/breeze.tsv", sdir);
		CHECK(res && !strcmp(res, path));
		free(res);
		free(path);

		test_write_textf(tmp, "themes/breeze.tsv",
		                 "place\tfolder\tred\n");
		res = mak4_resolve_icon_table(tmp, "breeze", sdirs, 1);
		path = pathf("%s/themes/breeze.tsv", tmp);
		CHECK(res && !strcmp(res, path));
		free(res);
		free(path);
		free(sdir);
	}

	/* Dynamic place host auto resolution and optional user overlay
	 * icons.tsv. */
	{
		char *cfg = pathf("%s/cfg", tmp),
		     *host_tbl = pathf("%s/host.tsv", tmp);
		char *lap =
			pathf("%s/assets/icons/devices/computer-laptop", tmp);
		char *desk = pathf("%s/assets/icons/devices/computer", tmp);
		char *tr;

		mkdir_p(lap);
		mkdir_p(desk);
		test_write_text(host_tbl, "place\thost\tauto\tthis-Mac\n");
		test_write_textf(cfg, "icons.tsv",
		                 "place\t/\tplaces/red\troot-overlay\n");
		CHECK(setenv("THEME", host_tbl, 1) == 0);
		CHECK(setenv("STATE", state, 1) == 0);
		CHECK(setenv("MAK4_CONFIG_DIR", cfg, 1) == 0);
		remove_tree(state);
		test_write_text(trace, "");
		CHECK(theme_run(root, "apply", 0, NULL) == 0);
		tr = read_text(trace);
		CHECK(tr && strstr(tr, "foldericon-core\tprepare\t") &&
		      strstr(tr, "\ttype:com.apple.") &&
		      (strstr(tr, "devices/computer-laptop") ||
		       strstr(tr, "devices/computer")) &&
		      strstr(tr, "\t/\n"));
		free(tr);
		unsetenv("MAK4_CONFIG_DIR");
		free(cfg);
		free(host_tbl);
		free(lap);
		free(desk);
	}

	unsetenv("MAK4_THEME_TRACE");
	remove_tree(tmp);
	free(data_dir); free(table); free(state); free(trace); free(app);
	puts("PASS: native theme preparation, conflicts, retry, audits and restoration");
	return 0;
}
