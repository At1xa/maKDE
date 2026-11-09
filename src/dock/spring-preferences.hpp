#pragma once
#include <CoreFoundation/CoreFoundation.h>
#include "spring-preferences.h"

namespace dockCompatibility {
struct SpringPreferences : mak4_spring_preferences {
 SpringPreferences() { mak4_spring_init(this); }
 SpringPreferences(const SpringPreferences &)=delete;
 SpringPreferences &operator=(const SpringPreferences &)=delete;
 ~SpringPreferences() { mak4_spring_stop(this); }
 void update(CFTypeRef enabled,CFTypeRef delay) { mak4_spring_update(this,enabled,delay); }
 bool refresh() { return mak4_spring_refresh(this); }
 bool start(CFStringRef name=CFSTR("com.apple.springing.prefchanged")) {
  return mak4_spring_start(this,name);
 }
 void stop() { mak4_spring_stop(this); }
};
}
