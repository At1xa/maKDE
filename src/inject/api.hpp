#pragma once
#include <string>
#include <sys/types.h>
#include <stdint.h>
namespace injection {
// Empty command loads only; restore/verify never load a missing runtime.
void forget(pid_t pid);
std::string run(pid_t pid, const std::string &path, const std::string &command = {},
                const std::string &argument = {}, const std::string &token1 = {},
                const std::string &token2 = {}, const std::string &entry = "mak4_buttons_call", bool existingOnly = false);
// Sets *owned before executing; cleanup then owns one target send reference.
std::string runWithRight(pid_t pid, const std::string &path,
                        const std::string &command, const std::string &argument,
                        const std::string &token, const std::string &entry,
                        uint32_t task, uint32_t right, int *owned);
}
