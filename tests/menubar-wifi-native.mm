// Production native Wi-Fi delegate hooks against disposable synthetic delegate classes:
// typed forwarding, coalesced main-queue reads, stale sessions, exact restoration,
// foreign wrappers and incompatible encodings. No CoreWLAN client, no other process.
#import <Foundation/Foundation.h>
#include "../src/menubar/icons.cpp"
#include <stdexcept>
static void require(bool condition, const char *message) { if (!condition) throw std::runtime_error(message); }

// The native side: records what reached Apple's implementation.
static std::atomic<int> uiCalls{0}, scanCalls{0}, foreignCalls{0};
static std::atomic<unsigned long> lastState{0}, lastPrevious{0};
static std::atomic<id> lastSelf{nil}, lastResults{nil};
static std::atomic<SEL> lastCmd{nullptr};
static std::atomic<bool> holdUI{false};
static dispatch_semaphore_t uiEntered, uiResume;
static void nativeUI(id self, SEL cmd, unsigned long state, unsigned long previous) {
  lastSelf = self; lastCmd = cmd; lastState = state; lastPrevious = previous; ++uiCalls;
  if (holdUI) {
    dispatch_semaphore_signal(uiEntered);
    dispatch_semaphore_wait(uiResume, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC));
  }
}
static void nativeScan(id self, SEL cmd, id results) { lastSelf = self; lastCmd = cmd; lastResults = results; ++scanCalls; }

// updateWifi()'s reads, against a fake client in place of CoreWLAN.
static std::atomic<int> reads{0};
static id fakeInterface(id, SEL) { ++reads; return (id)objc_getClass("MAK4TestWiFiInterface"); }
static id interfaceName(id, SEL) { return @"en0"; }
static BOOL powerOn(id, SEL) { return YES; }
static long rssiValue(id, SEL) { return -55; }

static Class makeClass(const char *name, const char *uiTypes, const char *scanTypes, Class super = objc_getClass("NSObject")) {
  Class c = objc_allocateClassPair(super, name, 0);
  if (uiTypes) class_addMethod(c, sel_registerName("didUpdateUIState:previous:"), (IMP)nativeUI, uiTypes);
  if (scanTypes) class_addMethod(c, sel_registerName("didFindScanResults:"), (IMP)nativeScan, scanTypes);
  objc_registerClassPair(c);
  return c;
}
static IMP impOf(Class c, const char *selector) { return method_getImplementation(class_getInstanceMethod(c, sel_registerName(selector))); }
static void drain() { for (int i = 0; i < 5; i++) CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, false); }
static void fire(id object, int times, unsigned long state = ~0UL - 1, unsigned long previous = 1UL << 63, id results = @[@"scan"]) {
  dispatch_apply(times, dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^(size_t i) {
    if (i % 2) ((void (*)(id, SEL, id))objc_msgSend)(object, sel_registerName("didFindScanResults:"), results);
    else ((void (*)(id, SEL, unsigned long, unsigned long))objc_msgSend)(object, sel_registerName("didUpdateUIState:previous:"), state, previous);
  });
}
static IMP foreignNext = nullptr; // a third party's wrapper over the hook
static void foreignUI(id self, SEL cmd, unsigned long state, unsigned long previous) {
  ++foreignCalls; ((void (*)(id, SEL, unsigned long, unsigned long))foreignNext)(self, cmd, state, previous);
}

int main() { @autoreleasepool { try {
  const char *ui = "didUpdateUIState:previous:", *scan = "didFindScanResults:";
  Class iface = objc_allocateClassPair(objc_getClass("NSObject"), "MAK4TestWiFiInterface", 0);
  objc_registerClassPair(iface);
  class_addMethod(object_getClass((id)iface), sel_registerName("interfaceName"), (IMP)interfaceName, "@@:");
  class_addMethod(object_getClass((id)iface), sel_registerName("powerOn"), (IMP)powerOn, "B@:");
  class_addMethod(object_getClass((id)iface), sel_registerName("rssiValue"), (IMP)rssiValue, "q@:");
  Class client = objc_allocateClassPair(objc_getClass("NSObject"), "MAK4TestWiFiClient", 0);
  class_addMethod(client, sel_registerName("interface"), (IMP)fakeInterface, "@@:");
  objc_registerClassPair(client);
  wifiClient = [[(Class)client alloc] init];
  uint32_t session = wifiChannel.start();

  // Missing class and incompatible ABIs: nothing is touched, a diagnostic is left.
  hookWifiNative("MAK4TestNoSuchWiFiDelegate", session);
  require(wifiNative.find("not found") != std::string::npos, "a missing class was not reported");
  Class wrong = makeClass("MAK4TestWrongWiFiDelegate", "v32@0:8q16q24", "v24@0:8:16");
  IMP wrongUI = impOf(wrong, ui), wrongScan = impOf(wrong, scan);
  hookWifiNative("MAK4TestWrongWiFiDelegate", session);
  require(impOf(wrong, ui) == wrongUI && impOf(wrong, scan) == wrongScan, "an incompatible method was hooked");
  require(wifiNative.find("hooked") == std::string::npos && wifiNative.find("v32@0:8q16q24") != std::string::npos &&
          wifiNative.find("v24@0:8:16") != std::string::npos, "incompatible encodings were not reported");
  Class base = makeClass("MAK4TestBaseWiFiDelegate", "v32@0:8Q16Q24", "v24@0:8@16");
  Class inherits = makeClass("MAK4TestInheritingWiFiDelegate", nullptr, nullptr, base);
  hookWifiNative("MAK4TestInheritingWiFiDelegate", session);
  require(impOf(base, ui) == (IMP)nativeUI && impOf(base, scan) == (IMP)nativeScan, "a superclass method was hooked");
  require(wifiNative.find("not implemented") != std::string::npos, "inherited methods were not reported");
  (void)inherits;
  unhookWifiNative();

  // Installed: Apple's implementation gets every argument unchanged, a burst is one read.
  Class native = makeClass("MAK4TestWiFiDelegate", "v32@0:8Q16Q24", "v24@0:8@16");
  id delegate = [[(Class)native alloc] init];
  hookWifiNative("MAK4TestWiFiDelegate", session);
  require(impOf(native, ui) == wifiNativeHooks[0].hook && impOf(native, scan) == wifiNativeHooks[1].hook, "hooks not installed");
  require(wifiNative == "hooked didUpdateUIState:previous:, didFindScanResults:", "unexpected diagnostic");
  id results = @[@"a", @"b"];
  fire(delegate, 100, ~0UL - 1, 1UL << 63, results);
  require(uiCalls == 50 && scanCalls == 50, "native callbacks were not all forwarded");
  require(lastSelf.load() == delegate && lastState == ~0UL - 1 && lastPrevious == 1UL << 63 && lastResults.load() == results,
          "arguments changed on the way to Apple's implementation");
  require(reads == 0, "read off the main thread");
  drain();
  require(reads == 1, "a burst was not coalesced into one read");
  require(wifiNativeReports == 100, "events not counted");
  fire(delegate, 1, 7, 3);
  require(lastCmd.load() == sel_registerName(ui) && lastState == 7 && lastPrevious == 3, "_cmd or arguments changed");
  drain();
  require(reads == 2, "a later event was lost");
  // CoreWLAN's own power/link/SSID events share that read with the native ones.
  dispatch_apply(50, dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^(size_t i) {
    if (i % 2) queueWifiRead(session); else fire(delegate, 1);
  });
  drain();
  require(reads == 3, "public and native events were not coalesced into one read");

  // A read queued by a stopped session is dropped; the next session queues its own.
  fire(delegate, 2);
  unhookWifiNative();
  session = wifiChannel.start();
  hookWifiNative("MAK4TestWiFiDelegate", session);
  drain();
  require(reads == 3, "a stale session's read ran");
  fire(delegate, 2);
  drain();
  require(reads == 4, "the new session's event was blocked by the stale one");

  // A callback already inside Apple's implementation belongs to the session at
  // entry, even if stop/restart happens before that original implementation returns.
  uiEntered = dispatch_semaphore_create(0); uiResume = dispatch_semaphore_create(0);
  dispatch_group_t inFlight = dispatch_group_create(); holdUI = true;
  dispatch_group_async(inFlight, dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{
    ((void (*)(id, SEL, unsigned long, unsigned long))objc_msgSend)(delegate, sel_registerName(ui), 9, 7);
  });
  require(dispatch_semaphore_wait(uiEntered, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)) == 0,
          "original callback did not enter");
  unhookWifiNative(); session = wifiChannel.start(); hookWifiNative("MAK4TestWiFiDelegate", session);
  dispatch_semaphore_signal(uiResume);
  require(dispatch_group_wait(inFlight, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)) == 0,
          "original callback did not finish");
  holdUI = false; drain();
  require(reads == 4, "a callback in flight before restart queued a fresh session's read");
  dispatch_release(inFlight); dispatch_release(uiEntered); dispatch_release(uiResume);

  // Stopped: exactly Apple's implementations again, still called, nothing read.
  unhookWifiNative();
  require(impOf(native, ui) == (IMP)nativeUI && impOf(native, scan) == (IMP)nativeScan, "not restored exactly");
  int before = uiCalls + scanCalls;
  fire(delegate, 4);
  drain();
  require(uiCalls + scanCalls == before + 4 && reads == 4, "restored callbacks changed");

  // Another hook wraps ours: it is kept, ours forwards idly, and is never wrapped twice.
  hookWifiNative("MAK4TestWiFiDelegate", session);
  Method method = class_getInstanceMethod(native, sel_registerName(ui));
  foreignNext = method_setImplementation(method, (IMP)foreignUI);
  unhookWifiNative();
  require(method_getImplementation(method) == (IMP)foreignUI, "another hook was clobbered");
  require(impOf(native, scan) == (IMP)nativeScan, "the unwrapped hook was not restored");
  before = uiCalls; fire(delegate, 1); drain();
  require(uiCalls == before + 1 && foreignCalls == 1 && reads == 4, "an idle wrapped hook read or lost the call");
  session = wifiChannel.start();
  hookWifiNative("MAK4TestWiFiDelegate", session);
  require(method_getImplementation(method) == (IMP)foreignUI && impOf(native, scan) == wifiNativeHooks[1].hook, "rehook rewrapped");
  before = uiCalls; fire(delegate, 1); drain();
  require(uiCalls == before + 1 && foreignCalls == 2 && reads == 5, "a kept hook did not forward once and read");
  method_setImplementation(method, foreignNext); // the other hook removes itself
  unhookWifiNative();
  require(impOf(native, ui) == (IMP)nativeUI && impOf(native, scan) == (IMP)nativeScan, "not restored after the other hook left");

  // ... or puts Apple's implementation back over ours: the next session installs again.
  hookWifiNative("MAK4TestWiFiDelegate", session);
  foreignNext = method_setImplementation(method, (IMP)foreignUI);
  unhookWifiNative();
  method_setImplementation(method, (IMP)nativeUI);
  hookWifiNative("MAK4TestWiFiDelegate", session);
  require(method_getImplementation(method) == wifiNativeHooks[0].hook, "a dropped hook was not reinstalled");
  unhookWifiNative();
  require(impOf(native, ui) == (IMP)nativeUI && impOf(native, scan) == (IMP)nativeScan, "final restoration");

  // A late public callback from a previous client cannot replace the new client's
  // queued marker and cause two reads of the same current state.
  uint32_t stale = session;session=wifiChannel.start();int beforeReads=reads;
  queueWifiRead(session);queueWifiRead(stale);queueWifiRead(session);drain();
  require(reads==beforeReads+1,"a late public callback split the current burst into multiple reads");

  [delegate release]; [wifiClient release]; wifiClient = nil; wifiChannel.stop();
  puts("PASS: native Wi-Fi delegate hooks forward typed arguments, coalesce reads, drop stale sessions, restore exactly, keep foreign wrappers and skip incompatible ABIs");
  return 0;
} catch (const std::exception &error) { fprintf(stderr, "FAIL: %s\n", error.what()); return 1; } } }
