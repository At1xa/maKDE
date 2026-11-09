#pragma once
#include <cstddef>
#include <cstdint>
#include <objc/runtime.h>
#include "status-activation.h"

namespace statusActivation {
inline const char *objectBytes(id item) {
#ifdef __OBJC__
    return (const char *)(__bridge const void *)item;
#else
    return (const char *)item;
#endif
}
struct Bridge : mak4_status_activation {
    Bridge() : mak4_status_activation{} {}
    bool admit() { return mak4_status_activation_admit(this); }
    bool ready(id item) { return mak4_status_activation_ready(this,item); }
    bool press(id item) { return mak4_status_activation_press(this,item); }
};
}
