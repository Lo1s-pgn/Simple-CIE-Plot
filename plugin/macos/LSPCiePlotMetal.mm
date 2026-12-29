#include "LSPCiePlotMetal.h"

#include "cie_plot_iosurface_share.h"
#include "cie_plot_resident_ipc.h"

#if defined(__APPLE__)

#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>
#import <Metal/Metal.h>
#import <CoreVideo/CoreVideo.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <mutex>

namespace CIE_plotMetal {

namespace {

inline size_t packedRowBytesForWidth(int width) {
  return static_cast<size_t>(width) * 4u * sizeof(float);
}

inline size_t offsetForOrigin(size_t rowBytes, int originX, int originY) {
  return static_cast<size_t>(originY) * rowBytes + static_cast<size_t>(originX) * 4u * sizeof(float);
}

bool encodeCopyRows(
    id<MTLBlitCommandEncoder> blit,
    id<MTLBuffer> src,
    id<MTLBuffer> dst,
    size_t srcOffset,
    size_t dstOffset,
    size_t srcRowBytes,
    size_t dstRowBytes,
    int width,
    int height) {
  const size_t packedRowBytes = packedRowBytesForWidth(width);
  if (packedRowBytes == 0 || height <= 0) return false;
  for (int y = 0; y < height; ++y) {
    const size_t srcRowOffset = srcOffset + static_cast<size_t>(y) * srcRowBytes;
    const size_t dstRowOffset = dstOffset + static_cast<size_t>(y) * dstRowBytes;
    [blit copyFromBuffer:src sourceOffset:srcRowOffset toBuffer:dst destinationOffset:dstRowOffset size:packedRowBytes];
  }
  return true;
}

bool validateRows(int width, int height, size_t srcRowBytes, size_t dstRowBytes) {
  if (width <= 0 || height <= 0) return false;
  const size_t packedRowBytes = packedRowBytesForWidth(width);
  return srcRowBytes >= packedRowBytes && dstRowBytes >= packedRowBytes;
}

void fitProxyDimensions(int fullWidth, int fullHeight, int maxEdge, int* outW, int* outH) {
  if (!outW || !outH || fullWidth <= 0 || fullHeight <= 0 || maxEdge <= 0) return;
  const float scale = static_cast<float>(maxEdge) / static_cast<float>(std::max(fullWidth, fullHeight));
  if (scale >= 1.0f) {
    *outW = fullWidth;
    *outH = fullHeight;
    return;
  }
  *outW = std::max(1, static_cast<int>(std::lround(static_cast<float>(fullWidth) * scale)));
  *outH = std::max(1, static_cast<int>(std::lround(static_cast<float>(fullHeight) * scale)));
}

struct ResidentSlot {
  IOSurfaceRef surface = nullptr;
  id<MTLTexture> texture = nil;
  int width = 0;
  int height = 0;
};

struct ResidentPublisher {
  std::mutex mutex;
  id<MTLDevice> device = nil;
  id<MTLSharedEvent> sharedEvent = nil;
  id<MTLLibrary> library = nil;
  id<MTLComputePipelineState> packPipeline = nil;
  std::string sharedEventHandleB64;
  ResidentSlot slots[CiePlotResident::kSourceSlotCount]{};
  int writeSlot = 0;
  uint64_t sequence = 0;
  uint64_t readyValue = 1;
  bool initialized = false;
  std::string initError;
};

const char* kPackKernelSource = R"MSL(
#include <metal_stdlib>
using namespace metal;

struct PackUniforms {
  uint srcWidth;
  uint srcHeight;
  uint srcRowFloat4;
  uint originX;
  uint originY;
  uint dstWidth;
  uint dstHeight;
};

kernel void packProxyKernel(const device float4* src [[buffer(0)]],
                            texture2d<half, access::write> dst [[texture(0)]],
                            constant PackUniforms& u [[buffer(1)]],
                            uint2 gid [[thread_position_in_grid]]) {
  if (gid.x >= u.dstWidth || gid.y >= u.dstHeight) return;
  if (u.srcWidth == 0u || u.srcHeight == 0u) return;
  const float fx = (float(gid.x) + 0.5) / float(u.dstWidth);
  const float fy = (float(gid.y) + 0.5) / float(u.dstHeight);
  const uint sx = u.originX + min(uint(fx * float(u.srcWidth)), u.srcWidth - 1u);
  const uint sy = u.originY + min(uint(fy * float(u.srcHeight)), u.srcHeight - 1u);
  const float4 p = src[sy * u.srcRowFloat4 + sx];
  dst.write(half4(p), gid);
}
)MSL";

ResidentPublisher& residentPublisher() {
  static ResidentPublisher pub;
  return pub;
}

bool ensureResidentPublisher(id<MTLDevice> device, std::string* error) {
  ResidentPublisher& pub = residentPublisher();
  std::lock_guard<std::mutex> lock(pub.mutex);
  if (pub.initialized) return pub.sharedEvent != nil;
  if (device == nil) {
    pub.initError = "No Metal device for resident publisher.";
    if (error) *error = pub.initError;
    return false;
  }
  pub.device = device;
  pub.sharedEvent = [device newSharedEvent];
  if (pub.sharedEvent == nil) {
    pub.initError = "Failed to create MTLSharedEvent.";
    if (error) *error = pub.initError;
    return false;
  }
  NSError* libraryError = nil;
  pub.library = [device newLibraryWithSource:[NSString stringWithUTF8String:kPackKernelSource]
                                     options:nil
                                       error:&libraryError];
  if (pub.library == nil) {
    pub.initError = libraryError != nil ? [[libraryError localizedDescription] UTF8String]
                                        : "Failed to compile resident pack kernel.";
    if (error) *error = pub.initError;
    return false;
  }
  id<MTLFunction> packFn = [pub.library newFunctionWithName:@"packProxyKernel"];
  if (packFn == nil) {
    pub.initError = "Missing packProxyKernel.";
    if (error) *error = pub.initError;
    return false;
  }
  NSError* pipelineError = nil;
  pub.packPipeline = [device newComputePipelineStateWithFunction:packFn error:&pipelineError];
  if (pub.packPipeline == nil) {
    pub.initError = pipelineError != nil ? [[pipelineError localizedDescription] UTF8String]
                                         : "Failed to create pack pipeline.";
    if (error) *error = pub.initError;
    return false;
  }
  @autoreleasepool {
    MTLSharedEventHandle* handle = [pub.sharedEvent newSharedEventHandle];
    if (handle == nil) {
      pub.initError = "Failed to export MTLSharedEvent handle.";
      if (error) *error = pub.initError;
      return false;
    }
    NSError* archiveError = nil;
    NSData* data = [NSKeyedArchiver archivedDataWithRootObject:handle requiringSecureCoding:YES error:&archiveError];
    if (data == nil) {
      pub.initError = archiveError != nil ? [[archiveError localizedDescription] UTF8String] : "Failed to archive shared event handle.";
      if (error) *error = pub.initError;
      return false;
    }
    const char* encoded = [[data base64EncodedStringWithOptions:0] UTF8String];
    pub.sharedEventHandleB64 = encoded != nullptr ? encoded : "";
  }
  pub.initialized = true;
  return true;
}

bool ensureResidentSlot(ResidentPublisher& pub, int slotIndex, int width, int height) {
  if (slotIndex < 0 || slotIndex >= CiePlotResident::kSourceSlotCount || width <= 0 || height <= 0) return false;
  ResidentSlot& slot = pub.slots[slotIndex];
  if (slot.surface != nullptr && slot.width == width && slot.height == height && slot.texture != nil) {
    return true;
  }
  if (slot.texture != nil) {
    slot.texture = nil;
  }
  if (slot.surface != nullptr) {
    CFRelease(slot.surface);
    slot.surface = nullptr;
  }
  const size_t bytesPerRow = static_cast<size_t>(width) * 8u;
  NSDictionary* props = @{
    (NSString*)kIOSurfaceWidth : @(width),
    (NSString*)kIOSurfaceHeight : @(height),
    (NSString*)kIOSurfaceBytesPerElement : @(8),
    (NSString*)kIOSurfaceBytesPerRow : @(bytesPerRow),
    (NSString*)kIOSurfacePixelFormat : @(kCVPixelFormatType_64RGBAHalf),
  };
  IOSurfaceRef surface = IOSurfaceCreate((__bridge CFDictionaryRef)props);
  if (surface == nullptr) return false;
  MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float
                                                                                  width:width
                                                                                 height:height
                                                                              mipmapped:NO];
  desc.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsageRenderTarget;
  desc.storageMode = MTLStorageModeShared;
  id<MTLTexture> texture = [pub.device newTextureWithDescriptor:desc iosurface:surface plane:0];
  if (texture == nil) {
    CFRelease(surface);
    return false;
  }
  slot.surface = surface;
  slot.texture = texture;
  slot.width = width;
  slot.height = height;
  return true;
}

}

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
    int overlayHeight) {
  if (!srcMetalBuffer || !dstMetalBuffer || !metalCommandQueue) return false;
  if (!validateRows(width, height, srcRowBytes, dstRowBytes)) return false;

  id<MTLCommandQueue> queue = (__bridge id<MTLCommandQueue>)metalCommandQueue;
  id<MTLBuffer> src = (__bridge id<MTLBuffer>)srcMetalBuffer;
  id<MTLBuffer> dst = (__bridge id<MTLBuffer>)dstMetalBuffer;
  if (queue == nil || src == nil || dst == nil) return false;
  id<MTLDevice> device = queue.device;
  if (device == nil) return false;

  id<MTLCommandBuffer> cmd = [queue commandBuffer];
  if (cmd == nil) return false;
  id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];
  if (blit == nil) return false;

  const size_t srcOffset = offsetForOrigin(srcRowBytes, originX, originY);
  const size_t dstOffset = offsetForOrigin(dstRowBytes, originX, originY);
  if (!encodeCopyRows(blit, src, dst, srcOffset, dstOffset, srcRowBytes, dstRowBytes, width, height)) {
    [blit endEncoding];
    return false;
  }
  if (overlayPixels != nullptr && overlayWidth > 0 && overlayHeight > 0) {
    const size_t overlayPackedRowBytes = packedRowBytesForWidth(overlayWidth);
    const size_t overlayBytes = overlayPackedRowBytes * static_cast<size_t>(overlayHeight);
    id<MTLBuffer> overlayBuffer =
        [device newBufferWithBytes:overlayPixels length:overlayBytes options:MTLResourceStorageModeShared];
    if (overlayBuffer == nil) {
      [blit endEncoding];
      return false;
    }
    const size_t overlayDstOffset = offsetForOrigin(dstRowBytes, overlayX, overlayY);
    if (!encodeCopyRows(blit, overlayBuffer, dst, 0, overlayDstOffset, overlayPackedRowBytes, dstRowBytes, overlayWidth, overlayHeight)) {
      [blit endEncoding];
      return false;
    }
  }
  [blit endEncoding];
  [cmd commit];
  return true;
}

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
    size_t readbackSrcRowBytes) {
  if (!srcMetalBuffer || !dstMetalBuffer || !metalCommandQueue || !readbackSrc) return false;
  if (!validateRows(width, height, srcRowBytes, dstRowBytes)) return false;
  if (readbackSrcRowBytes < packedRowBytesForWidth(width)) return false;

  id<MTLCommandQueue> queue = (__bridge id<MTLCommandQueue>)metalCommandQueue;
  id<MTLBuffer> src = (__bridge id<MTLBuffer>)srcMetalBuffer;
  id<MTLBuffer> dst = (__bridge id<MTLBuffer>)dstMetalBuffer;
  if (queue == nil || src == nil || dst == nil) return false;

  id<MTLDevice> device = queue.device;
  if (device == nil) return false;

  const size_t readbackBytes = readbackSrcRowBytes * static_cast<size_t>(height);
  id<MTLBuffer> readbackBuffer =
      [device newBufferWithLength:readbackBytes options:MTLResourceStorageModeShared];
  if (readbackBuffer == nil) return false;

  id<MTLCommandBuffer> cmd = [queue commandBuffer];
  if (cmd == nil) return false;
  id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];
  if (blit == nil) return false;

  const size_t srcOffset = offsetForOrigin(srcRowBytes, originX, originY);
  const size_t dstOffset = offsetForOrigin(dstRowBytes, originX, originY);
  if (!encodeCopyRows(blit, src, dst, srcOffset, dstOffset, srcRowBytes, dstRowBytes, width, height)) {
    [blit endEncoding];
    return false;
  }
  if (!encodeCopyRows(blit, src, readbackBuffer, srcOffset, 0, srcRowBytes, readbackSrcRowBytes, width, height)) {
    [blit endEncoding];
    return false;
  }
  [blit endEncoding];
  [cmd commit];
  [cmd waitUntilCompleted];
  if (cmd.status != MTLCommandBufferStatusCompleted) return false;

  std::memcpy(readbackSrc, readbackBuffer.contents, readbackBytes);
  return true;
}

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
    SourcePublishResult* out) {
  if (!srcMetalBuffer || !dstMetalBuffer || !metalCommandQueue || !out || fullWidth <= 0 || fullHeight <= 0) return false;
  if (!validateRows(renderWidth, renderHeight, srcRowBytes, dstRowBytes)) return false;

  id<MTLCommandQueue> queue = (__bridge id<MTLCommandQueue>)metalCommandQueue;
  id<MTLBuffer> src = (__bridge id<MTLBuffer>)srcMetalBuffer;
  id<MTLBuffer> dst = (__bridge id<MTLBuffer>)dstMetalBuffer;
  if (queue == nil || src == nil || dst == nil) return false;
  id<MTLDevice> device = queue.device;
  if (device == nil) return false;

  std::string initError;
  if (!ensureResidentPublisher(device, &initError)) return false;

  ResidentPublisher& pub = residentPublisher();
  std::lock_guard<std::mutex> lock(pub.mutex);
  if (pub.sharedEvent == nil) return false;

  int proxyW = 0;
  int proxyH = 0;
  fitProxyDimensions(fullWidth, fullHeight, CiePlotResident::proxyMaxEdgeForQualityIndex(qualityIndex), &proxyW, &proxyH);
  const int slot = pub.writeSlot;
  pub.writeSlot = (pub.writeSlot + 1) % CiePlotResident::kSourceSlotCount;
  if (!ensureResidentSlot(pub, slot, proxyW, proxyH)) return false;

  ResidentSlot& resident = pub.slots[slot];
  const uint64_t signalValue = pub.readyValue++;
  const uint64_t sequence = ++pub.sequence;

  if (srcRowBytes < packedRowBytesForWidth(fullWidth) || (srcRowBytes % (4u * sizeof(float))) != 0) return false;
  if (pub.packPipeline == nil) return false;

  struct PackUniforms {
    uint32_t srcWidth = 0;
    uint32_t srcHeight = 0;
    uint32_t srcRowFloat4 = 0;
    uint32_t originX = 0;
    uint32_t originY = 0;
    uint32_t dstWidth = 0;
    uint32_t dstHeight = 0;
  } pack{};
  pack.srcWidth = static_cast<uint32_t>(fullWidth);
  pack.srcHeight = static_cast<uint32_t>(fullHeight);
  pack.srcRowFloat4 = static_cast<uint32_t>(srcRowBytes / (4u * sizeof(float)));
  pack.originX = static_cast<uint32_t>(std::max(0, fullOriginX));
  pack.originY = static_cast<uint32_t>(std::max(0, fullOriginY));
  pack.dstWidth = static_cast<uint32_t>(proxyW);
  pack.dstHeight = static_cast<uint32_t>(proxyH);

  id<MTLCommandBuffer> cmd = [queue commandBuffer];
  if (cmd == nil) return false;
  id<MTLBuffer> packUniforms = [device newBufferWithBytes:&pack
                                                   length:sizeof(pack)
                                                  options:MTLResourceStorageModeShared];
  if (packUniforms == nil) return false;
  id<MTLComputeCommandEncoder> compute = [cmd computeCommandEncoder];
  if (compute == nil) return false;
  [compute setComputePipelineState:pub.packPipeline];
  [compute setBuffer:src offset:0 atIndex:0];
  [compute setTexture:resident.texture atIndex:0];
  [compute setBuffer:packUniforms offset:0 atIndex:1];
  const NSUInteger tw = std::min<NSUInteger>(pub.packPipeline.threadExecutionWidth, 16);
  [compute dispatchThreads:MTLSizeMake(static_cast<NSUInteger>(proxyW), static_cast<NSUInteger>(proxyH), 1)
      threadsPerThreadgroup:MTLSizeMake(tw, 1, 1)];
  [compute endEncoding];

  id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];
  if (blit == nil) return false;
  const size_t renderSrcOffset = offsetForOrigin(srcRowBytes, renderOriginX, renderOriginY);
  const size_t renderDstOffset = offsetForOrigin(dstRowBytes, renderOriginX, renderOriginY);
  if (!encodeCopyRows(blit, src, dst, renderSrcOffset, renderDstOffset, srcRowBytes, dstRowBytes, renderWidth, renderHeight)) {
    [blit endEncoding];
    return false;
  }
  [blit endEncoding];
  [cmd encodeSignalEvent:pub.sharedEvent value:signalValue];
  [cmd commit];
  (void)CiePlotResident::sendIOSurfaceToViewer(resident.surface, IOSurfaceGetID(resident.surface));

  out->success = true;
  out->ioSurfaceId = IOSurfaceGetID(resident.surface);
  out->slot = slot;
  out->width = proxyW;
  out->height = proxyH;
  out->fullWidth = fullWidth;
  out->fullHeight = fullHeight;
  out->readyValue = signalValue;
  out->sequence = sequence;
  out->contentHash = contentHash != 0 ? contentHash : sequence;
  out->sharedEventHandleB64 = pub.sharedEventHandleB64;
  out->format = CiePlotResident::kSourceFormatRgba16f;
  return true;
}

void resetResidentSourcePublisher() {
  ResidentPublisher& pub = residentPublisher();
  std::lock_guard<std::mutex> lock(pub.mutex);
  for (int i = 0; i < CiePlotResident::kSourceSlotCount; ++i) {
    ResidentSlot& slot = pub.slots[i];
    slot.texture = nil;
    if (slot.surface != nullptr) {
      CFRelease(slot.surface);
      slot.surface = nullptr;
    }
    slot.width = 0;
    slot.height = 0;
  }
  pub.sharedEvent = nil;
  pub.library = nil;
  pub.packPipeline = nil;
  pub.sharedEventHandleB64.clear();
  pub.writeSlot = 0;
  pub.sequence = 0;
  pub.readyValue = 1;
  pub.initialized = false;
  pub.initError.clear();
}

}

#endif

