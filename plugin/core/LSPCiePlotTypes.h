#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace LSPCiePlot {
struct PendingMessage {
  std::string reason;
  std::string payload;
  bool valid = false;
};

struct CachedCloud {
  std::string payload;
  std::string paramHash;
  std::string quality;
  std::string sourceId;
  std::string settingsKey;
  uint64_t contentHash = 0;
  int resolution = 25;
  int sourceWidth = 0;
  int sourceHeight = 0;
  bool valid = false;
  bool residentSource = false;
};

struct CloudBuildResult {
  std::string payload;
  std::string paramHash;
  std::string quality;
  uint64_t contentHash = 0;
  int resolution = 25;
  int sourceWidth = 0;
  int sourceHeight = 0;
  bool success = false;
  bool residentSource = false;
};

// overlay toujours null
struct OverlayStripData {
  int x1 = 0;
  int y1 = 0;
  int width = 0;
  int height = 0;
  std::vector<float> pixels;
};

struct ViewerProbeResult {
  bool ok = false;
  bool visible = true;
  bool iconified = false;
  bool focused = true;
};

}
