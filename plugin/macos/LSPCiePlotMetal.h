#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace CIE_plotMetal {

struct SourcePublishResult {
  bool success = false;
  uint32_t ioSurfaceId = 0;
  int slot = 0;
  int width = 0;
  int height = 0;
  int fullWidth = 0;
  int fullHeight = 0;
  uint64_t readyValue = 0;
  uint64_t sequence = 0;
  uint64_t contentHash = 0;
  std::string sharedEventHandleB64;
  std::string format;
};

bool copyHostBuffers(
    const void* srcMetalBuffer,
    void* dstMetalBuffer,
    int width,
    int height,
    size_t srcRowBytes,
    size_t dstRowBytes,
    int originX,
    int originY,
    void* metalCommandQueue,
    const float* overlayPixels,
    int overlayX,
    int overlayY,
    int overlayWidth,
    int overlayHeight);

bool copyHostBuffersReadback(
    const void* srcMetalBuffer,
    void* dstMetalBuffer,
    int width,
    int height,
    size_t srcRowBytes,
    size_t dstRowBytes,
    int originX,
    int originY,
    void* metalCommandQueue,
    float* readbackSrc,
    size_t readbackSrcRowBytes);

bool publishResidentSource(
    const void* srcMetalBuffer,
    void* dstMetalBuffer,
    int renderWidth,
    int renderHeight,
    size_t srcRowBytes,
    size_t dstRowBytes,
    int renderOriginX,
    int renderOriginY,
    void* metalCommandQueue,
    int fullWidth,
    int fullHeight,
    int fullOriginX,
    int fullOriginY,
    int qualityIndex,
    uint64_t contentHash,
    SourcePublishResult* out);

void resetResidentSourcePublisher();

}

