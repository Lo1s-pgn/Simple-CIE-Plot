#include "CIE_plotCuda.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include <cuda_runtime.h>
#include <cuda_gl_interop.h>

#if defined(_WIN32)
#include <GL/gl.h>
#else
#include <GL/gl.h>
#endif

namespace CIE_plotCuda {
namespace detail {

struct CudaContext {
  bool ready = false;
  bool interopReady = false;
  std::string deviceName;
  std::string reason;
};

struct InputSampleKernelUniforms {
  int fullPointCount = 0;
  int visiblePointCount = 0;
};

struct CacheImpl {
  cudaGraphicsResource* vertsResource = nullptr;
  cudaGraphicsResource* colorsResource = nullptr;
  GLuint registeredVerts = 0;
  GLuint registeredColors = 0;
  size_t pointCapacity = 0;
};

struct SampleCacheImpl {
  cudaGraphicsResource* vertsResource = nullptr;
  cudaGraphicsResource* colorsResource = nullptr;
  GLuint registeredVerts = 0;
  GLuint registeredColors = 0;
  size_t pointCapacity = 0;
};

CudaContext& cudaContext() {
  static CudaContext ctx;
  return ctx;
}

const char* errorString(cudaError_t err) {
  return cudaGetErrorString(err);
}

bool ensureContext(std::string* error) {
  static std::once_flag once;
  CudaContext& ctx = cudaContext();
  std::call_once(once, []() {
    CudaContext& c = cudaContext();
    int deviceCount = 0;
    cudaError_t err = cudaGetDeviceCount(&deviceCount);
    if (err != cudaSuccess) {
      c.reason = std::string("cudaGetDeviceCount failed: ") + errorString(err);
      return;
    }
    if (deviceCount <= 0) {
      c.reason = "No CUDA devices found.";
      return;
    }

    unsigned int glCount = 0;
    int glDevices[8] = {};
    err = cudaGLGetDevices(&glCount, glDevices, 8, cudaGLDeviceListAll);
    if (err != cudaSuccess || glCount == 0) {
      c.reason = std::string("CUDA-GL interop probe failed: ") + errorString(err == cudaSuccess ? cudaErrorUnknown : err);
      return;
    }

    const int device = glDevices[0];
    err = cudaSetDevice(device);
    if (err != cudaSuccess) {
      c.reason = std::string("cudaSetDevice failed: ") + errorString(err);
      return;
    }
    err = cudaFree(0);
    if (err != cudaSuccess) {
      c.reason = std::string("CUDA warm-up failed: ") + errorString(err);
      return;
    }

    cudaDeviceProp prop{};
    err = cudaGetDeviceProperties(&prop, device);
    if (err != cudaSuccess) {
      c.reason = std::string("cudaGetDeviceProperties failed: ") + errorString(err);
      return;
    }
    c.deviceName = prop.name;
    c.interopReady = true;
    c.ready = true;
  });

  if (!ctx.ready && error) *error = ctx.reason;
  return ctx.ready;
}

void releaseImpl(CacheImpl* impl) {
  if (!impl) return;
  if (impl->vertsResource) cudaGraphicsUnregisterResource(impl->vertsResource);
  if (impl->colorsResource) cudaGraphicsUnregisterResource(impl->colorsResource);
  delete impl;
}

void releaseSampleImpl(SampleCacheImpl* impl) {
  if (!impl) return;
  if (impl->vertsResource) cudaGraphicsUnregisterResource(impl->vertsResource);
  if (impl->colorsResource) cudaGraphicsUnregisterResource(impl->colorsResource);
  delete impl;
}

template <typename CacheT>
void releaseCache(CacheT* cache) {
  if (!cache) return;
  releaseImpl(reinterpret_cast<CacheImpl*>(cache->internal));
  cache->internal = nullptr;
  cache->builtSerial = 0;
  cache->pointCount = 0;
  cache->available = false;
}

template <typename CacheT>
SampleCacheImpl* ensureSampleImpl(CacheT* cache) {
  if (!cache) return nullptr;
  if (!cache->internal) cache->internal = new SampleCacheImpl();
  return reinterpret_cast<SampleCacheImpl*>(cache->internal);
}

template <typename CacheT>
void releaseSampleCache(CacheT* cache) {
  if (!cache) return;
  releaseSampleImpl(reinterpret_cast<SampleCacheImpl*>(cache->internal));
  cache->internal = nullptr;
  cache->builtSerial = 0;
  cache->pointCount = 0;
  cache->available = false;
}

bool ensureSampleRegistered(GLuint verts, GLuint colors, size_t pointCapacity, SampleCacheImpl* impl, std::string* error) {
  if (!impl || verts == 0 || colors == 0) {
    if (error) *error = "Missing GL sample buffers for CUDA interop.";
    return false;
  }
  if (impl->registeredVerts == verts && impl->registeredColors == colors &&
      impl->pointCapacity == pointCapacity && impl->vertsResource && impl->colorsResource) {
    return true;
  }
  if (impl->vertsResource) {
    cudaGraphicsUnregisterResource(impl->vertsResource);
    impl->vertsResource = nullptr;
  }
  if (impl->colorsResource) {
    cudaGraphicsUnregisterResource(impl->colorsResource);
    impl->colorsResource = nullptr;
  }

  cudaError_t err = cudaGraphicsGLRegisterBuffer(&impl->vertsResource, verts, cudaGraphicsRegisterFlagsWriteDiscard);
  if (err != cudaSuccess) {
    if (error) *error = std::string("Failed to register CUDA sampled verts buffer: ") + errorString(err);
    return false;
  }
  err = cudaGraphicsGLRegisterBuffer(&impl->colorsResource, colors, cudaGraphicsRegisterFlagsWriteDiscard);
  if (err != cudaSuccess) {
    cudaGraphicsUnregisterResource(impl->vertsResource);
    impl->vertsResource = nullptr;
    if (error) *error = std::string("Failed to register CUDA sampled colors buffer: ") + errorString(err);
    return false;
  }
  impl->registeredVerts = verts;
  impl->registeredColors = colors;
  impl->pointCapacity = pointCapacity;
  return true;
}

__global__ void inputSampleKernel(float* dstVerts,
                                  float* dstColors,
                                  const float* srcVerts,
                                  const float* srcColors,
                                  InputSampleKernelUniforms u) {
  const unsigned int index = blockIdx.x * blockDim.x + threadIdx.x;
  const unsigned int visible = static_cast<unsigned int>(max(u.visiblePointCount, 0));
  const unsigned int full = static_cast<unsigned int>(max(u.fullPointCount, 0));
  if (index >= visible) return;
  unsigned int srcIndex = 0u;
  if (visible > 1u && full > 1u) {
    const float t = static_cast<float>(index) / static_cast<float>(visible - 1u);
    srcIndex = static_cast<unsigned int>(floorf(t * static_cast<float>(full - 1u) + 0.5f));
    srcIndex = min(srcIndex, full - 1u);
  }
  const unsigned int srcVertBase = srcIndex * 3u;
  const unsigned int srcColorBase = srcIndex * 4u;
  const unsigned int dstVertBase = index * 3u;
  const unsigned int dstColorBase = index * 4u;
  dstVerts[dstVertBase + 0u] = srcVerts[srcVertBase + 0u];
  dstVerts[dstVertBase + 1u] = srcVerts[srcVertBase + 1u];
  dstVerts[dstVertBase + 2u] = srcVerts[srcVertBase + 2u];
  dstColors[dstColorBase + 0u] = srcColors[srcColorBase + 0u];
  dstColors[dstColorBase + 1u] = srcColors[srcColorBase + 1u];
  dstColors[dstColorBase + 2u] = srcColors[srcColorBase + 2u];
  dstColors[dstColorBase + 3u] = srcColors[srcColorBase + 3u];
}

void launchInputSample(float* dstVerts,
                       float* dstColors,
                       const float* srcVerts,
                       const float* srcColors,
                       InputSampleKernelUniforms uniforms,
                       unsigned int blocks) {
  inputSampleKernel<<<blocks, 256u>>>(dstVerts, dstColors, srcVerts, srcColors, uniforms);
}

}  // namespace detail

ProbeResult probe() {
  ProbeResult result{};
  std::string error;
  result.available = detail::ensureContext(&error);
  detail::CudaContext& ctx = detail::cudaContext();
  result.interopReady = ctx.interopReady;
  result.deviceName = ctx.deviceName.c_str();
  result.reason = ctx.reason.c_str();
  return result;
}

StartupValidationResult validateStartup() {
  StartupValidationResult result{};
  std::string error;
  if (!detail::ensureContext(&error)) {
    result.reason = error.empty() ? std::string("CUDA context unavailable.") : error;
    return result;
  }
  result.ready = true;
  return result;
}

void releaseOverlayCache(OverlayCache* cache) {
  detail::releaseCache(cache);
}

void releaseInputCache(InputCache* cache) {
  detail::releaseCache(cache);
}

void releaseInputSampleCache(InputSampleCache* cache) {
  detail::releaseSampleCache(cache);
}

bool buildInputSampledMesh(InputCache* sourceCache,
                           InputSampleCache* sampleCache,
                           const InputSampleRequest& request,
                           unsigned long long serial,
                           std::string* error) {
  if (!sourceCache || !sampleCache || sourceCache->verts == 0 || sourceCache->colors == 0 ||
      sampleCache->verts == 0 || sampleCache->colors == 0) {
    if (error) *error = "CUDA sampled input cache is missing GL buffers.";
    return false;
  }
  if (request.visiblePointCount <= 0 || request.fullPointCount <= 0) {
    if (error) *error = "Invalid CUDA input thinning request.";
    return false;
  }
  std::string localError;
  if (!detail::ensureContext(&localError)) {
    if (error) *error = localError;
    return false;
  }
  detail::CacheImpl* sourceImpl = reinterpret_cast<detail::CacheImpl*>(sourceCache->internal);
  if (!sourceImpl || !sourceImpl->vertsResource || !sourceImpl->colorsResource) {
    if (error) *error = "CUDA source mesh is not registered for thinning.";
    return false;
  }
  detail::SampleCacheImpl* sampleImpl = detail::ensureSampleImpl(sampleCache);
  if (!sampleImpl) {
    if (error) *error = "Failed to allocate CUDA sampled cache.";
    return false;
  }
  const size_t visiblePointCount = static_cast<size_t>(request.visiblePointCount);
  if (!detail::ensureSampleRegistered(sampleCache->verts, sampleCache->colors, visiblePointCount, sampleImpl, &localError)) {
    if (error) *error = localError;
    return false;
  }

  std::array<cudaGraphicsResource*, 4> resources = {
      sourceImpl->vertsResource,
      sourceImpl->colorsResource,
      sampleImpl->vertsResource,
      sampleImpl->colorsResource
  };
  cudaError_t err = cudaGraphicsMapResources(static_cast<int>(resources.size()), resources.data(), 0);
  if (err != cudaSuccess) {
    if (error) *error = std::string("Failed to map CUDA thinning resources: ") + detail::errorString(err);
    return false;
  }

  float* srcVerts = nullptr;
  float* srcColors = nullptr;
  float* dstVerts = nullptr;
  float* dstColors = nullptr;
  size_t srcVertsBytes = 0;
  size_t srcColorsBytes = 0;
  size_t dstVertsBytes = 0;
  size_t dstColorsBytes = 0;
  err = cudaGraphicsResourceGetMappedPointer(reinterpret_cast<void**>(&srcVerts), &srcVertsBytes, sourceImpl->vertsResource);
  if (err == cudaSuccess) err = cudaGraphicsResourceGetMappedPointer(reinterpret_cast<void**>(&srcColors), &srcColorsBytes, sourceImpl->colorsResource);
  if (err == cudaSuccess) err = cudaGraphicsResourceGetMappedPointer(reinterpret_cast<void**>(&dstVerts), &dstVertsBytes, sampleImpl->vertsResource);
  if (err == cudaSuccess) err = cudaGraphicsResourceGetMappedPointer(reinterpret_cast<void**>(&dstColors), &dstColorsBytes, sampleImpl->colorsResource);
  if (err != cudaSuccess) {
    cudaGraphicsUnmapResources(static_cast<int>(resources.size()), resources.data(), 0);
    if (error) *error = std::string("Failed to access CUDA thinning buffers: ") + detail::errorString(err);
    return false;
  }

  const unsigned int threads = 256u;
  const unsigned int blocks = static_cast<unsigned int>((visiblePointCount + threads - 1u) / threads);
  InputSampleKernelUniforms uniforms{};
  uniforms.fullPointCount = request.fullPointCount;
  uniforms.visiblePointCount = request.visiblePointCount;
  launchInputSample(dstVerts, dstColors, srcVerts, srcColors, uniforms, blocks);
  err = cudaGetLastError();
  if (err == cudaSuccess) err = cudaDeviceSynchronize();
  cudaGraphicsUnmapResources(static_cast<int>(resources.size()), resources.data(), 0);
  if (err != cudaSuccess) {
    if (error) *error = std::string("CUDA thinning kernel failed: ") + detail::errorString(err);
    return false;
  }

  sampleCache->builtSerial = serial;
  sampleCache->pointCount = request.visiblePointCount;
  sampleCache->available = true;
  return true;
}

}  // namespace CIE_plotCuda
