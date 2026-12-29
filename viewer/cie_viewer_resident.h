#pragma once

#include <cstdint>
#include <string>

#include "cie_viewer_payload.h"

#if defined(__APPLE__)
#include "metal/CIE_plotMetal.h"
#endif

namespace cie_viewer {

struct SourcePayload {
  uint64_t seq = 0;
  std::string senderId;
  uint32_t ioSurfaceId = 0;
  int slot = 0;
  int width = 0;
  int height = 0;
  int fullWidth = 0;
  int fullHeight = 0;
  std::string format;
  uint64_t readyValue = 0;
  uint64_t sequence = 0;
  uint64_t contentHash = 0;
  std::string sharedEventHandleB64;
  int inputPrimaries = 0;
  int inputTransfer = 0;
  std::string quality;
  std::string settingsKey;
};

struct ResidentState {
  bool active = false;
  bool plotReady = false;
  bool needsResample = false;
  bool needsRemap = false;
  SourcePayload source{};
  uint64_t cachedSequence = 0;
  uint64_t cachedContentHash = 0;
  int cachedRemapKey = -1;
  int sampleCount = 0;
  uint64_t lastSourceSeq = 0;
};

int makeResidentRemapKey(const ResolvedPayload& payload, int diagramChoice, bool highlightNegatives, float dotBrightness);

bool sourceMatchesResolved(const ResolvedPayload& resolved, const SourcePayload& source);

#if defined(__APPLE__)
CIE_plotMetal::ResidentRemapParams buildResidentRemapParams(const ResolvedPayload& payload,
                                                            int diagramChoice,
                                                            bool highlightNegatives,
                                                            float dotBrightness,
                                                            float pointAlpha);
void buildResidentDrawParams(const float* modelView16,
                             const float* projection16,
                             float pointSize,
                             int viewportW,
                             int viewportH,
                             CIE_plotMetal::ResidentDrawParams* out);
#endif

}

