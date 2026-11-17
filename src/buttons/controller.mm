// Native app-wide controller. No shell subprocess per app, and no idle polling.
#import <AppKit/AppKit.h>
#include <CommonCrypto/CommonDigest.h>
#include "../inject/api.hpp"
#include <cerrno>
#include <notify.h>
#include <climits>
#include <cstdint>
#include "../menubar/owner-record.h"
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <vector>
#include <string>
extern "C" char *sandbox_extension_issue_file(const char *, const char *, unsigned);
namespace fs = std::filesystem;
static std::string library, assets, state, libraryToken, assetsToken;
static dispatch_queue_t workQueue;
static std::mutex tokenLock;
static std::string token(const std::string &path) {
    char *value = sandbox_extension_issue_file("com.apple.app-sandbox.read", path.c_str(), 0);
    if (!value) throw std::runtime_error("cannot issue sandbox read extension");
    std::string result(value); free(value); return result;
}
static std::string portCall(pid_t pid, const std::string &command) {
    auto name = "org.mak4." + fs::path(library).stem().string() + "." + std::to_string(pid);
    CFStringRef n = CFStringCreateWithCString(nullptr, name.c_str(), kCFStringEncodingUTF8);
    CFMessagePortRef port = CFMessagePortCreateRemote(nullptr, n); CFRelease(n);
    if (!port) return {};
    std::string request = command; request.push_back(0);
    if (command == "set") { request += assets; request.push_back(0); }
    CFDataRef data = CFDataCreate(nullptr, (const UInt8 *)request.data(), request.size()), reply = nullptr;
    auto rc = CFMessagePortSendRequest(port, 0, data, 0.5, 2, kCFRunLoopDefaultMode, &reply);
    CFRelease(data); CFRelease(port);
    if (rc != kCFMessagePortSuccess || !reply || CFDataGetLength(reply) < 1) {
        if (reply) CFRelease(reply);
        throw std::runtime_error("loaded app did not answer its command port");
    }
    const auto *bytes = CFDataGetBytePtr(reply);
    std::string result((const char *)bytes + 1, CFDataGetLength(reply) - 1);
    CFRelease(reply); return result;
}
#ifndef MAK4_BUTTONS_OWNER_EXITED
// Whether the owner quit: a terminated app closes its ports before it exits,
// so a failed command waits up to a second for the exit.
static bool ownerExited(pid_t pid) { return mak4_owner_wait_exit(pid); }
#endif
static bool apply(pid_t pid, const std::string &name, const std::string &command, std::string *report = nullptr) {
    if (pid == getpid()) return true;
    auto begin = std::chrono::steady_clock::now();
    try {
        std::string reply = portCall(pid, command);
        if (reply.empty()) {
            // The native worker first tries RTLD_NOLOAD and consumes extensions
            // only for a new image. Supplying them for every initial load also
            // handles sandboxed apps without an expensive signing-info query.
            if (command == "set") {
                std::lock_guard<std::mutex> guard(tokenLock);
                if (libraryToken.empty()) {
                    auto runtimeToken=token(state), artworkToken=token(assets);
                    libraryToken=std::move(runtimeToken);assetsToken=std::move(artworkToken);
                }
            }
            reply = injection::run(pid, library, command, command == "set" ? assets : "",
                                   command == "set" ? libraryToken : "", command == "set" ? assetsToken : "");
        }
        auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        char line[1024]; snprintf(line, sizeof line, "%s [%d] %.3f ms: %s", name.c_str(), pid, ms, reply.c_str());
        if (report) *report += line; else { fputs(line, stdout); fflush(stdout); }
        return reply.rfind("PASS:", 0) == 0;
    } catch (const std::exception &e) {
        if (command == "restore" && std::string(e.what()).rfind("runtime unavailable:", 0) == 0) {
            auto line = name + " [" + std::to_string(pid) + "]: PASS: already using macOS buttons.\n";
            if (report) *report += line; else fputs(line.c_str(), stdout); return true;
        }
        // An app that quit meanwhile, such as a relaunched Finder, needs nothing;
        // the watcher loads its successor.
        if (ownerExited(pid)) {
            auto line = name + " [" + std::to_string(pid) + "]: PASS: exited before the runtime command.\n";
            if (report) *report += line; else fputs(line.c_str(), stdout); return true;
        }
        auto line = name + " [" + std::to_string(pid) + "]: " + e.what() + "\n";
        if (report) *report += line; else fputs(line.c_str(), stderr); return false;
    }
}
static void prepare(const std::string &root) {
    assets = root + "/assets/buttons";
    state = std::string(NSTemporaryDirectory().UTF8String) + "mak4/global-buttons";
    fs::create_directories(state);
    NSData *data = [NSData dataWithContentsOfFile:[NSString stringWithUTF8String:(root + "/build/window-buttons.dylib").c_str()]];
    if (!data) throw std::runtime_error("window-buttons.dylib is missing; run make");
    unsigned char digest[CC_SHA256_DIGEST_LENGTH]; CC_SHA256(data.bytes, (CC_LONG)data.length, digest);
    char hex[65]; for (unsigned i = 0; i < sizeof digest; ++i) snprintf(hex + i * 2, 3, "%02x", digest[i]);
    library = state + "/window-buttons-global-" + hex + ".dylib";
    if (!fs::exists(library)) fs::copy_file(root + "/build/window-buttons.dylib", library);
}
static unsigned applyAll(const std::vector<NSRunningApplication *> &apps,const std::string &command,std::string *report=nullptr) {
    std::vector<std::string> replies(apps.size());
    std::vector<unsigned char> failures(apps.size());
    auto *output=replies.data();auto *failed=failures.data();
    dispatch_apply(apps.size(),dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^(size_t i){
        @autoreleasepool {
            NSRunningApplication *app=apps[i];
            failed[i]=!apply(app.processIdentifier,app.localizedName.UTF8String ?: "App",command,&output[i]);
        }
    });
    unsigned count=0;
    for(size_t i=0;i<apps.size();++i){
        count+=failures[i];
        if(report)*report+=replies[i];else fputs(replies[i].c_str(),failures[i]?stderr:stdout);
    }
    if(!report)fflush(stdout);
    return count;
}
static bool eligible(NSRunningApplication *app) {
    if (app.terminated || app.processIdentifier == getpid() || app.activationPolicy == NSApplicationActivationPolicyProhibited) return false;
    if (app.activationPolicy == NSApplicationActivationPolicyRegular) return true;
    // Accessory user apps can own windows. Avoid loading artwork into macOS's
    // internal menu/notification agents, which have no standard window buttons.
    NSString *path = app.bundleURL.path;
    return [path.pathExtension isEqualToString:@"app"] && ![path hasPrefix:@"/System/Library/"] &&
           ![path hasPrefix:@"/System/Cryptexes/"] && ![path hasPrefix:@"/usr/"];
}
// CLI and watcher requests use the same eligibility and name matching rules.
static std::vector<NSRunningApplication *> matchingApps(const std::vector<std::string> &names) {
    std::vector<NSRunningApplication *> result;
    for (NSRunningApplication *app in NSWorkspace.sharedWorkspace.runningApplications) {
        if (!eligible(app)) continue;
        bool match = names.empty();
        for (const auto &value : names) {
            NSString *name = [NSString stringWithUTF8String:value.c_str()];
            if ([app.localizedName isEqualToString:name] || [app.executableURL.lastPathComponent isEqualToString:name]) { match = true; break; }
        }
        if (match) result.push_back(app);
    }
    return result;
}
static const char *runtimeCommand(const std::string &verb) {
    return verb == "on" ? "set" : verb == "off" ? "restore" : "verify";
}
static CFDataRef serviceReceive(CFMessagePortRef, SInt32, CFDataRef data, void *) {
    auto bytes = (const char *)CFDataGetBytePtr(data);
    size_t length = CFDataGetLength(data);
    if (!length || length > 32768 || bytes[length - 1]) return nullptr;
    std::vector<std::string> args;
    for (size_t offset = 0; offset < length;) {
        size_t n = strnlen(bytes + offset, length - offset);
        args.emplace_back(bytes + offset, n); offset += n + 1;
    }
    if (args.size() == 1 && args[0] == "ping") return CFDataCreate(nullptr, (const UInt8 *)"", 1);
    if (args.empty() || (args[0] != "on" && args[0] != "off" && args[0] != "status")) return nullptr;
    __block unsigned failed = 0, count = 0;
    __block std::string report;
    dispatch_sync(workQueue, ^{
        @autoreleasepool {
            auto command = runtimeCommand(args[0]);
            std::vector<std::string> names(args.begin() + 1, args.end());
            auto apps=matchingApps(names);count=(unsigned)apps.size();failed=applyAll(apps,command,&report);
        }
    });
    report += std::to_string(count) + " apps checked, " + std::to_string(failed) + " unavailable.\n";
    std::string response(1, failed || !count ? 1 : 0); response += report;
    return CFDataCreate(nullptr, (const UInt8 *)response.data(), response.size());
}
@interface ButtonWatcher : NSObject
@end
@implementation ButtonWatcher
- (void)observeValueForKeyPath:(NSString *)key ofObject:(id)object change:(NSDictionary *)change context:(void *)context {
    (void)key; (void)object; (void)change; (void)context;
    // KVO includes accessory apps; launch notifications alone omit LSUIElement apps.
    static std::map<pid_t, bool> seen;
    std::map<pid_t, bool> current;
    for (NSRunningApplication *app in NSWorkspace.sharedWorkspace.runningApplications) {
        if (!eligible(app)) continue;
        pid_t pid = app.processIdentifier; current[pid] = true;
        if (!seen.count(pid)) {
            NSString *name = app.localizedName ?: @"App";
            dispatch_async(workQueue, ^{
                @autoreleasepool { apply(pid, name.UTF8String, "set"); }
            });
        }
    }
    for (auto &[pid, ignored] : seen) {
        (void)ignored;
        if (!current.count(pid)) { pid_t exited = pid; dispatch_async(workQueue, ^{ injection::forget(exited); }); }
    }
    seen = std::move(current);
}
@end
int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc < 3) { fprintf(stderr, "usage: window-buttons ROOT on|off|status|watch [--pid PID | APP...]\n"); return 2; }
        try {
            @autoreleasepool { prepare(argv[1]); }
            std::string verb = argv[2];
            std::string command = runtimeCommand(verb);
            if (verb == "watch") {
                workQueue = dispatch_queue_create("org.mak4.windowbuttons.work", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
                NSString *serviceName = [NSString stringWithFormat:@"org.mak4.windowbuttons.%u", getuid()];
                CFMessagePortRef service = CFMessagePortCreateLocal(nullptr, (__bridge CFStringRef)serviceName, serviceReceive, nullptr, nullptr);
                if (!service) throw std::runtime_error("window-button watcher is already running");
                CFRunLoopSourceRef source = CFMessagePortCreateRunLoopSource(nullptr, service, 0);
                CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes); CFRelease(source);
                ButtonWatcher *watcher = [ButtonWatcher new];
                [NSWorkspace.sharedWorkspace addObserver:watcher forKeyPath:@"runningApplications" options:NSKeyValueObservingOptionInitial context:nullptr];
                // Ready after the initial pass: mak4 waits for this post, and
                // the state (our pid) covers a post made before it registered.
                // notifyd keeps the state only while a token holds the name,
                // so the token lives as long as the watcher.
                {
                    const char *ready = [serviceName stringByAppendingString:@".ready"].UTF8String;
                    int token;
                    if (notify_register_check(ready, &token) == NOTIFY_STATUS_OK)
                        notify_set_state(token, (uint64_t)getpid());
                    notify_post(ready);
                }
                fprintf(stdout, "Watching GUI app launches; idle work is event driven.\n"); fflush(stdout);
                [NSRunLoop.currentRunLoop run]; return 0;
            }
            if (verb != "on" && verb != "off" && verb != "status") throw std::runtime_error("unknown windowbuttons command");
            if (argc == 5 && !strcmp(argv[3], "--pid")) {
                char *end = nullptr; long pid = strtol(argv[4], &end, 10);
                if (!*argv[4] || *end || pid <= 0 || pid > INT32_MAX) throw std::runtime_error("invalid PID");
                return apply((pid_t)pid, "App", command) ? 0 : 1;
            }
            std::vector<std::string> names(argv + 3, argv + argc);
            auto apps=matchingApps(names);unsigned count=(unsigned)apps.size();
            unsigned failed=applyAll(apps,command);
            if (!count) { fprintf(stderr, "No matching GUI apps are running.\n"); return 1; }
            fprintf(stdout, "%u apps checked, %u unavailable.\n", count, failed);
            return failed ? 1 : 0;
        } catch (const std::exception &e) { fprintf(stderr, "window-buttons: %s\n", e.what()); return 1; }
    }
}
