#pragma once
#include "native-geometry.hpp"
#include <CoreFoundation/CoreFoundation.h>
#include "native-spaces.h"

namespace dockCompatibility {
inline bool workspaceCount(CFArrayRef displays,int32_t &count) {
 return mak4_dock_workspace_count(displays,&count);
}
inline bool readWorkspaceCount(int32_t &count) {
 return mak4_dock_workspace_read(&count);
}
}
