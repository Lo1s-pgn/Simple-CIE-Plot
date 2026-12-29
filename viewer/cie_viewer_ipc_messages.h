#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

#include "cie_viewer_payload.h"
#include "cie_viewer_resident.h"

namespace cie_viewer {

struct PendingMessage {
  uint64_t seq = 0;
  std::string line;
};

extern std::mutex gMsgMutex;
extern PendingMessage gPendingParamsMsg;
extern PendingMessage gPendingCloudMsg;
extern PendingMessage gPendingSourceMsg;
extern bool gHasPendingParamsMsg;
extern bool gHasPendingCloudMsg;
extern bool gHasPendingSourceMsg;

extern std::atomic<int> gWindowVisible;
extern std::atomic<int> gWindowIconified;
extern std::atomic<int> gWindowFocused;
extern std::atomic<bool> gConnected;
extern std::atomic<bool> gBringToFront;

std::string heartbeatAckJson();
bool parseParamsMessage(const std::string& line, ResolvedPayload* out);
bool parseInputCloudMessage(const std::string& line, InputCloudPayload* out);
bool parseSourceMessage(const std::string& line, SourcePayload* out);
std::string cieViewerHandleIncomingLine(const std::string& line);

}

