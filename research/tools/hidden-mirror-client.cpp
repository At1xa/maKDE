#include "../../src/inject/api.hpp"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <exception>

int
main(int argc, char **argv)
{
	char *end;
	long pid;

	if (argc != 4) {
		fputs("usage: hidden-mirror-client PID LIBRARY client|system|status\n", stderr);
		return 2;
	}
	errno = 0;
	pid = strtol(argv[1], &end, 10);
	if (errno || *end || pid <= 0 || pid > 0x7fffffff)
		return 2;
	try {
		auto reply = injection::run((pid_t)pid, argv[2], argv[3], "", "", "", "mak4_hidden_mirror_call");
		fputs(reply.c_str(), stdout);
	} catch (const std::exception &e) {
		fprintf(stderr, "hidden-mirror-client: %s\n", e.what());
		return 1;
	}
	return 0;
}
