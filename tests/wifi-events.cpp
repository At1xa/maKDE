// wifi::Channel (src/menubar/wifi-events.hpp): the hand-off of CoreWLAN signal reports
// to the main thread in menubar/icons.cpp. A deque stands in for the main queue, so
// each interleaving of reports and drains is exact; a last case runs real threads.
#include <functional>
// Runs inside Channel::take(), between re-arming the drain and emptying the slot.
static std::function<void()> inTake;
#define WIFI_TAKE_WINDOW if (inTake) { auto f = std::move(inTake); inTake = nullptr; f(); }
#include "../src/menubar/wifi-events.hpp"
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <dispatch/dispatch.h>
#include <functional>
#include <random>
#include <thread>
#include <vector>

static int failures = 0;
#define CHECK(c, ...) do { if (!(c)) { failures++; std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

const int levels[] = {-1, 0, 25, 50, 75, 100};
// An RSSI that maps to each level.
long rssiFor(int level) { return level < 0 ? 0 : level == 0 ? -95 : level == 25 ? -85 : level == 50 ? -70 : level == 75 ? -60 : -50; }

// icons.cpp's glue: a report schedules a drain when post says so; a drain shows take().
struct Bar {
  wifi::Channel channel;
  std::deque<std::function<void()>> mainQueue;
  int shown = -3, drains = 0;
  uint32_t session = 0;
  void start(int live) { session = channel.start(); channel.follow("en0"); channel.clear(); shown = live; }
  void report(long rssi, uint32_t from = 0, const char *name = "en0") {
    if (channel.post(from ? from : session, name, wifi::level(rssi)))
      mainQueue.push_back([this] { drains++; if (auto l = channel.take()) shown = *l; });
  }
  void drain() { while (!mainQueue.empty()) { auto f = mainQueue.front(); mainQueue.pop_front(); f(); } }
};

// The code this replaces: a report compared against the level on screen, then queued.
struct OldBar {
  std::deque<std::function<void()>> mainQueue;
  int shown;
  void report(long rssi) {
    int level = wifi::level(rssi);
    if (level != shown) mainQueue.push_back([this, level] { shown = level; });
  }
  void drain() { while (!mainQueue.empty()) { auto f = mainQueue.front(); mainQueue.pop_front(); f(); } }
};

int main() {
  {
    wifi::Channel channel;
    CHECK(!channel.requestRead(0), "unstarted read accepted");
    auto old = channel.start();
    CHECK(channel.requestRead(old), "first read not queued");
    CHECK(!channel.requestRead(old), "duplicate read queued");
    auto live = channel.start();
    CHECK(channel.requestRead(live), "new session read not queued");
    CHECK(!channel.requestRead(old), "stale read replaced live read");
    CHECK(!channel.beginRead(old), "stale read remained current");
    CHECK(!channel.requestRead(live), "stale drain cleared live read");
    CHECK(channel.beginRead(live), "live read rejected");
    CHECK(channel.requestRead(live), "read did not rearm before refresh");
    channel.stop();
    CHECK(!channel.beginRead(live), "stopped read remained current");
    CHECK(!channel.requestRead(channel.session()), "stopped read queued");
  }
  // 1. The calibrated mapping is unchanged (the formula as it stood before), at every RSSI.
  for (long rssi = -130; rssi <= 20; rssi++) {
    int old;
    if (rssi >= 0) old = -1;
    else { int s = std::clamp(int(2 * (rssi + 100)), 0, 100); old = s < 13 ? 0 : s < 38 ? 25 : s < 63 ? 50 : s < 88 ? 75 : 100; }
    CHECK(wifi::level(rssi) == old, "rssi %ld: %d, was %d", rssi, wifi::level(rssi), old);
  }
  struct { long rssi; int level; } edges[] = {{-94, 0}, {-93, 25}, {-82, 25}, {-81, 50}, {-69, 50}, {-70, 50},
                                              {-68, 75}, {-57, 75}, {-56, 100}, {-1, 100}, {0, -1}};
  for (auto e : edges) CHECK(wifi::level(e.rssi) == e.level, "rssi %ld -> %d, want %d", e.rssi, wifi::level(e.rssi), e.level);

  // 2. Out and back before the main queue turns: the old code ends on the middle level
  //    (the reported bug: shown 50, reports 75 then 50 -> 75); the channel on the last.
  int oldStale = 0;
  for (int from : levels)
    for (int out : levels) {
      if (out == from) continue;
      OldBar old{{}, from};
      old.report(rssiFor(out)); old.report(rssiFor(from)); old.drain();
      oldStale += old.shown != from;
      Bar bar; bar.start(from);
      bar.report(rssiFor(out)); bar.report(rssiFor(from)); bar.drain();
      CHECK(bar.shown == from, "%d -> %d -> %d shows %d", from, out, from, bar.shown);
      CHECK(bar.drains == 1, "%d -> %d -> %d: %d drains for one burst", from, out, from, bar.drains);
    }
  CHECK(oldStale == 30, "the old code should go stale in all 30 out-and-back bursts, did in %d", oldStale);

  // 3. Every burst of three over all levels, and each with a drain after every report.
  for (int a : levels) for (int b : levels) for (int c : levels) for (int start : levels) {
    Bar burst; burst.start(start);
    for (int l : {a, b, c}) burst.report(rssiFor(l));
    burst.drain();
    CHECK(burst.shown == c, "burst %d %d %d from %d shows %d", a, b, c, start, burst.shown);
    CHECK(burst.drains == 1, "burst: %d drains", burst.drains);
    Bar steps; steps.start(start);
    for (int l : {a, b, c}) { steps.report(rssiFor(l)); steps.drain(); CHECK(steps.shown == l, "step %d shows %d", l, steps.shown); }
  }

  // 4. A report that lands while its drain is running is shown, by this drain or the next.
  for (int late : levels) {
    Bar bar; bar.start(50);
    bar.report(rssiFor(75));
    inTake = [&] { bar.report(rssiFor(late)); };
    bar.drain();
    CHECK(bar.shown == late, "report during a drain: %d shows %d", late, bar.shown);
  }

  // 5. A fresh read (updateWifi) supersedes what is waiting.
  {
    Bar bar; bar.start(50);
    bar.report(rssiFor(75));
    bar.channel.clear(); bar.shown = 25; // link event re-read the interface: 25
    bar.drain();
    CHECK(bar.shown == 25, "stale report after re-read shows %d", bar.shown);
  }

  // 6. Stop and restart: reports from the old session are dropped, waiting or late.
  for (int stale : levels) for (int live : levels) {
    Bar bar; bar.start(50);
    uint32_t old = bar.session;
    bar.report(rssiFor(stale));        // waiting when monitoring stops
    bar.channel.stop();
    bar.drain();
    CHECK(bar.shown == 50, "report drained after stop shows %d", bar.shown);
    bar.report(rssiFor(stale), old);   // in flight from the stopped client
    CHECK(bar.mainQueue.empty(), "report after stop was queued");
    bar.start(live);
    CHECK(bar.session != old, "restart reused session %u", old);
    bar.report(rssiFor(stale), old);   // in flight from the old client after the restart
    bar.drain();
    CHECK(bar.shown == live, "old session's %d after restart shows %d, want %d", stale, bar.shown, live);
    bar.report(rssiFor(stale));        // the new session's own reports still arrive
    bar.drain();
    CHECK(bar.shown == stale, "new session's %d shows %d", stale, bar.shown);
    // Waiting across a restart without a drain in between.
    bar.report(rssiFor(live == 100 ? 0 : 100));
    uint32_t before = bar.session;
    bar.channel.stop(); bar.start(live);
    bar.drain();
    CHECK(bar.shown == live && bar.session != before, "report across restart shows %d", bar.shown);
  }
  {
    wifi::Channel c;
    c.follow("en0");
    CHECK(!c.post(0, "en0", 50), "unstarted session posted");
    uint32_t a = c.start(), b = c.start(); // restart without stop
    CHECK(a && b && a != b, "sessions %u %u", a, b);
    c.follow("en0");
    CHECK(!c.post(a, "en0", 50), "superseded session posted");
    c.stop();
    CHECK(!c.post(c.session(), "en0", 50), "stopped session token posted");
    CHECK(!c.post(b, "en0", 50) && !c.take(), "stopped session posted");
  }

  // 7. Interfaces: only the shown interface's reports count; none when there is none.
  {
    Bar bar; bar.start(50);
    bar.report(rssiFor(100), 0, "en1");
    CHECK(bar.mainQueue.empty(), "another interface's report was queued");
    bar.report(rssiFor(75), 0, nullptr); // no name: the client's own interface
    bar.drain();
    CHECK(bar.shown == 75, "nameless report shows %d", bar.shown);
    bar.channel.follow("");
    bar.report(rssiFor(25));
    CHECK(bar.mainQueue.empty(), "report with no interface was queued");
    bar.channel.follow("en1");
    bar.report(rssiFor(25), 0, "en1");
    bar.drain();
    CHECK(bar.shown == 25, "report for the new interface shows %d", bar.shown);
  }

  // A power/link read disables signal reports while off or disconnected. A quality
  // report already queued before that read must not replace the new off state.
  {
    Bar bar;bar.start(50);bar.report(-50);
    bar.channel.follow("");bar.shown=-2;
    bar.report(-50);bar.drain();
    CHECK(bar.shown==-2,"quality report overwrote radio-off state");
    bar.channel.follow("en1");bar.shown=25;
    bar.report(-50,bar.session,"en0");bar.drain();
    CHECK(bar.shown==25,"old interface overwrote fresh interface state");
    bar.report(-50,bar.session,"en1");bar.drain();
    CHECK(bar.shown==100,"new interface reports did not resume");
  }

  // 8. Real threads: CoreWLAN's queue reporting while the main queue drains; the bar
  //    always ends on the last report, with at most one drain per report.
  std::mt19937 random(7);
  for (int run = 0; run < 300; run++) {
    wifi::Channel channel;
    uint32_t session = channel.start();
    channel.follow("en0");
    dispatch_queue_t mainQueue = dispatch_queue_create("main", DISPATCH_QUEUE_SERIAL);
    int shown = -3, drains = 0, *shownp = &shown, *drainsp = &drains;
    wifi::Channel *channelp = &channel;
    std::vector<int> sequence(1 + random() % 200);
    for (auto &l : sequence) l = levels[random() % 6];
    std::thread wlan([&] {
      for (int l : sequence) {
        if (channel.post(session, "en0", wifi::level(rssiFor(l))))
          dispatch_async(mainQueue, ^{ (*drainsp)++; if (auto t = channelp->take()) *shownp = *t; });
        if (random() % 4 == 0) std::this_thread::yield();
      }
    });
    wlan.join();
    dispatch_sync(mainQueue, ^{});
    CHECK(shown == sequence.back(), "run %d: shows %d, last report %d", run, shown, sequence.back());
    CHECK(drains <= int(sequence.size()), "run %d: %d drains for %zu reports", run, drains, sequence.size());
    dispatch_release(mainQueue);
  }

  if (failures) { std::printf("wifi-events: %d failures\n", failures); return 1; }
  std::printf("PASS: wifi events: mapping, out-and-back bursts, stale sessions, interfaces, threads\n");
}
