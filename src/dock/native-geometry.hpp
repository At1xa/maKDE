#pragma once
#include "registration-protocol.hpp"
#include <CoreGraphics/CoreGraphics.h>
#include <mach-o/loader.h>
#include <dlfcn.h>
#include <cstdint>
#include <cstring>
#include "../menubar/skylight-build.h"
#include "native-geometry.h"

namespace dockCompatibility {
inline bool geometryImage(void *symbol) { return mak4_skylight_build(symbol); }
inline bool readDockGeometry(ClientGeometry &out) {
 mak4_dock_geometry geometry;
 if(!mak4_dock_geometry_read(&geometry))return false;
 out={};out.ndr=NDR_record;
 out.x=geometry.frame.origin.x;out.y=geometry.frame.origin.y;
 out.width=geometry.frame.size.width;out.height=geometry.frame.size.height;
 out.reason=geometry.reason;out.orientation=geometry.orientation;
 return true;
}
}
