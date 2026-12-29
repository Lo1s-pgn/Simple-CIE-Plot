#include "cie_viewer_ipc_messages.h"
#include "cie_viewer_log.h"
#include "cie_viewer_math.h"
#include "color/ColorManagement.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>

namespace cie_viewer {

std::mutex gMsgMutex;
PendingMessage gPendingParamsMsg;
PendingMessage gPendingCloudMsg;
PendingMessage gPendingSourceMsg;
bool gHasPendingParamsMsg = false;
bool gHasPendingCloudMsg = false;
bool gHasPendingSourceMsg = false;

std::string heartbeatAckJson() {
  std::ostringstream os;
  os << "{\"type\":\"heartbeat_ack\",\"visible\":" << gWindowVisible.load()
     << ",\"iconified\":" << gWindowIconified.load()
     << ",\"focused\":" << gWindowFocused.load() << "}";
  return os.str();
}



static bool extractQuoted(const std::string& line, const std::string& key, std::string* out) {
  if (!out) return false;
  const std::string tight = "\"" + key + "\":\"";
  const std::string spaced = "\"" + key + "\": \"";
  size_t start = std::string::npos;
  size_t pos = line.find(tight);
  if (pos != std::string::npos) {
    start = pos + tight.size();
  } else {
    pos = line.find(spaced);
    if (pos == std::string::npos) return false;
    start = pos + spaced.size();
  }
  std::string value;
  bool escaped = false;
  for (size_t i = start; i < line.size(); ++i) {
    const char c = line[i];
    if (escaped) {
      value.push_back(c);
      escaped = false;
      continue;
    }
    if (c == '\\') {
      escaped = true;
      continue;
    }
    if (c == '"') {
      *out = std::move(value);
      return true;
    }
    value.push_back(c);
  }
  return false;
}

static bool extractUInt64(const std::string& line, const std::string& key, uint64_t* out) {
  const std::string needle = "\"" + key + "\":";
  const size_t pos = line.find(needle);
  if (pos == std::string::npos) return false;
  size_t start = pos + needle.size();
  size_t end = start;
  while (end < line.size() && std::isdigit(static_cast<unsigned char>(line[end]))) ++end;
  if (end == start) return false;
  *out = static_cast<uint64_t>(std::strtoull(line.substr(start, end - start).c_str(), nullptr, 10));
  return true;
}

static bool extractInt(const std::string& line, const std::string& key, int* out) {
  uint64_t v = 0;
  if (!extractUInt64(line, key, &v)) return false;
  *out = static_cast<int>(v);
  return true;
}

static bool extractFloat(const std::string& line, const std::string& key, float* out) {
  const std::string needle = "\"" + key + "\":";
  const size_t pos = line.find(needle);
  if (pos == std::string::npos) return false;
  size_t start = pos + needle.size();
  size_t end = start;
  while (end < line.size()) {
    const char c = line[end];
    if ((c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+') {
      ++end;
      continue;
    }
    break;
  }
  if (end == start) return false;
  *out = static_cast<float>(std::strtod(line.substr(start, end - start).c_str(), nullptr));
  return true;
}


// clamp weird params JSON so a half broken line doesnt blow up rendering
bool parseParamsMessage(const std::string& line, ResolvedPayload* out) {
  if (line.find("\"type\":\"params\"") == std::string::npos) return false;
  ResolvedPayload p{};
  extractUInt64(line, "seq", &p.seq);
  extractQuoted(line, "senderId", &p.senderId);
  extractQuoted(line, "sourceMode", &p.sourceMode);
  extractQuoted(line, "cloudSettingsKey", &p.cloudSettingsKey);
  extractQuoted(line, "quality", &p.quality);
  extractQuoted(line, "pointShape", &p.pointShape);
  int resolution = 25;
  extractInt(line, "resolution", &resolution);
  p.resolution = resolution;
  int alwaysOnTop = 1;
  extractInt(line, "alwaysOnTop", &alwaysOnTop);
  p.alwaysOnTop = (alwaysOnTop != 0);
  int highlightOverflow = 1;
  extractInt(line, "highlightOverflow", &highlightOverflow);
  p.highlightOverflow = (highlightOverflow != 0);
  extractFloat(line, "overflowHighlightColorR", &p.overflowHighlightR);
  extractFloat(line, "overflowHighlightColorG", &p.overflowHighlightG);
  extractFloat(line, "overflowHighlightColorB", &p.overflowHighlightB);
  extractFloat(line, "viewerBackgroundColorR", &p.backgroundColorR);
  extractFloat(line, "viewerBackgroundColorG", &p.backgroundColorG);
  extractFloat(line, "viewerBackgroundColorB", &p.backgroundColorB);
  extractFloat(line, "pointSize", &p.pointSize);
  extractFloat(line, "pointDensity", &p.pointDensity);
  int identityOverlayEnabled = 0;
  extractInt(line, "identityOverlayEnabled", &identityOverlayEnabled);
  p.identityOverlayEnabled = (identityOverlayEnabled != 0);
  extractInt(line, "chromaticityInputPrimaries", &p.chromaticityInputPrimaries);
  extractInt(line, "chromaticityInputTransfer", &p.chromaticityInputTransfer);
  extractInt(line, "chromaticityOverlayPrimaries", &p.chromaticityOverlayPrimaries);
  int plotDisplayLinear = 0;
  extractInt(line, "plotDisplayLinear", &plotDisplayLinear);
  p.plotDisplayLinear = (plotDisplayLinear != 0);
  extractInt(line, "plotDisplayLinearTransfer", &p.plotDisplayLinearTransfer);
  int chromaticityPlanckianLocus = 1;
  extractInt(line, "chromaticityPlanckianLocus", &chromaticityPlanckianLocus);
  p.chromaticityPlanckianLocus = (chromaticityPlanckianLocus != 0);
  p.pointSize = clampf(p.pointSize, 0.35f, 3.0f);
  p.pointDensity = clampf(p.pointDensity, 0.1f, 4.0f);
  p.overflowHighlightR = clamp01(p.overflowHighlightR);
  p.overflowHighlightG = clamp01(p.overflowHighlightG);
  p.overflowHighlightB = clamp01(p.overflowHighlightB);
  p.backgroundColorR = clamp01(p.backgroundColorR);
  p.backgroundColorG = clamp01(p.backgroundColorG);
  p.backgroundColorB = clamp01(p.backgroundColorB);
  p.chromaticityInputPrimaries =
      std::clamp(p.chromaticityInputPrimaries, 0, static_cast<int>(WorkshopColor::primariesCount()) - 1);
  p.chromaticityInputTransfer =
      std::clamp(p.chromaticityInputTransfer, 0, static_cast<int>(WorkshopColor::transferFunctionCount()) - 1);
  p.chromaticityOverlayPrimaries = std::clamp(p.chromaticityOverlayPrimaries, 0,
                                               static_cast<int>(WorkshopColor::primariesCount()) - 1);
  p.plotDisplayLinearTransfer =
      std::clamp(p.plotDisplayLinearTransfer, 0, static_cast<int>(WorkshopColor::transferFunctionCount()) - 1);
  if (p.sourceMode.empty()) p.sourceMode = "input";
  *out = std::move(p);
  return true;
}


bool parseSourceMessage(const std::string& line, SourcePayload* out) {
  if (!out || line.find("\"type\":\"source\"") == std::string::npos) return false;
  SourcePayload p{};
  extractUInt64(line, "seq", &p.seq);
  if (!extractQuoted(line, "senderId", &p.senderId)) return false;
  uint64_t ioSurfaceId = 0;
  if (!extractUInt64(line, "ioSurfaceId", &ioSurfaceId)) return false;
  p.ioSurfaceId = static_cast<uint32_t>(ioSurfaceId);
  extractInt(line, "slot", &p.slot);
  extractInt(line, "width", &p.width);
  extractInt(line, "height", &p.height);
  extractInt(line, "fullWidth", &p.fullWidth);
  extractInt(line, "fullHeight", &p.fullHeight);
  extractQuoted(line, "format", &p.format);
  extractUInt64(line, "readyValue", &p.readyValue);
  extractUInt64(line, "sequence", &p.sequence);
  extractUInt64(line, "contentHash", &p.contentHash);
  extractQuoted(line, "sharedEventHandle", &p.sharedEventHandleB64);
  extractInt(line, "inputPrimaries", &p.inputPrimaries);
  extractInt(line, "inputTransfer", &p.inputTransfer);
  extractQuoted(line, "quality", &p.quality);
  extractQuoted(line, "settingsKey", &p.settingsKey);
  if (p.width <= 0 || p.height <= 0 || p.ioSurfaceId == 0 || p.sharedEventHandleB64.empty()) return false;
  *out = std::move(p);
  return true;
}

bool parseInputCloudMessage(const std::string& line, InputCloudPayload* out) {
  if (!out || line.find("\"type\":\"input_cloud\"") == std::string::npos) return false;
  InputCloudPayload p{};
  extractUInt64(line, "seq", &p.seq);
  if (!extractQuoted(line, "senderId", &p.senderId)) return false;
  if (!extractQuoted(line, "quality", &p.quality)) return false;
  if (!extractQuoted(line, "paramHash", &p.paramHash)) return false;
  if (!extractQuoted(line, "settingsKey", &p.settingsKey)) return false;
  if (!extractQuoted(line, "points", &p.points)) return false;
  int resolution = 25;
  extractInt(line, "resolution", &resolution);
  p.resolution = resolution;
  *out = std::move(p);
  return true;
}

std::string cieViewerHandleIncomingLine(const std::string& line) {
  if (line.empty()) return std::string();
  if (line.find("\"type\":\"heartbeat\"") != std::string::npos) {
    gConnected.store(true);
    return heartbeatAckJson();
  }
  if (line.find("\"type\":\"bring_to_front\"") != std::string::npos) {
    gBringToFront.store(true);
    gConnected.store(true);
    logViewerEvent("Received bring_to_front.");
    return std::string();
  }
  if (line.find("\"type\":\"disconnect\"") != std::string::npos) {
    logViewerEvent("Received disconnect.");
    gConnected.store(false);
    return std::string();
  }
  if (line.find("\"type\":\"shutdown\"") != std::string::npos) {
    return std::string();
  }
  if (line.find("\"type\":\"params\"") != std::string::npos) {
    ResolvedPayload payload{};
    if (parseParamsMessage(line, &payload)) {
      std::lock_guard<std::mutex> lock(gMsgMutex);
      gPendingParamsMsg.line = line;
      gPendingParamsMsg.seq = payload.seq;
      gHasPendingParamsMsg = true;
    }
    return std::string();
  }
  if (line.find("\"type\":\"input_cloud\"") != std::string::npos) {
    InputCloudPayload payload{};
    if (parseInputCloudMessage(line, &payload)) {
      std::lock_guard<std::mutex> lock(gMsgMutex);
      gPendingCloudMsg.line = line;
      gPendingCloudMsg.seq = payload.seq;
      gHasPendingCloudMsg = true;
    }
    return std::string();
  }
  if (line.find("\"type\":\"source\"") != std::string::npos) {
    SourcePayload payload{};
    if (parseSourceMessage(line, &payload)) {
      std::lock_guard<std::mutex> lock(gMsgMutex);
      gPendingSourceMsg.line = line;
      gPendingSourceMsg.seq = payload.seq;
      gHasPendingSourceMsg = true;
    }
  }
  return std::string();
}

}

