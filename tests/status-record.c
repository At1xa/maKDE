#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/panel/status-record.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

int
main(void)
{
	char path[] = "/private/tmp/mak4-status-record.XXXXXX";
	char data[80] = {0};
	FILE *file;
	int fd;

	CHECK(mak4_status_owner_birth(getpid()) != 0);
	CHECK((fd = mkstemp(path)) >= 0);
	CHECK((file = fdopen(fd, "w+")) != NULL);
	CHECK(fputs("42\n142\n42\n7\n42", file) >= 0);
	CHECK(fflush(file) == 0);
	CHECK(mak4_status_record_forget(path, 42) == 0);
	rewind(file);
	CHECK(fread(data, 1, sizeof(data), file) == 6);
	CHECK(!strcmp(data, "142\n7\n"));
	CHECK(mak4_status_record_forget(path, 999) == 0);
	CHECK(mak4_status_record_forget(path, 142) == 0);
	CHECK(mak4_status_record_forget(path, 7) == 0);
	CHECK(mak4_status_record_forget(path, 7) == 0);
	fclose(file);
	CHECK(unlink(path) == 0);
	CHECK(mak4_status_record_forget(path, 42) == 0);
	CHECK(mak4_status_record_add(path, 42) == 0);
	CHECK(mak4_status_record_add(path, 7) == 0);
	CHECK(mak4_status_record_add(path, 0) != 0);
	CHECK((file = fopen(path, "r")) != NULL);
	memset(data, 0, sizeof(data));
	CHECK(fread(data, 1, sizeof(data), file) == 5);
	CHECK(!strcmp(data, "42\n7\n"));
	fclose(file);
	CHECK(unlink(path) == 0);
	puts("PASS: status record removes exited PIDs and preserves peers");
	return 0;
}
