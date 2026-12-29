#pragma once

#include <cstdint>
#include <string>

namespace CIE_plotMetal {

struct ProbeResult {
  bool available = false;
  bool queueReady = false;
  const char* deviceName = "";
};

enum ModifierFlags : uint32_t {
  ModifierFlagShift = 1u << 0,
  ModifierFlagControl = 1u << 1,
  ModifierFlagAlt = 1u << 2,
  ModifierFlagSuper = 1u << 3,
};

bool activateWindow(void* nativeWindow);
void* nativeGlContextFromGlfwWindow(void* glfwWindow);
uint32_t currentModifierFlags();
ProbeResult probe();

struct ResidentRemapParams {
  int diagramSpace = 0;
  int transferFunction = 0;
  bool highlightOverflow = false;
  bool useSceneDaniele = false;
  float dotBrightness = 2.5f;
  float pointAlpha = 1.0f;
  float overflowRgba[4] = {1.0f, 0.0f, 0.0f, 1.0f};
  float rgbToXyz[9] = {};
  float xyzToLinearSrgb[9] = {};
  float whiteXy[2] = {1.0f / 3.0f, 1.0f / 3.0f};
  float diagramOrigin[2] = {1.0f / 3.0f, 1.0f / 3.0f};
};

struct ResidentDrawParams {
  float mvp[16] = {};
  float pointSize = 2.0f;
  int viewportW = 1;
  int viewportH = 1;
};

struct ResidentSourceDesc {
  uint32_t ioSurfaceId = 0;
  int width = 0;
  int height = 0;
  uint64_t readyValue = 0;
  uint64_t sequence = 0;
  uint64_t contentHash = 0;
  std::string sharedEventHandleB64;
  int qualityPointBudget = 30000;
};

struct ResidentPlotStatus {
  bool active = false;
  bool plotReady = false;
  uint64_t sourceSequence = 0;
  uint64_t contentHash = 0;
  int sampleCount = 0;
  int remapKey = -1;
};

bool residentPathAvailable();
bool ingestResidentSource(const ResidentSourceDesc& desc, std::string* error);
bool updateResidentPlot(int remapKey,
                        const ResidentRemapParams& remap,
                        const ResidentDrawParams& draw,
                        ResidentPlotStatus* status,
                        std::string* error);
bool compositeResidentPlotToGl(void* nsglContext, int x, int y, int width, int height, std::string* error);
void releaseResidentPlot();

}
