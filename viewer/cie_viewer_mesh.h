#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "cie_viewer_gl_api.h"

namespace cie_viewer {

struct MeshData {
  int resolution = 25;
  std::string quality = "Low";
  std::string paramHash;
  uint64_t serial = 0;
  std::vector<float> pointVerts;
  std::vector<float> pointColors;
  size_t pointCount = 0;
};

uint64_t nextMeshSerial();

struct PointBufferCache {
  GLuint verts = 0;
  GLuint colors = 0;
  uint64_t uploadedSerial = 0;
};

#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
struct OverlayCudaCache {
  GLuint verts = 0;
  GLuint colors = 0;
  uint64_t builtSerial = 0;
  GLsizei pointCount = 0;
  bool available = false;
  void* internal = nullptr;
};

struct InputCloudCudaCache {
  GLuint verts = 0;
  GLuint colors = 0;
  uint64_t builtSerial = 0;
  GLsizei pointCount = 0;
  bool available = false;
  void* internal = nullptr;
};

struct InputCloudSampleCudaCache {
  GLuint verts = 0;
  GLuint colors = 0;
  uint64_t builtSerial = 0;
  GLsizei pointCount = 0;
  bool available = false;
  void* internal = nullptr;
};
#endif

struct PointSelectionSpec {
  uint64_t sourceSerial = 0;
  size_t fullPointCount = 0;
  size_t visiblePointCount = 0;
  bool needsThinning = false;
};

struct PointDrawBuffers {
  GLuint verts = 0;
  GLuint colors = 0;
  size_t pointCount = 0;
  uint64_t sourceSerial = 0;
  size_t visiblePointCount = 0;
  bool available = false;
  std::vector<float> cpuVerts;
  std::vector<float> cpuColors;
};

void releasePointBufferCache(PointBufferCache* cache);
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
void releaseOverlayCudaCache(OverlayCudaCache* cache);
void releaseInputCloudCudaCache(InputCloudCudaCache* cache);
void releaseInputCloudSampleCudaCache(InputCloudSampleCudaCache* cache);
#endif

bool ensurePointBufferCacheUploaded(const MeshData& mesh, PointBufferCache* cache);

std::string pointDrawSourceLabel(bool useInputCudaBuffers,
                                 bool usePointBuffers,
                                 bool useSampledCudaBuffers,
                                 bool useSampledCpuArrays,
                                 bool hasCpuArrays);

}
