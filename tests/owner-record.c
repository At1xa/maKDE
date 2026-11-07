#include <libproc.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/proc_info.h>
#include <unistd.h>

#include "../src/menubar/owner-record.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static void
write_record(const char *path, const char *contents)
{
	FILE *file = fopen(path, "w");

	CHECK(file);
	CHECK(fputs(contents, file) >= 0);
	CHECK(!fclose(file));
}

int
main(void)
{
	struct proc_bsdinfo info;
	char directory[] = "/private/tmp/mak4-owner-record.XXXXXX";
	char path[256], birth[256];
	int pid = getpid();

	CHECK(mkdtemp(directory));
	snprintf(path, sizeof(path), "%s/%d.loaded", directory, pid);
	CHECK(mak4_owner_record(directory, pid) == 0);
	CHECK(proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) ==
	    sizeof(info));
	snprintf(birth, sizeof(birth), "%llu.%llu\n/runtime\n",
	    info.pbi_start_tvsec, info.pbi_start_tvusec);
	write_record(path, birth);
	CHECK(mak4_owner_record(directory, pid) == 1);
	CHECK(!mak4_owner_menu_fallback(directory, pid));
	write_record(path, "1.0\n/old-runtime\n");
	CHECK(mak4_owner_record(directory, pid) == 0);
	write_record(path, "");
	CHECK(mak4_owner_record(directory, pid) < 0);
	write_record(path, "broken\n");
	CHECK(mak4_owner_record(directory, pid) < 0);
	CHECK(!mak4_owner_menu_fallback(directory, pid));
	write_record(path, "1.0");
	CHECK(mak4_owner_record(directory, pid) < 0);
	CHECK(!unlink(path));
	CHECK(!rmdir(directory));
	puts("PASS: owner lifetime records, PID reuse and invalid state");
	return 0;
}
