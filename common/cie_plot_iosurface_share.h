#pragma once

#if defined(__APPLE__)

#include <cstdint>
#include <IOSurface/IOSurface.h>

namespace CiePlotResident {

bool sendIOSurfaceToViewer(IOSurfaceRef surface, uint32_t surfaceId);
void startIOSurfacePortListener();
void stopIOSurfacePortListener();
IOSurfaceRef takeImportedIOSurface(uint32_t surfaceId);

}

#endif

