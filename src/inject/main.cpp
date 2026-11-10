// Native Apple-silicon loader. Never suspends or modifies existing threads.
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach/arm/thread_status.h>
#include <mach-o/dyld_images.h>
#include <dlfcn.h>
#include <ptrauth.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>
#include <map>
#include <mutex>
#include "api.hpp"
#include "launch.h"
#include "reclaim.h"
#include "request.h"
extern "C" const unsigned char mak4_bootstrap[], mak4_worker[], mak4_bootstrap_end[];
using Request = mak4_inject_request;
static_assert(offsetof(Request, lookup) == 80);
static_assert(offsetof(Request, workerPort) == 152);
static_assert(offsetof(Request, reply) == 168);
static_assert(sizeof(Request) == 4264);
static void check(kern_return_t kr, const char *operation) {
    if (kr != KERN_SUCCESS) throw std::runtime_error(std::string(operation) + ": " + mach_error_string(kr));
}
static void read(task_t task, mach_vm_address_t address, void *out, size_t size) {
    mach_vm_size_t actual = 0;
    auto kr = mach_vm_read_overwrite(task, address, size, (mach_vm_address_t)out, &actual);
    if (kr != KERN_SUCCESS) throw std::runtime_error("read target at " + std::to_string(address) + " (" + std::to_string(size) + " bytes): " + mach_error_string(kr));
    if (actual != size) throw std::runtime_error("short target read");
}
static dyld_all_image_infos images(task_t task) {
    task_dyld_info_data_t info{};
    mach_msg_type_number_t count = TASK_DYLD_INFO_COUNT;
    check(task_info(task, TASK_DYLD_INFO, (task_info_t)&info, &count), "TASK_DYLD_INFO");
    if (info.all_image_info_format != TASK_DYLD_ALL_IMAGE_INFO_64 ||
        info.all_image_info_size < offsetof(dyld_all_image_infos, sharedCacheBaseAddress) + sizeof(uintptr_t))
        throw std::runtime_error("unsupported target dyld information");
    dyld_all_image_infos result{};
    read(task, info.all_image_info_addr, &result,
         offsetof(dyld_all_image_infos, sharedCacheBaseAddress) + sizeof(uintptr_t));
    if (result.version < 15) throw std::runtime_error("unsupported dyld version");
    return result;
}
static uint64_t symbol(const char *name, int64_t cacheDelta) {
    void *p = dlsym(RTLD_DEFAULT, name);
    if (!p) throw std::runtime_error(std::string("missing symbol: ") + name);
    return (uint64_t)((int64_t)(uint64_t)ptrauth_strip(p, ptrauth_key_function_pointer) + cacheDelta);
}
static std::string load(task_t task, int64_t cacheDelta, const std::string &path, const std::string &command,
                        const std::string &argument, const std::string &token1, const std::string &token2,
                        const std::string &entry, bool existingOnly,
                        uint32_t offered, int *owned) {
    mach_vm_address_t code = 0, data = 0, stack = 0;
    thread_t thread = MACH_PORT_NULL;
    bool launched = false, safe = false;
    const size_t codeSize = mak4_bootstrap_end - mak4_bootstrap;
    std::vector<char> payload(sizeof(Request));
    auto append = [&](const std::string &value) {
        auto offset = payload.size();
        payload.insert(payload.end(), value.begin(), value.end()); payload.push_back(0);
        return offset;
    };
    auto pathOffset = append(path), commandOffset = append(command), argOffset = append(argument);
    auto token1Offset = append(token1), token2Offset = append(token2), entryOffset = append(entry);
    const size_t dataSize = payload.size();
    constexpr size_t stackSize = 64 * 1024;
    auto cleanup = [&](bool unconfirmed) {
        mak4_inject_memory memory{task,thread,code,data,stack,codeSize,dataSize,stackSize,offered};
        mak4_inject_memory_dispose(&memory,(launched && !safe ? MAK4_INJECT_PENDING : 0) |
                                          (unconfirmed ? MAK4_INJECT_UNCONFIRMED : 0));
        thread = MACH_PORT_NULL;
    };
    if (owned) *owned = 1;
    try {
        check(mach_vm_allocate(task, &code, codeSize, VM_FLAGS_ANYWHERE), "allocate code");
        check(mach_vm_allocate(task, &data, dataSize, VM_FLAGS_ANYWHERE), "allocate request");
        check(mach_vm_allocate(task, &stack, stackSize, VM_FLAGS_ANYWHERE), "allocate stack");
        check(mach_vm_write(task, code, (vm_offset_t)mak4_bootstrap, (mach_msg_type_number_t)codeSize), "write code");
        check(mach_vm_protect(task, code, codeSize, false, VM_PROT_READ | VM_PROT_EXECUTE), "protect code RX");
        Request request{};
        request.create = symbol("pthread_create_from_mach_thread", cacheDelta);
        request.worker = code + (mak4_worker - mak4_bootstrap);
        request.open = symbol("dlopen", cacheDelta); request.path = data + pathOffset;
        request.detach = symbol("pthread_detach", cacheDelta); request.self = symbol("pthread_self", cacheDelta);
        request.lookup = symbol("dlsym", cacheDelta); request.close = symbol("dlclose", cacheDelta);
        // pthread_mach_thread_np returns a borrowed name that can disappear/recycle
        // before the controller checks exit. An owned right keeps that identity stable.
        request.machThread = symbol("mach_thread_self", cacheDelta);
        request.command = command.empty() ? 0 : data + commandOffset;
        request.argument = data + argOffset; request.entry = data + entryOffset;
        request.consume = (token1.empty() && token2.empty()) ? 0 : symbol("sandbox_extension_consume", cacheDelta);
        request.token1 = token1.empty() ? 0 : data + token1Offset;
        request.token2 = token2.empty() ? 0 : data + token2Offset;
        request.mode = existingOnly || command == "verify" || command == "restore" || command == "release";
        memcpy(payload.data(), &request, sizeof(request));
        check(mach_vm_write(task, data, (vm_offset_t)payload.data(), (mach_msg_type_number_t)dataSize), "write request");
        arm_thread_state64_t state{};
        state.__x[0] = data;
        arm_thread_state64_set_sp(state, stack + stackSize - 16);
        auto entry = ptrauth_sign_unauthenticated((void *)code, ptrauth_key_function_pointer, 0);
        arm_thread_state64_set_pc_fptr(state, entry);
        // Convert local signatures using an existing target thread's JOP key.
        // This reads no registers and changes no existing thread state.
        thread_act_array_t targetThreads = nullptr;
        mach_msg_type_number_t targetCount = 0;
        check(task_threads(task, &targetThreads, &targetCount), "target threads");
        arm_thread_state64_t remoteState{};
        mach_msg_type_number_t stateCount = ARM_THREAD_STATE64_COUNT;
        auto conversion = targetCount ? thread_convert_thread_state(targetThreads[0], THREAD_CONVERT_THREAD_STATE_FROM_SELF,
                                          ARM_THREAD_STATE64, (thread_state_t)&state,
                                          ARM_THREAD_STATE64_COUNT, (thread_state_t)&remoteState,
                                          &stateCount) : KERN_FAILURE;
        for (mach_msg_type_number_t i = 0; i < targetCount; ++i) mak4_inject_release_right(mach_task_self(),targetThreads[i]);
        mach_vm_deallocate(mach_task_self(), (mach_vm_address_t)targetThreads, targetCount * sizeof(thread_t));
        check(conversion, "convert target thread state");
        check(thread_create_running(task, ARM_THREAD_STATE64, (thread_state_t)&remoteState,
                                    stateCount, &thread), "start bootstrap");
        launched = true;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        auto pause = std::chrono::microseconds(100);
        while (true) {
            read(task, data, &request, offsetof(Request, reply));
            if (request.started && request.error) { safe = true; throw std::runtime_error("pthread creation failed: " + std::to_string(request.error)); }
            if (request.done) break;
            if (std::chrono::steady_clock::now() >= deadline)
                throw std::runtime_error("load timed out before target worker completion");
            std::this_thread::sleep_for(pause);
            pause = std::min(pause * 2, std::chrono::microseconds(1000));
        }
        safe = mak4_inject_worker_exited(task,request.workerPort,20);
        // done is published only after dlopen and the requested command have
        // completed. Exit proof governs reclamation, not command success.
        // The reclaimer owns the remote worker right when teardown is pending.
        if (safe) mak4_inject_release_right(task,request.workerPort);
        if (request.workerError) throw std::runtime_error("native worker failed at stage " + std::to_string(request.workerError));
        if (!request.handle) throw std::runtime_error("runtime unavailable: " + path);
        read(task, data + offsetof(Request, reply), request.reply, sizeof(request.reply));
        request.reply[sizeof(request.reply) - 1] = 0;
        std::string reply(request.reply);
        cleanup(false);
        return reply;
    } catch (...) { cleanup(true); throw; }
}
static std::mutex taskLock;
static std::map<pid_t, task_t> tasks;
void injection::forget(pid_t pid) {
    std::lock_guard<std::mutex> guard(taskLock);
    auto it = tasks.find(pid);
    if (it != tasks.end()) { mak4_inject_release_right(mach_task_self(),it->second); tasks.erase(it); }
}
static task_t targetTask(pid_t pid) {
    std::lock_guard<std::mutex> guard(taskLock);
    auto it = tasks.find(pid);
    if (it != tasks.end()) {
        mach_port_type_t type = 0;
        if (mach_port_type(mach_task_self(), it->second, &type) == KERN_SUCCESS && (type & MACH_PORT_TYPE_SEND)) return it->second;
        mak4_inject_release_right(mach_task_self(),it->second); tasks.erase(it);
    }
    task_t task = MACH_PORT_NULL;
    check(task_for_pid(mach_task_self(), pid, &task), "task_for_pid (debugger permission and target security policy apply)");
    tasks[pid] = task; return task;
}
static std::string runInternal(pid_t pid, const std::string &path, const std::string &command,
                           const std::string &argument, const std::string &token1, const std::string &token2,
                           const std::string &entry, bool existingOnly, uint32_t offered, int *owned,
                           task_t provided) {
    if (owned) *owned = 0;
    if (pid <= 0 || pid == getpid()) throw std::runtime_error("invalid target PID");
    if (path.empty() || path[0] != '/' || access(path.c_str(), R_OK))
        throw std::runtime_error("dylibs must be readable absolute paths");
    task_t task = MACH_PORT_NULL;
    try {
        task = provided ? provided : targetTask(pid);
        if (provided) {
            pid_t actual=0;
            check(pid_for_task(task,&actual),"offered task identity");
            if(actual!=pid)throw std::runtime_error("offered task identity changed");
        }
        static const auto local = images(mach_task_self());
        auto remote = images(task);
        if (!local.sharedCacheBaseAddress || !remote.sharedCacheBaseAddress ||
            memcmp(local.sharedCacheUUID, remote.sharedCacheUUID, 16))
            throw std::runtime_error("target shared cache differs; refusing local symbol addresses");
        int64_t cacheDelta = (int64_t)(remote.sharedCacheBaseAddress - local.sharedCacheBaseAddress);
        auto reply = load(task, cacheDelta, path, command, argument, token1, token2, entry, existingOnly, offered, owned);
        return reply;
    } catch (...) { if(!provided)injection::forget(pid); throw; }
}
std::string injection::run(pid_t pid, const std::string &path, const std::string &command,
                           const std::string &argument, const std::string &token1, const std::string &token2,
                           const std::string &entry, bool existingOnly) {
    return runInternal(pid,path,command,argument,token1,token2,entry,existingOnly,0,nullptr,MACH_PORT_NULL);
}
std::string injection::runWithRight(pid_t pid, const std::string &path,
                                   const std::string &command, const std::string &argument,
                                   const std::string &token, const std::string &entry,
                                   uint32_t task, uint32_t right, int *owned) {
    if (owned) *owned = 0;
    if (!task || !right || !owned) throw std::runtime_error("offered right requires a task and ownership result");
    return runInternal(pid,path,command,argument,token,"",entry,false,right,owned,task);
}
#ifndef MAK4_INJECT_LIBRARY
int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: mak4-inject PID DYLIB...\n       mak4-inject --launch NAME OLDPID DYLIB...\n"); return 2; }
    // A launching process: caught once its libSystem is initialized, before its main code.
    if (!strcmp(argv[1], "--launch")) {
        if (argc < 5) { fprintf(stderr, "usage: mak4-inject --launch NAME OLDPID DYLIB...\n"); return 2; }
        const char *error = nullptr;
        pid_t pid = mak4_launch_wait(argv[2], (pid_t)atoi(argv[3]), 10000, &error);
        if (pid < 0) { fprintf(stderr, "mak4-inject: %s\n", error); return 1; }
        try {
            for (int i = 4; i < argc; ++i) injection::run(pid, argv[i]);
            printf("%d\n", pid);
            return 0;
        } catch (const std::exception &e) {
            fprintf(stderr, "mak4-inject: %s\n", e.what());
            return 1;
        }
    }
    char *end = nullptr;
    long pid = strtol(argv[1], &end, 10);
    if (!*argv[1] || *end || pid <= 0 || pid > INT32_MAX || pid == getpid()) {
        fprintf(stderr, "mak4-inject: invalid target PID\n"); return 2;
    }
    try {
        for (int i = 2; i < argc; ++i) injection::run((pid_t)pid, argv[i]);
        return 0;
    } catch (const std::exception &e) {
        fprintf(stderr, "mak4-inject: %s\n", e.what());
        return 1;
    }
}
#endif
