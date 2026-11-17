#include <dirent.h>
#include <errno.h>
#include <libproc.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/proc_info.h>
#include <sys/stat.h>
#include <sys/wait.h>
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

static int
state(const char *directory, int pid, struct mak4_owner *owner)
{
	return mak4_owner_read(directory, "rt", pid, owner);
}

int
main(void)
{
	struct proc_bsdinfo info;
	struct mak4_owner owner;
	char directory[] = "/private/tmp/mak4-owner-record.XXXXXX";
	char path[256], lib[256], birth[512];
	int pid = getpid(), child;
	const char *invalid[] = {"-1.0\n", "+1.0\n", "1.-1\n",
	    "1.1000000\n", "0.0\n", "18446744073709551615.0\n",
	    "18446744073709551616.0\n", "18446744073709.551616\n",
	    "1.0 trailing\n", "1.\n"};
	size_t i;
	DIR *listing;
	struct dirent *entry;
	unsigned files;
	int status;

	CHECK(mkdtemp(directory));
	snprintf(path, sizeof(path), "%s/%d.loaded", directory, pid);
	snprintf(lib, sizeof(lib), "%s/rt-abc.dylib", directory);
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_UNRECORDED);
	CHECK(mak4_owner_unsent(&owner, "restore", 0, 0) == MAK4_OWNER_NATIVE);
	CHECK(proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) ==
	    sizeof(info));
	CHECK(owner.birth == info.pbi_start_tvsec * UINT64_C(1000000) +
	    info.pbi_start_tvusec);
	snprintf(birth, sizeof(birth), "%llu.%llu\n/runtime\n",
	    info.pbi_start_tvsec, info.pbi_start_tvusec);
	write_record(path, birth);
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_LOADED);
	CHECK(!*owner.runtime);
	CHECK(mak4_owner_unsent(&owner, "restore", 0, 0) == MAK4_OWNER_FAIL);
	CHECK(mak4_owner_unsent(&owner, "restore", 1, 0) == MAK4_OWNER_NATIVE);
	CHECK(mak4_owner_unsent(&owner, "set", 0, 1) == MAK4_OWNER_FAIL);
	write_record(lib, "");
	snprintf(birth, sizeof(birth), "%llu.%llu\n%s\n",
	    info.pbi_start_tvsec, info.pbi_start_tvusec, lib);
	write_record(path, birth);
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_LOADED);
	CHECK(!strcmp(owner.runtime, lib));
	CHECK((child = fork()) >= 0);
	if (!child) {
		for (i = 0; i < 100; i++)
			CHECK(!mak4_owner_write(directory, &owner,
			    i % 2 ? lib : "/other-runtime"));
		_exit(0);
	}
	for (i = 0; i < 200; i++)
		CHECK(state(directory, pid, &owner) == MAK4_OWNER_LOADED);
	CHECK(waitpid(child, &status, 0) == child);
	CHECK(WIFEXITED(status) && !WEXITSTATUS(status));
	CHECK(!mak4_owner_write(directory, &owner, lib));
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_LOADED);
	CHECK(!strcmp(owner.runtime, lib));
	CHECK(mak4_owner_write(directory, &owner, "bad\npath") < 0);
	CHECK(errno == EINVAL);
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_LOADED);
	CHECK(!strcmp(owner.runtime, lib));
	CHECK(!mak4_owner_write(directory, &owner, "/other-runtime"));
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_LOADED);
	CHECK(!*owner.runtime);
	for (i = 0; i < sizeof(invalid) / sizeof(*invalid); i++) {
		write_record(path, invalid[i]);
		CHECK(state(directory, pid, &owner) == MAK4_OWNER_INVALID);
	}
	write_record(path, "18446744073709.551615\n/old-runtime\n");
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_STALE);
	write_record(path, "1.0\n/old-runtime\n");
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_STALE);
	CHECK(mak4_owner_unsent(&owner, "set", 0, 0) == MAK4_OWNER_FAIL);
	CHECK(mak4_owner_unsent(&owner, "set", 0, 1) == MAK4_OWNER_FAIL);
	write_record(path, "");
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_INVALID);
	write_record(path, "broken\n");
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_INVALID);
	CHECK(mak4_owner_unsent(&owner, "set", 0, 1) == MAK4_OWNER_FAIL);
	write_record(path, "1.0");
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_INVALID);
	CHECK((child = fork()) >= 0);
	if (!child)
		_exit(0);
	CHECK(mak4_owner_wait_exit(child));
	while (state(directory, child, &owner) != MAK4_OWNER_EXITED)
		usleep(1000);
	CHECK(mak4_owner_unsent(&owner, "set", 0, 0) == MAK4_OWNER_GONE);
	CHECK(waitpid(child, NULL, 0) == child);
	CHECK(mak4_owner_wait_exit(child));
	CHECK(state(directory, child, &owner) == MAK4_OWNER_EXITED);
	CHECK(!unlink(path));
	CHECK(!mkdir(path, 0700));
	owner.pid = pid;
	owner.birth = 1;
	CHECK(mak4_owner_write(directory, &owner, lib) < 0);
	CHECK(!rmdir(path));
	listing = opendir(directory);
	CHECK(listing);
	files = 0;
	while ((entry = readdir(listing)))
		if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, ".."))
			files++;
	CHECK(!closedir(listing));
	CHECK(files == 1);
	CHECK(!unlink(lib));
	CHECK(!rmdir(directory));
	puts("PASS: owner lifetime records, PID reuse, zombies and verdicts");
	return 0;
}
