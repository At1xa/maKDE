#include "helpers.h"
#include <libproc.h>
#include <stdint.h>
#include <sys/proc_info.h>
#include "../src/menubar/owner-record.h"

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
	char directory[PATH_MAX], path[256], lib[256], birth[512];
	int pid = getpid(), child;
	static const char *const invalid[] = {
		"-1.0\n", "+1.0\n", "1.-1\n", "1.1000000\n", "0.0\n",
		"18446744073709551615.0\n", "18446744073709551616.0\n",
		"18446744073709.551616\n", "1.0 trailing\n", "1.\n",
		"", "broken\n", "1.0"
	};
	size_t i;
	DIR *listing;
	struct dirent *entry;
	unsigned files = 0;

	test_mkdtemp(directory, sizeof(directory), "mak4-owner-record");
	snprintf(path, sizeof(path), "%s/%d.loaded", directory, pid);
	snprintf(lib, sizeof(lib), "%s/rt-abc.dylib", directory);
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_UNRECORDED);
	CHECK(mak4_owner_unsent(&owner, "restore", 0, 0) == MAK4_OWNER_NATIVE);
	CHECK(proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) == sizeof(info));
	CHECK(owner.birth == info.pbi_start_tvsec * UINT64_C(1000000) + info.pbi_start_tvusec);
	snprintf(birth, sizeof(birth), "%llu.%llu\n/runtime\n",
	    info.pbi_start_tvsec, info.pbi_start_tvusec);
	test_write_text(path, birth);
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_LOADED && !*owner.runtime);
	CHECK(mak4_owner_unsent(&owner, "restore", 0, 0) == MAK4_OWNER_FAIL);
	CHECK(mak4_owner_unsent(&owner, "restore", 1, 0) == MAK4_OWNER_NATIVE);
	CHECK(mak4_owner_unsent(&owner, "set", 0, 1) == MAK4_OWNER_FAIL);
	test_write_text(lib, "");
	snprintf(birth, sizeof(birth), "%llu.%llu\n%s\n",
	    info.pbi_start_tvsec, info.pbi_start_tvusec, lib);
	test_write_text(path, birth);
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_LOADED && !strcmp(owner.runtime, lib));
	CHECK((child = fork()) >= 0);
	if (!child) {
		for (i = 0; i < 100; i++)
			CHECK(!mak4_owner_write(directory, &owner, i % 2 ? lib : "/other-runtime"));
		_exit(0);
	}
	for (i = 0; i < 200; i++)
		CHECK(state(directory, pid, &owner) == MAK4_OWNER_LOADED);
	CHECK(test_wait_pid(child) == 0);
	CHECK(!mak4_owner_write(directory, &owner, lib));
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_LOADED && !strcmp(owner.runtime, lib));
	CHECK(mak4_owner_write(directory, &owner, "bad\npath") < 0 && errno == EINVAL);
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_LOADED && !strcmp(owner.runtime, lib));
	CHECK(!mak4_owner_write(directory, &owner, "/other-runtime"));
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_LOADED && !*owner.runtime);
	for (i = 0; i < TEST_LEN(invalid); i++) {
		test_write_text(path, invalid[i]);
		CHECK(state(directory, pid, &owner) == MAK4_OWNER_INVALID);
		if (i == 11)
			CHECK(mak4_owner_unsent(&owner, "set", 0, 1) == MAK4_OWNER_FAIL);
	}
	test_write_text(path, "18446744073709.551615\n/old-runtime\n");
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_STALE);
	test_write_text(path, "1.0\n/old-runtime\n");
	CHECK(state(directory, pid, &owner) == MAK4_OWNER_STALE);
	CHECK(mak4_owner_unsent(&owner, "set", 0, 0) == MAK4_OWNER_FAIL);
	CHECK(mak4_owner_unsent(&owner, "set", 0, 1) == MAK4_OWNER_FAIL);
	CHECK((child = fork()) >= 0);
	if (!child) _exit(0);
	CHECK(mak4_owner_wait_exit(child));
	while (state(directory, child, &owner) != MAK4_OWNER_EXITED)
		usleep(1000);
	CHECK(mak4_owner_unsent(&owner, "set", 0, 0) == MAK4_OWNER_GONE);
	CHECK(waitpid(child, NULL, 0) == child && mak4_owner_wait_exit(child));
	CHECK(state(directory, child, &owner) == MAK4_OWNER_EXITED);
	CHECK(!unlink(path) && !mkdir(path, 0700));
	owner.pid = pid;
	owner.birth = 1;
	CHECK(mak4_owner_write(directory, &owner, lib) < 0 && !rmdir(path));
	CHECK((listing = opendir(directory)) != NULL);
	while ((entry = readdir(listing)))
		if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, ".."))
			files++;
	CHECK(!closedir(listing) && files == 1 && !unlink(lib) && !rmdir(directory));
	puts("PASS: owner lifetime records, PID reuse, zombies and verdicts");
	return 0;
}
