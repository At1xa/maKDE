#define main mak4_main
#include "../src/mak4.c"
#undef main

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

int
main(int argc, char **argv)
{
	char tmp[] = "/private/tmp/mak4-cli.XXXXXX";
	char *text, *path;
	struct vec a = {0};
	pid_t pid;
	int i;
	struct rusage usage;

	if (argc > 1 && !strcmp(argv[1], "--usage-fixture")) {
		volatile unsigned char *memory = malloc(64 * 1024 * 1024);

		CHECK(memory);
		for (i = 0; i < 64 * 1024 * 1024; i += 4096)
			memory[i] = (unsigned char)i;
		return 23;
	}
	if (argc > 1 && !strcmp(argv[1], "--usage-descendant")) {
		return wait_status(spawn_exec((char *[]){argv[0],
		    "--usage-fixture", NULL}, -1, -1));
	}

	if (argc > 1 && !strcmp(argv[1], "--fixture")) {
		fputs("fixture output\n", stdout);
		fputs("fixture error\n", stderr);
		return 7;
	}
	if (argc == 3 && !strcmp(argv[1], "--version-fixture")) {
		root = argv[2];
		return cmd_version();
	}
	CHECK(mkdtemp(tmp));
	for (i = 0; i < 2; i++) {
		pid = spawn_exec((char *[]){argv[0], i ? "--usage-descendant" :
		    "--usage-fixture", NULL}, -1, -1);
		CHECK(wait_usage(pid, &usage) == 23);
		CHECK(usage.ru_maxrss >= 48 * 1024 * 1024);
	}
	root = tmp;
	dock_state = tmp;
	panel_state = tmp;
	menu_bar_state = tmp;
	overview_state = tmp;
	panel_config = tmp;
	settings = tmp;
	argv0 = "mak4-cli-test";
	CHECK(setenv("MAK4_BUILT", "1", 1) == 0);
	CHECK(capture3((char *[]){argv[0], "--version-fixture", tmp, NULL},
	    0, 0, &text) == 0);
	CHECK(!strcmp(text, "mak4 development checkout\n"));
	free(text);
	path = pathf("%s/.build-receipt", tmp);
	CHECK(write_text(path, "abc") == 0);
	CHECK(capture3((char *[]){argv[0], "--version-fixture", tmp, NULL},
	    0, 0, &text) == 0);
	CHECK(!strcmp(text, "mak4 ba7816bf8f01\n"));
	free(text);
	free(path);

	path = pathf("%s/rejected", tmp);
	for (i = 0; i < 3; i++) {
		pid = fork_checked();
		if (!pid) {
			FILE *error = fopen(path, "w");
			char *parts[] = {"background", i == 0 ? "on" :
			    i == 1 ? "off" : "status"};

			CHECK(error && dup2(fileno(error), STDERR_FILENO) >= 0);
			fclose(error);
			_exit(cmd_group("menu-bar", 2, parts));
		}
		CHECK(wait_status(pid) == 1);
		text = read_text(path);
		CHECK(text && !strcmp(text, "mak4-cli-test: unknown menu-bar part "
		    "'background' (see mak4 --help)\n"));
		free(text);
	}
	free(path);

	for (i = 0; i < 64; i++) {
		vpush_owned(&a, pathf("%d", i));
		CHECK(a.n == (size_t)i + 1);
		CHECK(vargv(&a)[a.n] == NULL);
	}
	CHECK(!strcmp(a.v[63], "63"));
	vfree(&a);
	text = title("finder/folder-previews");
	CHECK(!strcmp(text, "Finder folder previews"));
	free(text);
	text = xml_text("/tmp/A&B/<apps>");
	CHECK(!strcmp(text, "/tmp/A&amp;B/&lt;apps&gt;"));
	free(text);
	text = title("dock/background");
	CHECK(!strcmp(text, "Dock background"));
	free(text);
	text = title("menu-bar");
	CHECK(!strcmp(text, "Menu bar"));
	free(text);

	CHECK(capture3((char *[]){argv[0], "--fixture", NULL}, 1, 0, &text) ==
	      7);
	CHECK(strstr(text, "fixture output\n"));
	CHECK(strstr(text, "fixture error\n"));
	free(text);
	CHECK(capture3((char *[]){argv[0], "--fixture", NULL}, 0, 1, &text) ==
	      7);
	CHECK(!strcmp(text, "fixture output\n"));
	free(text);

	{
		int p[2];
		ssize_t n;
		char buf[8192];
		size_t used = 0;

		CHECK(pipe(p) == 0);
		pid = fork_checked();
		if (!pid) {
			char *args[] = {"mak4", "--help", NULL};

			close(p[0]);
			CHECK(dup2(p[1], STDOUT_FILENO) >= 0);
			close(p[1]);
			_exit(mak4_main(2, args));
		}
		close(p[1]);
		while ((n = read(p[0], buf + used,
		                 sizeof(buf) - 1 - used)) > 0)
			used += (size_t)n;
		close(p[0]);
		buf[used] = '\0';
		CHECK(wait_status(pid) == 0);
		CHECK(strstr(buf, "HALT") != NULL);
		CHECK(strstr(buf, "NATV") != NULL);
		CHECK(strstr(buf, "  overview                   "
		    "Mission Control wallpaper fade runtime\n") != NULL);
		CHECK(strstr(buf, "standalone KDE") != NULL);
		CHECK(strstr(buf, "mak4 menu-bar status\n") != NULL);
		CHECK(strstr(buf, "menu-bar extras") == NULL);
	}

	pid = fork_checked();
	if (!pid) {
		char *args[] = {"mak4", NULL};

		CHECK(setenv("MAK4_ROOT", tmp, 1) == 0);
		silence_stdout();
		_exit(mak4_main(1, args));
	}
	CHECK(wait_status(pid) == 0);
	pid = fork_checked();
	if (!pid) {
		const char *targets[] = {"build/missing"};

		unsetenv("MAK4_BUILT");
		silence_stderr();
		build_targets(targets, LEN(targets));
		_exit(0);
	}
	CHECK(wait_status(pid) != 0);
	remove_tree(tmp);
	puts("PASS: CLI arguments, capture status, labels and icon state");
	return 0;
}
