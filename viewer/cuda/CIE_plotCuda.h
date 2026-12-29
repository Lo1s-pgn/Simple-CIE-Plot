#pragma once

#include <string>
#include <vector>

namespace CIE_plotCuda {

struct ProbeResult {
  bool available = false;
  bool interopReady = false;
  const char* deviceName = "";
  const char* reason = "";
};

struct StartupValidationResult {
  bool ready = false;
  std::string reason;
};

struct InputSampleRequest {
  int fullPointCount = 0;
  int visiblePointCount = 0;
};

struct OverlayCache {
  unsigned int verts = 0;
  unsigned int colors = 0;
  unsigned long long builtSerial = 0;
  int pointCount = 0;
  bool available = false;
  void* internal = nullptr;
};

struct InputCache {
  unsigned int verts = 0;
  unsigned int colors = 0;
  unsigned long long builtSerial = 0;
  int pointCount = 0;
  bool available = false;
  void* internal = nullptr;
};

struct InputSampleCache {
  unsigned int verts = 0;
  unsigned int colors = 0;
  unsigned long long builtSerial = 0;
  int pointCount = 0;
  bool available = false;
  void* internal = nullptr;
};

ProbeResult probe();
StartupValidationResult validateStartup();
void releaseOverlayCache(OverlayCache* cache);
void releaseInputCache(InputCache* cache);
void releaseInputSampleCache(InputSampleCache* cache);
bool buildInputSampledMesh(InputCache* sourceCache,
                           InputSampleCache* sampleCache,
                           const InputSampleRequest& request,
                           unsigned long long serial,
                           std::string* error);

}

