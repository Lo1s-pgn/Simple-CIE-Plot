#include "cie_viewer_mesh.h"

#include "cie_viewer_log.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_DYNAMIC_DRAW
#define GL_DYNAMIC_DRAW 0x88E8
#endif

#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
#include "cuda/CIE_plotCuda.h"
#endif

namespace cie_viewer {

uint64_t nextMeshSerial() {
  static std::atomic<uint64_t> serial{1u};
  return serial.fetch_add(1u, std::memory_order_relaxed);
}

void releasePointBufferCache(PointBufferCache* cache) {
  if (!cache) return;
  const ViewerGlBufferApi& api = viewerGlBufferApi();
  if (api.available) {
    GLuint buffers[2] = {cache->verts, cache->colors};
    GLuint toDelete[2] = {};
    GLsizei count = 0;
    for (GLuint id : buffers) {
      if (id != 0) toDelete[count++] = id;
    }
    if (count > 0) api.deleteBuffers(count, toDelete);
    api.bindBuffer(GL_ARRAY_BUFFER, 0);
  }
  *cache = PointBufferCache{};
}

#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
void releaseOverlayCudaCache(OverlayCudaCache* cache) {
  if (!cache) return;
  CIE_plotCuda::releaseOverlayCache(reinterpret_cast<CIE_plotCuda::OverlayCache*>(cache));
  const ViewerGlBufferApi& bufferApi = viewerGlBufferApi();
  if (bufferApi.available) {
    GLuint buffers[2] = {cache->verts, cache->colors};
    GLuint toDelete[2] = {};
    GLsizei count = 0;
    for (GLuint id : buffers) {
      if (id != 0) toDelete[count++] = id;
    }
    if (count > 0) bufferApi.deleteBuffers(count, toDelete);
    bufferApi.bindBuffer(GL_ARRAY_BUFFER, 0);
  }
  *cache = OverlayCudaCache{};
}

void releaseInputCloudCudaCache(InputCloudCudaCache* cache) {
  if (!cache) return;
  CIE_plotCuda::releaseInputCache(reinterpret_cast<CIE_plotCuda::InputCache*>(cache));
  const ViewerGlBufferApi& bufferApi = viewerGlBufferApi();
  if (bufferApi.available) {
    GLuint buffers[2] = {cache->verts, cache->colors};
    GLuint toDelete[2] = {};
    GLsizei count = 0;
    for (GLuint id : buffers) {
      if (id != 0) toDelete[count++] = id;
    }
    if (count > 0) bufferApi.deleteBuffers(count, toDelete);
    bufferApi.bindBuffer(GL_ARRAY_BUFFER, 0);
  }
  *cache = InputCloudCudaCache{};
}

void releaseInputCloudSampleCudaCache(InputCloudSampleCudaCache* cache) {
  if (!cache) return;
  CIE_plotCuda::releaseInputSampleCache(reinterpret_cast<CIE_plotCuda::InputSampleCache*>(cache));
  const ViewerGlBufferApi& bufferApi = viewerGlBufferApi();
  if (bufferApi.available) {
    GLuint buffers[2] = {cache->verts, cache->colors};
    GLuint toDelete[2] = {};
    GLsizei count = 0;
    for (GLuint id : buffers) {
      if (id != 0) toDelete[count++] = id;
    }
    if (count > 0) bufferApi.deleteBuffers(count, toDelete);
    bufferApi.bindBuffer(GL_ARRAY_BUFFER, 0);
  }
  *cache = InputCloudSampleCudaCache{};
}
#endif

bool ensurePointBufferCacheUploaded(const MeshData& mesh, PointBufferCache* cache) {
  if (!cache) return false;
  const ViewerGlBufferApi& api = viewerGlBufferApi();
  if (!api.available || mesh.pointVerts.empty() || mesh.pointColors.empty()) return false;
  if (cache->uploadedSerial == mesh.serial && cache->verts != 0 && cache->colors != 0) return true;
  if (cache->verts == 0) api.genBuffers(1, &cache->verts);
  if (cache->colors == 0) api.genBuffers(1, &cache->colors);
  if (cache->verts == 0 || cache->colors == 0) return false;
  api.bindBuffer(GL_ARRAY_BUFFER, cache->verts);
  api.bufferData(GL_ARRAY_BUFFER,
                 static_cast<ViewerGLsizeiptr>(mesh.pointVerts.size() * sizeof(float)),
                 mesh.pointVerts.data(),
                 GL_DYNAMIC_DRAW);
  api.bindBuffer(GL_ARRAY_BUFFER, cache->colors);
  api.bufferData(GL_ARRAY_BUFFER,
                 static_cast<ViewerGLsizeiptr>(mesh.pointColors.size() * sizeof(float)),
                 mesh.pointColors.data(),
                 GL_DYNAMIC_DRAW);
  api.bindBuffer(GL_ARRAY_BUFFER, 0);
  cache->uploadedSerial = mesh.serial;
  return true;
}

std::string pointDrawSourceLabel(bool useInputCudaBuffers,
                                 bool usePointBuffers,
                                 bool useSampledCudaBuffers,
                                 bool useSampledCpuArrays,
                                 bool hasCpuArrays) {
  if (useSampledCudaBuffers) return "cuda-sampled";
  if (useSampledCpuArrays) return "cpu-sampled-array";
  if (useInputCudaBuffers) return "cuda-compute-input";
  if (usePointBuffers) return "gl-buffer";
  if (hasCpuArrays) return "cpu-array";
  return "none";
}

}
