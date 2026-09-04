/* Every module has unique names and generated artwork at both sizes. */
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "../src/menubar/module-icons.h"

#define CHECK(e) do { if (!(e)) { printf("%s:%d: failed %s\n", __FILE__, \
    __LINE__, #e); return 1; } } while (0)

int
main(int argc, char *argv[])
{
	char path[PATH_MAX];
	size_t i, j;

	CHECK(argc == 2);
	for (i = 0; i < NMODULEICONS; i++) {
		for (j = 0; j < i; j++) {
			CHECK(strcmp(module_icons[i].name, module_icons[j].name));
			CHECK(strcmp(module_icons[i].autosave,
			    module_icons[j].autosave));
		}
		snprintf(path, sizeof(path), "%s/%s/22.png", argv[1],
		    module_icons[i].icon);
		CHECK(!access(path, R_OK));
		snprintf(path, sizeof(path), "%s/%s/44.png", argv[1],
		    module_icons[i].icon);
		CHECK(!access(path, R_OK));
	}
	puts("PASS: module icons are unique and have 22 and 44 px artwork");
	return 0;
}
