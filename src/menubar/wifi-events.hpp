#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include "wifi-channel.h"
#include "wifi-level.h"

#ifndef WIFI_TAKE_WINDOW
#define WIFI_TAKE_WINDOW
#endif

namespace wifi {
inline int level(long rssi) { return mak4_wifi_level(rssi); }
class Channel {
  mak4_wifi_channel *channel = mak4_wifi_channel_create();
public:
  Channel() = default;
  Channel(const Channel &) = delete;
  Channel &operator=(const Channel &) = delete;
  ~Channel() { mak4_wifi_channel_destroy(channel); }
  uint32_t start() { return mak4_wifi_channel_start(channel); }
  void stop() { mak4_wifi_channel_stop(channel); }
  uint32_t session() const { return mak4_wifi_channel_session(channel); }
  void follow(const std::string &name) { mak4_wifi_channel_follow(channel,name.c_str()); }
  void clear() { mak4_wifi_channel_clear(channel); }
  bool requestRead(uint32_t session) { return mak4_wifi_channel_request_read(channel,session); }
  bool beginRead(uint32_t session) { return mak4_wifi_channel_begin_read(channel,session); }
  bool post(uint32_t session,const char *name,int value) {
    return mak4_wifi_channel_post(channel,session,name,value);
  }
  std::optional<int> take() {
    int value;
    mak4_wifi_channel_rearm(channel);
    WIFI_TAKE_WINDOW;
    return mak4_wifi_channel_take(channel,&value) ? std::optional<int>(value) : std::nullopt;
  }
};
}
