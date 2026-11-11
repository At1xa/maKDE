#pragma once
// Lets mak4 reach a runtime already loaded in the Dock without attaching lldb again.
// Loading the dylib registers a CFMessagePort named org.mak4.<file stem> on the Dock
// main run loop; build/dock-call sends "arg\0arg\0..." and gets back one status byte
// (0 PASS, 1 ERROR) followed by the report. Built-in requests: "ping", and "release"
// (undo everything, so a newer build can take over).
#include "../iconcache.hpp"
#include <dispatch/dispatch.h>
#include <stdlib.h>
extern "C" {
#include "../inject/unload.h"
}
namespace runtime {
// Defined by each runtime, on the Dock main thread. Everything here is static: two
// runtimes share a Dock, and dyld would coalesce weak/inline symbols across them.
static void handle(const std::vector<std::string> &args, std::ostringstream &out);
static void release();
static CFMessagePortRef controlPort; // this image's port; unloading invalidates it
static int unloading;
static void listen();
// After release(): unloads this image once nothing points into it (unload.h).
// group holds the image's work and hook calls; ready() makes the last changes or
// refuses when the runtime is on again.
static bool unload(dispatch_group_t group = nullptr, int (*ready)(void) = nullptr) {
  return mak4_unload_later((const void *)&controlPort, controlPort, group, ready, &unloading);
}

static CFDataRef receive(CFMessagePortRef, SInt32, CFDataRef data, void *) {
  std::vector<std::string> args;
  auto p = (const char *)CFDataGetBytePtr(data);
  for (auto end = p + CFDataGetLength(data); p < end; p += args.back().size() + 1)
    args.emplace_back(p, strnlen(p, end - p));
  std::ostringstream out; char status = 1;
  void *pool = msg(cls("NSAutoreleasePool"), "new");
  try {
    if (!mak4_unload_rearm_port(&unloading, &controlPort, listen))
      throw std::runtime_error("runtime unloading");
    if (args.size() == 1 && args[0] == "ping") {}
    else if (args.size() == 1 && args[0] == "release") release();
    else handle(args, out);
    status = 0;
  } catch (const std::exception &e) { out << "ERROR: " << e.what() << "\n"; }
  catch (...) { out << "ERROR: unexpected exception\n"; }
  msg<void>((id)pool, "drain");
  auto reply = std::string(1, status) + out.str();
  return CFDataCreate(nullptr, (const UInt8 *)reply.data(), reply.size());
}
__attribute__((constructor)) static void listen() {
  Dl_info info;
  if (!dladdr((void *)&listen, &info) || !info.dli_fname) return;
  auto stem = fs::path(info.dli_fname).stem().string();
  // A single shared button dylib serves all apps; their ports must be distinct.
  if (stem.rfind("window-buttons-global-", 0) == 0) stem += "." + std::to_string(getpid());
  auto name = CFStringCreateWithCString(nullptr, ("org.mak4." + stem).c_str(), kCFStringEncodingUTF8);
  auto port = CFMessagePortCreateLocal(nullptr, name, receive, nullptr, nullptr);
  CFRelease(name);
  if (!port) return; // dock-call finds no port and reports the load as failed
  auto source = CFMessagePortCreateRunLoopSource(nullptr, port, 0);
  CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
  CFRelease(source); // the port lives until unload() or the end of its process
  controlPort = port;
}
} // namespace runtime
