#pragma once

#include <cstdint>

namespace CiePlotResident {

constexpr int kSourceSlotCount = 3;
constexpr const char* kSourceMessageType = "source";
constexpr const char* kSourceFormatRgba16f = "rgba16f";
constexpr const char* kIOSurfacePortSocketPath = "/tmp/cie_plot_iosurface.sock";
constexpr uint32_t kIOSurfacePortMagic = 0x43494553u;

inline int proxyMaxEdgeForQualityIndex(int qualityIndex) {
  switch (qualityIndex) {
    case 0:
      return 1024;
    case 1:
      return 1536;
    default:
      return 2048;
  }
}

}

