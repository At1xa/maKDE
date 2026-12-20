/*
 * Live, with the installed panel on: check the current retirement boundary.
 * WindowServer has no Menubar output, no status-item window is on screen,
 * Control Centre keeps no status window, and its clock is retired.
 * --complete rejects every remaining status window, off screen too: a
 * layer-25 window counts when its owner's own status inventory lists it,
 * since window level alone does not identify a bar producer.
 * Usage: panel-retirement-test LIBEXEC [--complete]
 */
#include "helpers.h"
#include <ApplicationServices/ApplicationServices.h>
#include <ctype.h>
#include <libproc.h>

static int
integer(CFDictionaryRef window, CFStringRef key)
{
	CFNumberRef number = CFDictionaryGetValue(window, key);
	int value = 0;

	if (number)
		CFNumberGetValue(number, kCFNumberIntType, &value);
	return value;
}

static int
named(CFDictionaryRef window, CFStringRef key, const char *name)
{
	CFStringRef value = CFDictionaryGetValue(window, key);
	char text[128];

	return value &&
	       CFStringGetCString(value, text, sizeof(text),
	                          kCFStringEncodingUTF8) &&
	       !strcmp(text, name);
}

static char *
capture_argv(char *const argv[])
{
	int p[2];
	pid_t ch;
	char *text = NULL;
	size_t size = 0, used = 0;
	ssize_t n;

	if (pipe(p) < 0)
		return NULL;
	fflush(NULL);
	ch = fork();
	if (ch < 0) {
		close(p[0]);
		close(p[1]);
		return NULL;
	}
	if (!ch) {
		close(p[0]);
		if (dup2(p[1], STDOUT_FILENO) < 0 ||
		    dup2(p[1], STDERR_FILENO) < 0)
			_exit(127);
		close(p[1]);
		execvp(argv[0], argv);
		_exit(127);
	}
	close(p[1]);
	for (;;) {
		char *next;

		if (used + 4096 + 1 > size) {
			size = size ? size * 2 : 8192;
			if (!(next = realloc(text, size))) {
				free(text);
				close(p[0]);
				test_wait_pid(ch);
				return NULL;
			}
			text = next;
		}
		n = read(p[0], text + used, size - used - 1);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			break;
		used += (size_t)n;
	}
	close(p[0]);
	if (test_wait_pid(ch) != 0 || !text) {
		free(text);
		return NULL;
	}
	text[used] = '\0';
	return text;
}

static int
pid(const char *name)
{
	int bytes, count, i, best = 0;
	pid_t *pids;

	bytes = proc_listpids(PROC_ALL_PIDS, 0, NULL, 0);
	if (bytes <= 0)
		return 0;
	bytes += 64 * (int)sizeof(*pids);
	pids = malloc((size_t)bytes);
	if (!pids)
		return 0;
	count = proc_listpids(PROC_ALL_PIDS, 0, pids, bytes);
	if (count > 0)
		count /= (int)sizeof(*pids);
	else
		count = 0;
	for (i = 0; i < count; i++) {
		char pname[256];
		int p = pids[i];

		if (p <= 0 || (best && p >= best))
			continue;
		memset(pname, 0, sizeof(pname));
		if (proc_name(p, pname, (uint32_t)sizeof(pname)) > 0 &&
		    !strcmp(pname, name))
			best = p;
	}
	free(pids);
	return best;
}

/* The status runtime in Control Centre reports its retired clocks. */
static int
retiredclocks(const char *libexec, int owner)
{
	char binary[1024], owner_s[32];
	char *argv[6] = { binary,  (char *)libexec, "status",
	                  "--pid", owner_s,         NULL };
	const char *field;
	char *output;
	int value = -1;

	snprintf(binary, sizeof(binary), "%s/build/menubar-status", libexec);
	snprintf(owner_s, sizeof(owner_s), "%d", owner);
	if (!(output = capture_argv(argv)))
		return -1;
	if ((field = strstr(output, "retiredClocks=")))
		value = atoi(field + strlen("retiredClocks="));
	free(output);
	return value;
}

struct inspect_entry {
	int owner;
	int incomplete;
	int *windows;
	size_t nwindows;
	size_t cap;
};

struct inspect_cache {
	struct inspect_entry *entries;
	size_t count;
	size_t cap;
};

static void
json_ws(const char **p)
{
	while (**p == ' ' || **p == '\t' || **p == '\n' || **p == '\r')
		(*p)++;
}

static int
json_string(const char **p, char *buf, size_t cap)
{
	size_t used = 0;

	json_ws(p);
	if (**p != '"')
		return 0;
	(*p)++;
	while (**p && **p != '"') {
		char ch = **p;

		if (ch == '\\') {
			(*p)++;
			if (!**p)
				return 0;
			ch = **p;
		}
		if (buf && used + 1 < cap)
			buf[used++] = ch;
		(*p)++;
	}
	if (**p != '"')
		return 0;
	(*p)++;
	if (buf && cap)
		buf[used] = '\0';
	return 1;
}

static int
json_int(const char **p, long *out)
{
	const char *start;
	char *end;
	long val;

	json_ws(p);
	start = *p;
	if (*start == '-')
		start++;
	if (!isdigit((unsigned char)*start))
		return 0;
	errno = 0;
	val = strtol(*p, &end, 10);
	if (errno || end == *p || *end == '.' || *end == 'e' || *end == 'E')
		return 0;
	*p = end;
	*out = val;
	return 1;
}

static int
json_skip(const char **p, int depth)
{
	if (depth > 64)
		return 0;
	json_ws(p);
	if (**p == '"')
		return json_string(p, NULL, 0);
	if (**p == '{') {
		(*p)++;
		json_ws(p);
		if (**p == '}') {
			(*p)++;
			return 1;
		}
		for (;;) {
			if (!json_string(p, NULL, 0))
				return 0;
			json_ws(p);
			if (**p != ':')
				return 0;
			(*p)++;
			if (!json_skip(p, depth + 1))
				return 0;
			json_ws(p);
			if (**p == '}') {
				(*p)++;
				return 1;
			}
			if (**p != ',')
				return 0;
			(*p)++;
		}
	}
	if (**p == '[') {
		(*p)++;
		json_ws(p);
		if (**p == ']') {
			(*p)++;
			return 1;
		}
		for (;;) {
			if (!json_skip(p, depth + 1))
				return 0;
			json_ws(p);
			if (**p == ']') {
				(*p)++;
				return 1;
			}
			if (**p != ',')
				return 0;
			(*p)++;
		}
	}
	if (!strncmp(*p, "true", 4)) {
		*p += 4;
		return 1;
	}
	if (!strncmp(*p, "false", 5)) {
		*p += 5;
		return 1;
	}
	if (!strncmp(*p, "null", 4)) {
		*p += 4;
		return 1;
	}
	if (**p == '-' || isdigit((unsigned char)**p)) {
		if (**p == '-')
			(*p)++;
		if (!isdigit((unsigned char)**p))
			return 0;
		while (isdigit((unsigned char)**p))
			(*p)++;
		if (**p == '.') {
			(*p)++;
			if (!isdigit((unsigned char)**p))
				return 0;
			while (isdigit((unsigned char)**p))
				(*p)++;
		}
		if (**p == 'e' || **p == 'E') {
			(*p)++;
			if (**p == '+' || **p == '-')
				(*p)++;
			if (!isdigit((unsigned char)**p))
				return 0;
			while (isdigit((unsigned char)**p))
				(*p)++;
		}
		return 1;
	}
	return 0;
}

static int
entry_push_window(struct inspect_entry *ent, int wnum)
{
	int *next;
	size_t ncap;

	if (ent->nwindows == ent->cap) {
		ncap = ent->cap ? ent->cap * 2 : 16;
		next = realloc(ent->windows, ncap * sizeof(*next));
		if (!next)
			return 0;
		ent->windows = next;
		ent->cap = ncap;
	}
	ent->windows[ent->nwindows++] = wnum;
	return 1;
}

static int
parse_logical_items(const char **p, struct inspect_entry *ent)
{
	json_ws(p);
	if (**p != '[')
		return 0;
	(*p)++;
	json_ws(p);
	if (**p == ']') {
		(*p)++;
		return 1;
	}
	for (;;) {
		json_ws(p);
		if (**p != '{')
			return 0;
		(*p)++;
		json_ws(p);
		if (**p == '}') {
			(*p)++;
		} else {
			for (;;) {
				char key[64];

				if (!json_string(p, key, sizeof(key)))
					return 0;
				json_ws(p);
				if (**p != ':')
					return 0;
				(*p)++;
				if (!strcmp(key, "window")) {
					long wnum;

					if (!json_int(p, &wnum) ||
					    !entry_push_window(ent, (int)wnum))
						return 0;
				} else if (!json_skip(p, 1)) {
					return 0;
				}
				json_ws(p);
				if (**p == '}') {
					(*p)++;
					break;
				}
				if (**p != ',')
					return 0;
				(*p)++;
			}
		}
		json_ws(p);
		if (**p == ']') {
			(*p)++;
			return 1;
		}
		if (**p != ',')
			return 0;
		(*p)++;
	}
}

static void
parse_inspect_json(const char *text, struct inspect_entry *ent)
{
	const char *p = strchr(text, '{');
	int saw_omitted = 0;

	if (!p) {
		ent->incomplete = 1;
		return;
	}
	p++;
	json_ws(&p);
	if (*p != '}') {
		for (;;) {
			char key[64];

			if (!json_string(&p, key, sizeof(key))) {
				ent->incomplete = 1;
				return;
			}
			json_ws(&p);
			if (*p != ':') {
				ent->incomplete = 1;
				return;
			}
			p++;
			if (!strcmp(key, "omittedLogicalItems")) {
				long omitted;

				if (!json_int(&p, &omitted)) {
					ent->incomplete = 1;
					return;
				}
				saw_omitted = 1;
				if (omitted != 0)
					ent->incomplete = 1;
			} else if (!strcmp(key, "logicalItems")) {
				if (!parse_logical_items(&p, ent)) {
					ent->incomplete = 1;
					return;
				}
			} else if (!json_skip(&p, 0)) {
				ent->incomplete = 1;
				return;
			}
			json_ws(&p);
			if (*p == '}')
				break;
			if (*p != ',') {
				ent->incomplete = 1;
				return;
			}
			p++;
		}
	}
	if (!saw_omitted)
		ent->incomplete = 1;
}

static const struct inspect_entry *
inspect_owner(struct inspect_cache *cache, const char *libexec, int owner)
{
	char binary[1024], owner_s[32];
	char *argv[6] = { binary,  (char *)libexec, "inspect",
	                  "--pid", owner_s,         NULL };
	struct inspect_entry *ent, *next;
	char *text;
	size_t i, ncap;

	for (i = 0; i < cache->count; i++) {
		if (cache->entries[i].owner == owner)
			return &cache->entries[i];
	}
	if (cache->count == cache->cap) {
		ncap = cache->cap ? cache->cap * 2 : 8;
		next = realloc(cache->entries, ncap * sizeof(*next));
		if (!next)
			return NULL;
		cache->entries = next;
		cache->cap = ncap;
	}
	ent = &cache->entries[cache->count++];
	memset(ent, 0, sizeof(*ent));
	ent->owner = owner;
	snprintf(binary, sizeof(binary), "%s/build/menubar-status", libexec);
	snprintf(owner_s, sizeof(owner_s), "%d", owner);
	if (!(text = capture_argv(argv))) {
		ent->incomplete = 1;
		return ent;
	}
	parse_inspect_json(text, ent);
	free(text);
	return ent;
}

static void
inspect_cache_free(struct inspect_cache *cache)
{
	size_t i;

	for (i = 0; i < cache->count; i++)
		free(cache->entries[i].windows);
	free(cache->entries);
}

/*
 * Whether OWNER's status runtime lists window NUMBER among its status items;
 * an incomplete or unreadable inventory counts as listing it.
 */
static int
statuswindow(struct inspect_cache *cache, const char *libexec, int owner,
             int number)
{
	const struct inspect_entry *ent;
	size_t i;

	if (!(ent = inspect_owner(cache, libexec, owner)) || ent->incomplete)
		return 1;
	for (i = 0; i < ent->nwindows; i++) {
		if (ent->windows[i] == number)
			return 1;
	}
	return 0;
}

int
main(int argc, char **argv)
{
	CFArrayRef windows;
	CFDictionaryRef window;
	CFBooleanRef onscreen;
	CFIndex i;
	struct inspect_cache cache = { NULL, 0, 0 };
	int controlcentre, menubaragent, layer, owner, complete, slots = 0;
	int outputs = 0, underbelly = 0, agentbars = 0, shown = 0, kept = 0;

	if (argc < 2 || argc > 3 ||
	    (argc == 3 && strcmp(argv[2], "--complete"))) {
		fputs("usage: panel-retirement-test LIBEXEC [--complete]\n",
		      stderr);
		return 2;
	}
	complete = argc == 3;
	CHECK((controlcentre = pid("ControlCenter")));
	menubaragent = pid("MenuBarAgent");
	windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll,
	                                     kCGNullWindowID);
	CHECK(windows);
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		window = CFArrayGetValueAtIndex(windows, i);
		layer = integer(window, kCGWindowLayer);
		owner = integer(window, kCGWindowOwnerPID);
		onscreen = CFDictionaryGetValue(window, kCGWindowIsOnscreen);
		if (layer == 24 && named(window, kCGWindowName, "Menubar"))
			outputs++;
		if ((named(window, kCGWindowOwnerName, "Window Server") ||
		     named(window, kCGWindowOwnerName, "WindowServer")) &&
		    named(window, kCGWindowName, "underbelly"))
			underbelly++;
		if (menubaragent && layer == 24 && owner == menubaragent)
			agentbars++;
		if (layer == 25 && onscreen && CFBooleanGetValue(onscreen))
			shown++;
		if (layer == 25 && owner == controlcentre)
			kept++;
		if (layer == 25 && complete) {
			int num = integer(window, kCGWindowNumber);
			int status = statuswindow(&cache, argv[1], owner, num);
			int vis = onscreen && CFBooleanGetValue(onscreen);
			slots += status;
			printf("layer25Candidate=%d owner=%d "
			       "onscreen=%d statusWindow=%d\n",
			       num, owner, vis, status);
		}
	}
	CFRelease(windows);
	inspect_cache_free(&cache);
	printf("menubarOutputs=%d underbellyWindows=%d "
	       "menuBarAgentWindows=%d shownStatusWindows=%d "
	       "controlCentreStatusWindows=%d statusWindows=%d\n",
	       outputs, underbelly, agentbars, shown, kept, slots);
	CHECK(outputs == 0 && underbelly == 0 && agentbars == 0 && shown == 0);
	if (complete) {
		CHECK(slots == 0);
		puts("PASS: no menu output or status window in any Space.");
		puts("Producer and restoration checks are still required.");
		return 0;
	}
	CHECK(kept == 0 && retiredclocks(argv[1], controlcentre) == 1);
	puts("PASS: current retirement boundary; no Menubar output, "
	     "no underbelly window, no on-screen status window and no "
	     "Control Centre status window.");
	return 0;
}
