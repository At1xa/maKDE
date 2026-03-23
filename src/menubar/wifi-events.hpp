// Wi-Fi signal hand-off from CoreWLAN's queue to the main thread (menubar/icons.cpp).
// CoreWLAN reports link quality on its own queue; the icon changes on the main
// thread. Between the two the newest report wins: each report replaces the one
// waiting, and one main-queue drain is scheduled per batch, so a burst that goes out
// and back (50 -> 75 -> 50) ends on the last level, never a stale middle one.
// Reports carry the monitoring session that received them; one from a session that
// has since been stopped or restarted is dropped, as is one for another interface.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>

// Tests land a report inside take() here (tests/wifi-events.cpp).
#ifndef WIFI_TAKE_WINDOW
#define WIFI_TAKE_WINDOW
#endif

namespace wifi {
// plasma-nm: NetworkManager's signal, 2 x (RSSI + 100) %, shown in quarters; -1 when
// not joined (CoreWLAN reports RSSI 0).
inline int level(long rssi) {
  if (rssi >= 0) return -1;
  int strength = std::clamp(int(2 * (rssi + 100)), 0, 100);
  return strength < 13 ? 0 : strength < 38 ? 25 : strength < 63 ? 50 : strength < 88 ? 75 : 100;
}

class Channel {
  std::atomic<uint32_t> current{0};  // the live session; 0 and odd numbers are stopped
  std::atomic<uint64_t> slot{0};     // session << 32 | (level + 8); level 0 when empty
  std::atomic<bool> queued{false};   // a drain is on the main queue
  std::mutex nameLock;
  std::string name;                  // the interface shown; empty when there is none
  static uint64_t pack(uint32_t session, int level) { return uint64_t(session) << 32 | uint32_t(level + 8); }

public:
  // Main thread. A new session, which invalidates everything reported before it.
  uint32_t start() { slot = 0; return current += current % 2 ? 1 : 2; }
  void stop() { if (current % 2 == 0 && current) current++; slot = 0; }
  uint32_t session() const { return current; }
  // Main thread: the interface whose signal is shown, and dropping what is waiting
  // before a fresh read of the interface supersedes it.
  void follow(const std::string &interface) {
    std::lock_guard<std::mutex> lock(nameLock);
    name = interface;
    slot = 0; // linearize the fresh interface/state read against reports already in post()
  }
  void clear() { slot = 0; }

  // CoreWLAN's queue. True when the caller must schedule a drain on the main thread.
  bool post(uint32_t session, const char *interface, int level) {
    if (session != current) return false;
    std::lock_guard<std::mutex> lock(nameLock);
    if (name.empty() || (interface && name != interface)) return false;
    // Never let a report from an older session replace a newer session's one.
    for (uint64_t waiting = slot; !(waiting && (waiting >> 32) > session);)
      if (slot.compare_exchange_weak(waiting, pack(session, level))) return !queued.exchange(true);
    return false;
  }
  // Main thread: the newest level reported in this session since the last take.
  std::optional<int> take() {
    queued = false; // before emptying: a report after this schedules its own drain
    WIFI_TAKE_WINDOW;
    uint64_t waiting = slot.exchange(0);
    if (!waiting || (waiting >> 32) != current) return std::nullopt;
    return int(uint32_t(waiting)) - 8;
  }
};
} // namespace wifi
