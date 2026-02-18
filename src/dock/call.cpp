// dock-call PORT ARG... : runs a command in a mak4 runtime already loaded in the Dock
// (see port.hpp). Prints its report. Exit: 0 PASS, 1 ERROR, 3 no runtime on PORT.
#include <CoreFoundation/CoreFoundation.h>
#include <cstdio>
#include <string>
int main(int argc, char **argv) {
  if (argc < 3) { fprintf(stderr, "usage: dock-call PORT ARG...\n"); return 2; }
  auto name = CFStringCreateWithCString(nullptr, argv[1], kCFStringEncodingUTF8);
  auto port = CFMessagePortCreateRemote(nullptr, name);
  CFRelease(name);
  if (!port) return 3;
  std::string request;
  for (int i = 2; i < argc; i++) request.append(argv[i]).push_back('\0');
  auto data = CFDataCreate(nullptr, (const UInt8 *)request.data(), request.size());
  CFDataRef reply = nullptr;
  // A set renders the panel on the Dock main thread; allow it a generous reply window.
  auto rc = CFMessagePortSendRequest(port, 0, data, 5, 60, kCFRunLoopDefaultMode, &reply);
  CFRelease(data); CFRelease(port);
  if (rc != kCFMessagePortSuccess || !reply || CFDataGetLength(reply) < 1) {
    fprintf(stderr, "dock-call: no reply from the Dock runtime (%d)\n", int(rc));
    return rc == kCFMessagePortIsInvalid ? 3 : 1;
  }
  auto bytes = CFDataGetBytePtr(reply);
  auto length = CFDataGetLength(reply);
  fwrite(bytes + 1, 1, length - 1, stdout);
  int status = bytes[0] ? 1 : 0;
  CFRelease(reply);
  return status;
}
