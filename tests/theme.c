#define main mak4_main
#include "../src/mak4.c"
#undef main

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

static void
put(const char *path, const char *text)
{
	char *copy = copy_string(path);

	mkdir_p(dirname(copy));
	free(copy);
	CHECK(write_text(path, text) == 0);
}

static int
fixture(int argc, char **argv)
{
	const char *name = strrchr(argv[0], '/');
	const char *trace = getenv("MAK4_THEME_TRACE");
	FILE *file;
	char *path, *text, *body, *line, *save;
	const char *dir, *image, *target;
	struct vec lines = {0};
	int i, j, result = 0;

	name = name ? name + 1 : argv[0];
	file = fopen(trace, "a");
	CHECK(file);
	fprintf(file, "%s", name);
	for (i = 1; i < argc; i++)
		fprintf(file, "\t%s", argv[i]);
	fputc('\n', file);
	CHECK(fclose(file) == 0);
	if (!strcmp(name, "mak4-root")) {
		if (argc == 3)
			return 0;
		CHECK(argc > 3);
		execv(argv[3], argv + 3);
		return 127;
	}
	if (!strcmp(name, "sysctl")) {
		puts("2");
		return 0;
	}
	CHECK(argc >= 3);
	if (!strcmp(argv[1], "status")) {
		for (i = 2; i < argc; i++) {
			char *partial = pathf("%s/partial", argv[i]);

			path = pathf("%s/applied", argv[i]);
			printf("%s\t%s\n",
			       file_exists(partial) ? "partial"
			       : file_exists(path)  ? "applied"
			                            : "none",
			       argv[i]);
			free(partial);
			free(path);
		}
		return 0;
	}
	if (!strcmp(argv[1], "prepare")) {
		CHECK(argc == 6);
		if (!strcmp(name, "appicon-core")) {
			target = argv[2];
			image = argv[3];
			dir = argv[4];
		} else {
			image = argv[2];
			dir = argv[3];
			target = argv[5];
		}
		path = pathf("%s/fit.txt", dir);
		body = pathf("match\n%s\n%s\n", image, target);
		put(path, body);
		free(path);
		free(body);
		path = pathf("%s/manifest.tsv", dir);
		body = pathf("shared\tbefore\t%s\nunique-%s\tbefore\tafter\n",
		             strrchr(image, '/') + 1, strrchr(dir, '/') + 1);
		put(path, body);
		free(path);
		free(body);
		return 0;
	}
	if (!strcmp(argv[1], "forget")) {
		CHECK(argc >= 4);
		path = pathf("%s/manifest.tsv", argv[2]);
		text = read_text(path);
		CHECK(text);
		save = NULL;
		for (line = strtok_r(text, "\n", &save); line;
		     line = strtok_r(NULL, "\n", &save)) {
			for (i = 3; i < argc; i++)
				if (!strncmp(line, argv[i], strlen(argv[i])) &&
				    line[strlen(argv[i])] == '\t')
					break;
			if (i == argc)
				vpush(&lines, line);
		}
		file = fopen(path, "w");
		CHECK(file);
		for (j = 0; j < (int)lines.n; j++)
			fprintf(file, "%s\n", lines.v[j]);
		CHECK(fclose(file) == 0);
		vfree(&lines);
		free(text);
		free(path);
		return 0;
	}
	if (!strcmp(argv[1], "expand"))
		return 0;
	if (!strcmp(argv[1], "apply")) {
		path = pathf("%s/retry", getenv("MAK4_THEME_ROOT"));
		if (file_exists(path)) {
			unlink(path);
			free(path);
			fputs("ERROR: fixture regenerated cache variant\n",
			      stderr);
			return 1;
		}
		free(path);
		for (i = 2; i < argc; i++) {
			path = pathf("%s/applied", argv[i]);
			put(path, "1\n");
			free(path);
		}
		return 0;
	}
	if (!strcmp(argv[1], "restore")) {
		for (i = 2; i < argc; i++) {
			path = pathf("%s/applied", argv[i]);
			unlink(path);
			free(path);
		}
		return 0;
	}
	if (!strcmp(argv[1], "verify") || !strcmp(argv[1], "verify-size")) {
		for (i = 2; i < argc; i++) {
			path = pathf("%s/applied", argv[i]);
			if (!file_exists(path))
				result = 1;
			free(path);
		}
		puts(result ? "ERROR: fixture bitmap mismatch"
		            : "PASS: fixture bitmap audit");
		return result;
	}
	if (!strcmp(argv[1], "update-cached")) {
		for (i = 2; i < argc; i++)
			printf("same\t%s\n", argv[i]);
		return 0;
	}
	if (!strcmp(argv[1], "update")) {
		path = pathf("%s/partial", argv[2]);
		if (file_exists(path)) {
			unlink(path);
			free(path);
			return 0;
		}
		free(path);
		return 3;
	}
	CHECK(!strcmp(argv[1], "check-size"));
	return 0;
}

static void
link_tool(const char *binary, const char *path)
{
	char *copy = copy_string(path);

	mkdir_p(dirname(copy));
	free(copy);
	CHECK(symlink(binary, path) == 0);
}

int
main(int argc, char **argv)
{
	char tmp[] = "/private/tmp/mak4-theme.XXXXXX";
	char binary[PATH_MAX];
	const char *tools[] = {"build/foldericon-core", "build/appicon-core",
	                       "build/mak4-root", "bin/sysctl"};
	char *table, *state, *trace, *path, *body, *text, *app;
	size_t i;

	if (getenv("MAK4_THEME_TRACE") &&
	    strcmp(argv[0], getenv("MAK4_THEME_BINARY")))
		return fixture(argc, argv);
	argv0 = "theme-test";
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc >= 4 && !strcmp(argv[1], "--run")) {
		root = argv[2];
		return theme_run(root, argv[3], argc - 4, argv + 4);
	}
	CHECK(realpath(argv[0], binary));
	CHECK(mkdtemp(tmp));
	root = tmp;
	table = pathf("%s/themes/test.tsv", tmp);
	state = pathf("%s/backups/test-theme", tmp);
	trace = pathf("%s/trace", tmp);
	app = pathf("%s/Example App.app", tmp);
	mkdir_p(app);
	body = pathf("# fixture\nplace\tfolder\tplaces/red\n"
	             "place\ttype:test\tplaces/blue\napp\t%s\tplaces/blue\n"
	             "app\t/nonexistent/app\tplaces/red\n",
	             app);
	put(table, body);
	free(body);
	path = pathf("%s/assets/icons/places/red/16.png", tmp);
	put(path, "red");
	free(path);
	path = pathf("%s/assets/icons/places/blue/16.png", tmp);
	put(path, "blue");
	free(path);
	path = pathf("%s/.installed", tmp);
	put(path, "test\n");
	free(path);
	for (i = 0; i < LEN(tools); i++) {
		path = pathf("%s/%s", tmp, tools[i]);
		link_tool(binary, path);
		free(path);
	}
	CHECK(setenv("MAK4_THEME_TRACE", trace, 1) == 0);
	CHECK(setenv("MAK4_THEME_ROOT", tmp, 1) == 0);
	CHECK(setenv("MAK4_THEME_BINARY", binary, 1) == 0);
	CHECK(setenv("MAK4_ROOT", tmp, 1) == 0);
	CHECK(setenv("MAK4_BUILT", "1", 1) == 0);
	CHECK(setenv("THEME", table, 1) == 0);
	CHECK(setenv("STATE", state, 1) == 0);
	path = pathf("%s/bin:/usr/bin:/bin:/usr/sbin:/sbin", tmp);
	CHECK(setenv("PATH", path, 1) == 0);
	free(path);

	CHECK(setenv("DRY_RUN", "1", 1) == 0);
	CHECK(theme_run(root, "apply", 0, NULL) == 0);
	text = read_text(trace);
	CHECK(text && strstr(text, "\tforget\t"));
	CHECK(!strstr(text, "\tapply\t"));
	CHECK(strstr(text, "\tcheck-size\t"));
	free(text);
	unsetenv("DRY_RUN");
	path = pathf("%s/retry", tmp);
	put(path, "1\n");
	free(path);
	CHECK(theme_run(root, "apply", 0, NULL) == 0);
	text = read_text(trace);
	CHECK(text && strstr(text, "\tupdate-cached\t"));
	CHECK(!strstr(text, "\tverify\t")); /* apply checks before writing */
	CHECK(strstr(text, "\texpand\t")); /* plain replacements to clone */
	free(text);
	CHECK(theme_run(root, "verify", 0, NULL) == 0);
	put(trace, "");
	CHECK(theme_run(root, "status", 0, NULL) == 0);
	text = read_text(trace);
	CHECK(text && strstr(text, "\tstatus\t"));
	CHECK(!strstr(text, "\tverify-size\t"));
	CHECK(!strstr(text, "mak4-root"));
	free(text);
	CHECK(theme_run(root, "list", 1, (char *[]){"type:test"}) == 0);
	CHECK(theme_run(root, "restore", 1, (char *[]){"type:test"}) == 0);
	CHECK(theme_run(root, "verify", 1, (char *[]){"type:test"}) != 0);
	CHECK(theme_run(root, "status", 1, (char *[]){"type:test"}) != 0);
	CHECK(theme_run(root, "apply", 1, (char *[]){"type:test"}) == 0);
	CHECK(theme_run(root, "restore", 0, NULL) == 0);
	CHECK(theme_run(root, "apply", 0, NULL) == 0);
	CHECK(theme_run(root, "update", 0, NULL) == 0);
	path = pathf("%s/type-test/partial", state);
	put(path, "1\n");
	free(path);
	CHECK(theme_run(root, "status", 0, NULL) != 0);
	CHECK(theme_run(root, "verify", 0, NULL) != 0);
	put(trace, "");
	CHECK(theme_run(root, "apply", 0, NULL) == 0);
	text = read_text(trace);
	CHECK(text && strstr(text, "\tupdate\t") && strstr(text, "\tapply\t"));
	free(text);
	CHECK(theme_run(root, "status", 0, NULL) == 0);
	CHECK(theme_run(root, "restore", 0, NULL) == 0);

	CHECK(theme_run(root, "apply", 1, (char *[]){"folder"}) == 0);
	put(table, "place\tfolder\tplaces/blue\n");
	CHECK(theme_run(root, "apply", 0, NULL) != 0);
	CHECK(theme_run(root, "restore", 0, NULL) == 0);
	CHECK(theme_run(root, "apply", 0, NULL) == 0);
	path = pathf("%s/assets/icons/places/blue/16.png", tmp);
	put(path, "new blue artwork");
	free(path);
	CHECK(theme_run(root, "apply", 0, NULL) != 0);
	CHECK(theme_run(root, "restore", 0, NULL) == 0);
	CHECK(theme_run(root, "apply", 0, NULL) == 0);
	CHECK(theme_run(root, "restore", 0, NULL) == 0);
	path = pathf("%s/backups/foreign/manifest.tsv", tmp);
	put(path, "shared\tbefore\tforeign\n");
	free(path);
	path = pathf("%s/backups/foreign/fit.txt", tmp);
	put(path, "match\nforeign image\nfolder\n");
	free(path);
	path = pathf("%s/backups/foreign/applied", tmp);
	put(path, "1\n");
	free(path);
	put(trace, "");
	CHECK(theme_run(root, "apply", 0, NULL) == 0);
	text = read_text(trace);
	CHECK(text && !strstr(text, "\tapply\t"));
	CHECK(!strstr(text, "\tprepare\t"));
	free(text);

	unsetenv("MAK4_THEME_TRACE");
	remove_tree(tmp);
	free(table);
	free(state);
	free(trace);
	free(app);
	puts("PASS: native theme preparation, conflicts, retry, audits and "
	     "restoration");
	return 0;
}
