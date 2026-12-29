#import <Foundation/Foundation.h>
#import <AppKit/AppKit.h>
#import <IOSurface/IOSurface.h>
#import <Metal/Metal.h>
#import <OpenGL/OpenGL.h>
#import <OpenGL/gl.h>
#import <OpenGL/glext.h>
#import <OpenGL/CGLIOSurface.h>
#import <simd/simd.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "CIE_plotMetal.h"
#include "cie_plot_iosurface_share.h"

namespace CIE_plotMetal {
namespace resident {
namespace {

struct ResidentContext {
  std::mutex mutex;
  id<MTLDevice> device = nil;
  id<MTLCommandQueue> queue = nil;
  id<MTLLibrary> library = nil;
  id<MTLComputePipelineState> samplePipeline = nil;
  id<MTLComputePipelineState> remapPipeline = nil;
  id<MTLRenderPipelineState> pointPipeline = nil;
  id<MTLDepthStencilState> depthState = nil;
  id<MTLBuffer> sampleBuffer = nil;
  id<MTLBuffer> remapUniformBuffer = nil;
  id<MTLBuffer> drawUniformBuffer = nil;
  id<MTLBuffer> vertexBuffer = nil;
  id<MTLBuffer> colorBuffer = nil;
  id<MTLTexture> sourceTexture = nil;
  id<MTLSharedEvent> sharedEvent = nil;
  id<MTLTexture> plotColorTexture = nil;
  IOSurfaceRef plotSurface = nullptr;
  IOSurfaceRef sourceSurface = nullptr;
  int plotWidth = 0;
  int plotHeight = 0;
  int sampleCapacity = 0;
  int sampleCount = 0;
  int gridStep = 1;
  uint64_t pendingReadyValue = 0;
  uint64_t importedSequence = 0;
  uint64_t importedContentHash = 0;
  uint64_t processedReadyValue = 0;
  int cachedRemapKey = -1;
  int qualityPointBudget = 30000;
  bool plotReady = false;
  bool initialized = false;
  std::string initError;
};

ResidentContext& ctx() {
  static ResidentContext c;
  return c;
}

const char* kResidentMetalSource = R"MSL(
#include <metal_stdlib>
using namespace metal;

struct SampleUniforms {
  int width;
  int height;
  int gridStep;
  int gridW;
  int gridH;
};

struct RgbSample {
  float4 rgb;
  int valid;
};

struct RemapUniforms {
  int diagramSpace;
  int transferFunction;
  int highlightOverflow;
  int useSceneDaniele;
  float dotBrightness;
  float pointAlpha;
  float4 overflowRgba;
  float3x3 rgbToXyz;
  float3x3 xyzToLinearSrgb;
  float2 whiteXy;
  float2 diagramOrigin;
};

struct PlotVertex {
  float3 position;
  float4 color;
};

struct DrawUniforms {
  float4x4 mvp;
  float pointSize;
  int viewportW;
  int viewportH;
};

constant float3x3 kKirkXyzToLms = float3x3(
  0.257085, 0.859943, -0.031061,
  -0.394427, 1.175800, 0.106423,
  0.064856, -0.076250, 0.559067);

float signPreservingPow(float x, float p) {
  return sign(x) * pow(abs(x), p);
}

float decodeChannel(float x, int tf) {
  if (tf == 0) return x;
  if (tf == 1) {
    float a = abs(x);
    float d = (a <= 0.04045) ? (a / 12.92) : pow((a + 0.055) / 1.055, 2.4);
    return copysign(d, x);
  }
  if (tf == 2) return signPreservingPow(x, 2.4);
  if (tf == 3) return x <= 0.02740668 ? x / 10.44426855 : exp2(x / 0.07329248 - 7.0) - 0.0075;
  if (tf == 14) return signPreservingPow(x, 2.2);
  if (tf == 15) return signPreservingPow(x, 2.6);
  return signPreservingPow(x, 2.4);
}

float3 decodeToLinear(float3 rgb, int tf) {
  return float3(decodeChannel(rgb.x, tf), decodeChannel(rgb.y, tf), decodeChannel(rgb.z, tf));
}

float linearToSrgb(float x) {
  x = max(x, 0.0);
  return (x <= 0.0031308) ? (12.92 * x) : (1.055 * pow(x, 1.0 / 2.4) - 0.055);
}

float3 danieleTonemap(float3 rgb) {
  const float a = 0.65;
  const float b = 0.005;
  const float c = 0.17;
  const float d = 0.06;
  const float e = 0.02;
  const float f = 0.30;
  float3 num = rgb * (a * rgb + c * b) + d * e;
  float3 den = rgb * (a * rgb + b) + d * f;
  return num / max(den, 1e-6);
}

float2 xyToUvp(float2 xy) {
  float d = -2.0 * xy.x + 12.0 * xy.y + 3.0;
  if (abs(d) <= 1e-12) return float2(0.0);
  return float2((4.0 * xy.x) / d, (9.0 * xy.y) / d);
}

float2 xyzToKirkRg(float3 xyz) {
  float3 lms = kKirkXyzToLms * xyz;
  float sum = lms.x + lms.y + lms.z;
  if (abs(sum) <= 1e-12) return float2(0.0);
  float l = lms.x / sum;
  float m = lms.y / sum;
  return float2(1.0671 * l - 0.6873 * m + 0.02062, -0.0362 * l + 1.7182 * m - 0.05155);
}

float3 mapPlotPosition(constant RemapUniforms& u, float3 linearRgb) {
  float3 xyz = u.rgbToXyz * linearRgb;
  float sum = xyz.x + xyz.y + xyz.z;
  float2 xy = (abs(sum) > 1e-8) ? float2(xyz.x / sum, xyz.y / sum) : u.whiteXy;
  if (u.diagramSpace == 1) {
    float2 uv = xyToUvp(xy);
    float2 uv0 = xyToUvp(u.diagramOrigin);
    return float3((uv.x - uv0.x) * 3.0, (uv.y - uv0.y) * 3.0, 0.0);
  }
  if (u.diagramSpace == 2) {
    float2 rg = xyzToKirkRg(xyz);
    return float3((rg.x - 0.5) * 3.0, (rg.y - 0.5) * 3.0, 0.0);
  }
  return float3((xy.x - (1.0 / 3.0)) * 3.0, (xy.y - (1.0 / 3.0)) * 3.0, 0.0);
}

float3 mapDisplayColor(constant RemapUniforms& u, float3 encodedRgb) {
  float3 linear = decodeToLinear(encodedRgb, u.transferFunction);
  float3 xyz = u.rgbToXyz * linear;
  float3 lin709 = u.xyzToLinearSrgb * xyz;
  lin709 = max(lin709, 0.0);
  lin709 *= u.dotBrightness;
  if (u.useSceneDaniele != 0) {
    lin709 = danieleTonemap(lin709);
    lin709 = clamp(lin709, 0.0, 1.0);
  }
  return float3(linearToSrgb(lin709.x), linearToSrgb(lin709.y), linearToSrgb(lin709.z));
}

kernel void residentSampleKernel(texture2d<half, access::sample> src [[texture(0)]],
                                 device RgbSample* samples [[buffer(0)]],
                                 constant SampleUniforms& u [[buffer(1)]],
                                 uint2 gid [[thread_position_in_grid]]) {
  if (gid.x >= uint(u.gridW) || gid.y >= uint(u.gridH)) return;
  const uint idx = gid.y * uint(u.gridW) + gid.x;
  const float2 uv = float2((float(gid.x) + 0.5) * float(u.gridStep), (float(gid.y) + 0.5) * float(u.gridStep));
  constexpr sampler s(address::clamp_to_edge, filter::nearest);
  const float2 texCoord = float2(uv.x / float(u.width), uv.y / float(u.height));
  const half4 px = src.sample(s, texCoord);
  RgbSample out{};
  out.rgb = float4(px);
  out.valid = (px.x == px.x) ? 1 : 0;
  samples[idx] = out;
}

kernel void residentRemapKernel(const device RgbSample* samples [[buffer(0)]],
                                device PlotVertex* verts [[buffer(1)]],
                                constant RemapUniforms& u [[buffer(2)]],
                                constant int& sampleCount [[buffer(3)]],
                                uint index [[thread_position_in_grid]]) {
  if (index >= uint(sampleCount)) return;
  const RgbSample sample = samples[index];
  PlotVertex out{};
  if (sample.valid == 0) {
    out.position = float3(0.0);
    out.color = float4(0.0);
    verts[index] = out;
    return;
  }
  const float3 encoded = sample.rgb.xyz;
  const bool overflow = u.highlightOverflow != 0 && (encoded.x < 0.0 || encoded.y < 0.0 || encoded.z < 0.0);
  const float3 linear = decodeToLinear(encoded, u.transferFunction);
  out.position = mapPlotPosition(u, linear);
  if (overflow) {
    out.color = float4(u.overflowRgba.xyz, u.pointAlpha);
  } else {
    const float3 display = mapDisplayColor(u, encoded);
    out.color = float4(display, u.pointAlpha);
  }
  verts[index] = out;
}

struct PointVertexOut {
  float4 position [[position]];
  float4 color;
  float pointSize [[point_size]];
};

vertex PointVertexOut residentPointVertex(const device PlotVertex* verts [[buffer(0)]],
                                          constant DrawUniforms& u [[buffer(1)]],
                                          uint vid [[vertex_id]]) {
  PointVertexOut out{};
  const PlotVertex v = verts[vid];
  out.position = u.mvp * float4(v.position, 1.0);
  out.color = v.color;
  out.pointSize = u.pointSize;
  return out;
}

fragment float4 residentPointFragment(PointVertexOut in [[stage_in]]) {
  return in.color;
}
)MSL";

bool ensureInitialized(std::string* error) {
  ResidentContext& c = ctx();
  std::lock_guard<std::mutex> lock(c.mutex);
  if (c.initialized) return c.device != nil;
  c.device = MTLCreateSystemDefaultDevice();
  if (c.device == nil) {
    c.initError = "No Metal device for resident plot.";
    if (error) *error = c.initError;
    return false;
  }
  c.queue = [c.device newCommandQueue];
  if (c.queue == nil) {
    c.initError = "Failed to create resident Metal queue.";
    if (error) *error = c.initError;
    return false;
  }
  NSError* libraryError = nil;
  NSString* source = [NSString stringWithUTF8String:kResidentMetalSource];
  c.library = [c.device newLibraryWithSource:source options:nil error:&libraryError];
  if (c.library == nil) {
    c.initError = libraryError != nil ? [[libraryError localizedDescription] UTF8String] : "Failed to compile resident Metal library.";
    if (error) *error = c.initError;
    return false;
  }
  NSError* pipelineError = nil;
  id<MTLFunction> sampleFn = [c.library newFunctionWithName:@"residentSampleKernel"];
  id<MTLFunction> remapFn = [c.library newFunctionWithName:@"residentRemapKernel"];
  id<MTLFunction> vtxFn = [c.library newFunctionWithName:@"residentPointVertex"];
  id<MTLFunction> fragFn = [c.library newFunctionWithName:@"residentPointFragment"];
  if (sampleFn == nil || remapFn == nil || vtxFn == nil || fragFn == nil) {
    c.initError = "Missing resident Metal functions.";
    if (error) *error = c.initError;
    return false;
  }
  c.samplePipeline = [c.device newComputePipelineStateWithFunction:sampleFn error:&pipelineError];
  c.remapPipeline = [c.device newComputePipelineStateWithFunction:remapFn error:&pipelineError];
  MTLRenderPipelineDescriptor* rpDesc = [[MTLRenderPipelineDescriptor alloc] init];
  rpDesc.vertexFunction = vtxFn;
  rpDesc.fragmentFunction = fragFn;
  rpDesc.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
  rpDesc.colorAttachments[0].blendingEnabled = YES;
  rpDesc.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
  rpDesc.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
  rpDesc.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
  rpDesc.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
  c.pointPipeline = [c.device newRenderPipelineStateWithDescriptor:rpDesc error:&pipelineError];
  if (c.samplePipeline == nil || c.remapPipeline == nil || c.pointPipeline == nil) {
    c.initError = pipelineError != nil ? [[pipelineError localizedDescription] UTF8String] : "Failed to create resident pipelines.";
    if (error) *error = c.initError;
    return false;
  }
  MTLDepthStencilDescriptor* depthDesc = [[MTLDepthStencilDescriptor alloc] init];
  depthDesc.depthCompareFunction = MTLCompareFunctionLess;
  depthDesc.depthWriteEnabled = YES;
  c.depthState = [c.device newDepthStencilStateWithDescriptor:depthDesc];
  c.initialized = true;
  CiePlotResident::startIOSurfacePortListener();
  return true;
}

bool ensurePlotSurface(ResidentContext& c, int width, int height) {
  if (width <= 0 || height <= 0) return false;
  if (c.plotSurface != nullptr && c.plotWidth == width && c.plotHeight == height && c.plotColorTexture != nil) {
    return true;
  }
  if (c.plotColorTexture != nil) c.plotColorTexture = nil;
  if (c.plotSurface != nullptr) {
    CFRelease(c.plotSurface);
    c.plotSurface = nullptr;
  }
  NSDictionary* props = @{
    (NSString*)kIOSurfaceWidth : @(width),
    (NSString*)kIOSurfaceHeight : @(height),
    (NSString*)kIOSurfaceBytesPerElement : @(4),
    (NSString*)kIOSurfaceBytesPerRow : @(width * 4),
    (NSString*)kIOSurfacePixelFormat : @(kCVPixelFormatType_32BGRA),
  };
  IOSurfaceRef surface = IOSurfaceCreate((__bridge CFDictionaryRef)props);
  if (surface == nullptr) return false;
  MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                    width:width
                                                                                   height:height
                                                                                mipmapped:NO];
  desc.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
  desc.storageMode = MTLStorageModeShared;
  id<MTLTexture> texture = [c.device newTextureWithDescriptor:desc iosurface:surface plane:0];
  if (texture == nil) {
    CFRelease(surface);
    return false;
  }
  c.plotSurface = surface;
  c.plotColorTexture = texture;
  c.plotWidth = width;
  c.plotHeight = height;
  return true;
}

bool importSourceTexture(ResidentContext& c, const ResidentSourceDesc& desc) {
  IOSurfaceRef surface = CiePlotResident::takeImportedIOSurface(desc.ioSurfaceId);
  if (surface == nullptr) return false;
  if (c.sourceSurface != nullptr && IOSurfaceGetID(c.sourceSurface) == desc.ioSurfaceId && c.sourceTexture != nil &&
      desc.width > 0 && desc.height > 0) {
    CFRelease(surface);
    return true;
  }
  if (c.sourceTexture != nil) c.sourceTexture = nil;
  if (c.sourceSurface != nullptr) {
    CFRelease(c.sourceSurface);
    c.sourceSurface = nullptr;
  }
  MTLTextureDescriptor* texDesc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float
                                                                                     width:desc.width
                                                                                    height:desc.height
                                                                                 mipmapped:NO];
  texDesc.usage = MTLTextureUsageShaderRead;
  texDesc.storageMode = MTLStorageModeShared;
  id<MTLTexture> texture = [c.device newTextureWithDescriptor:texDesc iosurface:surface plane:0];
  if (texture == nil) {
    CFRelease(surface);
    return false;
  }
  c.sourceSurface = surface;
  c.sourceTexture = texture;
  return true;
}

bool importSharedEvent(ResidentContext& c, const std::string& handleB64) {
  if (handleB64.empty()) return false;
  @autoreleasepool {
    NSData* data = [[NSData alloc] initWithBase64EncodedString:[NSString stringWithUTF8String:handleB64.c_str()]
                                                         options:0];
    if (data == nil) return false;
    NSError* error = nil;
    MTLSharedEventHandle* handle =
        [NSKeyedUnarchiver unarchivedObjectOfClass:[MTLSharedEventHandle class] fromData:data error:&error];
    if (handle == nil) return false;
    id<MTLSharedEvent> imported = [c.device newSharedEventWithHandle:handle];
    if (imported == nil) return false;
    c.sharedEvent = imported;
    return true;
  }
}

struct RgbSampleCpu {
  simd_float4 rgb;
  int valid = 0;
};

struct PlotVertexCpu {
  simd_float3 position;
  simd_float4 color;
};

void ensureSampleCapacity(ResidentContext& c, int count) {
  if (count <= 0) return;
  if (c.sampleCapacity >= count && c.sampleBuffer != nil && c.vertexBuffer != nil) return;
  c.sampleBuffer = [c.device newBufferWithLength:static_cast<NSUInteger>(count) * sizeof(RgbSampleCpu)
                                         options:MTLResourceStorageModeShared];
  c.vertexBuffer = [c.device newBufferWithLength:static_cast<NSUInteger>(count) * sizeof(PlotVertexCpu)
                                         options:MTLResourceStorageModeShared];
  c.sampleCapacity = count;
}

int computeGrid(int width, int height, int pointBudget, int* gridW, int* gridH) {
  if (!gridW || !gridH || width <= 0 || height <= 0) return 1;
  const int pixels = width * height;
  const int budget = std::max(1024, pointBudget);
  int step = static_cast<int>(std::sqrt(static_cast<double>(pixels) / static_cast<double>(budget)));
  step = std::max(1, step);
  *gridW = (width + step - 1) / step;
  *gridH = (height + step - 1) / step;
  return step;
}

struct RemapUniformsGpu {
  int diagramSpace = 0;
  int transferFunction = 0;
  int highlightOverflow = 0;
  int useSceneDaniele = 0;
  float dotBrightness = 2.5f;
  float pointAlpha = 1.0f;
  simd_float4 overflowRgba = {1, 0, 0, 1};
  simd_float3x3 rgbToXyz = matrix_identity_float3x3;
  simd_float3x3 xyzToLinearSrgb = matrix_identity_float3x3;
  simd_float2 whiteXy = {1.0f / 3.0f, 1.0f / 3.0f};
  simd_float2 diagramOrigin = {1.0f / 3.0f, 1.0f / 3.0f};
};

RemapUniformsGpu makeRemapUniforms(const ResidentRemapParams& remap) {
  RemapUniformsGpu u{};
  u.diagramSpace = remap.diagramSpace;
  u.transferFunction = remap.transferFunction;
  u.highlightOverflow = remap.highlightOverflow ? 1 : 0;
  u.useSceneDaniele = remap.useSceneDaniele ? 1 : 0;
  u.dotBrightness = remap.dotBrightness;
  u.pointAlpha = remap.pointAlpha;
  u.overflowRgba = simd_make_float4(remap.overflowRgba[0], remap.overflowRgba[1], remap.overflowRgba[2], remap.overflowRgba[3]);
  for (int i = 0; i < 9; ++i) {
    const int row = i / 3;
    const int col = i % 3;
    u.rgbToXyz.columns[col][row] = remap.rgbToXyz[i];
    u.xyzToLinearSrgb.columns[col][row] = remap.xyzToLinearSrgb[i];
  }
  u.whiteXy = simd_make_float2(remap.whiteXy[0], remap.whiteXy[1]);
  u.diagramOrigin = simd_make_float2(remap.diagramOrigin[0], remap.diagramOrigin[1]);
  return u;
}

bool runSample(ResidentContext& c, int sampleCount, std::string* error) {
  if (c.sourceTexture == nil || c.sampleBuffer == nil || sampleCount <= 0) return false;
  struct SampleUniforms {
    int width = 0;
    int height = 0;
    int gridStep = 1;
    int gridW = 0;
    int gridH = 0;
  } sampleUniforms{};
  sampleUniforms.width = static_cast<int>(c.sourceTexture.width);
  sampleUniforms.height = static_cast<int>(c.sourceTexture.height);
  sampleUniforms.gridStep = c.gridStep;
  sampleUniforms.gridW = (sampleUniforms.width + c.gridStep - 1) / c.gridStep;
  sampleUniforms.gridH = (sampleUniforms.height + c.gridStep - 1) / c.gridStep;
  id<MTLBuffer> sampleUniformBuffer = [c.device newBufferWithBytes:&sampleUniforms
                                                              length:sizeof(sampleUniforms)
                                                             options:MTLResourceStorageModeShared];
  if (sampleUniformBuffer == nil) {
    if (error) *error = "Failed to allocate resident sample uniforms.";
    return false;
  }
  id<MTLCommandBuffer> cmd = [c.queue commandBuffer];
  if (cmd == nil) {
    if (error) *error = "Failed to create resident sample command buffer.";
    return false;
  }
  if (c.sharedEvent != nil && c.pendingReadyValue > 0) {
    [cmd encodeWaitForEvent:c.sharedEvent value:c.pendingReadyValue];
  }
  id<MTLComputeCommandEncoder> compute = [cmd computeCommandEncoder];
  [compute setComputePipelineState:c.samplePipeline];
  [compute setTexture:c.sourceTexture atIndex:0];
  [compute setBuffer:c.sampleBuffer offset:0 atIndex:0];
  [compute setBuffer:sampleUniformBuffer offset:0 atIndex:1];
  const NSUInteger sampleWidth = c.samplePipeline.threadExecutionWidth;
  [compute dispatchThreads:MTLSizeMake(sampleUniforms.gridW, sampleUniforms.gridH, 1)
      threadsPerThreadgroup:MTLSizeMake(std::min<NSUInteger>(sampleWidth, 16), 1, 1)];
  [compute endEncoding];
  [cmd commit];
  [cmd waitUntilCompleted];
  c.sampleCount = sampleCount;
  return cmd.status == MTLCommandBufferStatusCompleted;
}

bool runRemap(ResidentContext& c, const ResidentRemapParams& remap, int sampleCount, std::string* error) {
  if (c.sampleBuffer == nil || c.vertexBuffer == nil || sampleCount <= 0) return false;
  RemapUniformsGpu remapUniforms = makeRemapUniforms(remap);
  id<MTLBuffer> remapUniformBuffer = [c.device newBufferWithBytes:&remapUniforms
                                                             length:sizeof(remapUniforms)
                                                            options:MTLResourceStorageModeShared];
  int count = sampleCount;
  id<MTLBuffer> countBuffer = [c.device newBufferWithBytes:&count length:sizeof(count) options:MTLResourceStorageModeShared];
  if (remapUniformBuffer == nil || countBuffer == nil) {
    if (error) *error = "Failed to allocate resident remap uniforms.";
    return false;
  }
  id<MTLCommandBuffer> cmd = [c.queue commandBuffer];
  id<MTLComputeCommandEncoder> compute = [cmd computeCommandEncoder];
  [compute setComputePipelineState:c.remapPipeline];
  [compute setBuffer:c.sampleBuffer offset:0 atIndex:0];
  [compute setBuffer:c.vertexBuffer offset:0 atIndex:1];
  [compute setBuffer:remapUniformBuffer offset:0 atIndex:2];
  [compute setBuffer:countBuffer offset:0 atIndex:3];
  [compute dispatchThreads:MTLSizeMake(sampleCount, 1, 1)
      threadsPerThreadgroup:MTLSizeMake(std::min<NSUInteger>(c.remapPipeline.threadExecutionWidth, 64), 1, 1)];
  [compute endEncoding];
  [cmd commit];
  [cmd waitUntilCompleted];
  return cmd.status == MTLCommandBufferStatusCompleted;
}

bool renderPoints(ResidentContext& c, const ResidentDrawParams& draw, std::string* error) {
  if (!ensurePlotSurface(c, draw.viewportW, draw.viewportH)) {
    if (error) *error = "Failed to allocate resident plot surface.";
    return false;
  }
  MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
  pass.colorAttachments[0].texture = c.plotColorTexture;
  pass.colorAttachments[0].loadAction = MTLLoadActionClear;
  pass.colorAttachments[0].storeAction = MTLStoreActionStore;
  pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);

  struct DrawUniformsGpu {
    simd_float4x4 mvp = matrix_identity_float4x4;
    float pointSize = 2.0f;
    int viewportW = 1;
    int viewportH = 1;
  } drawUniforms{};
  for (int i = 0; i < 16; ++i) drawUniforms.mvp.columns[i % 4][i / 4] = draw.mvp[i];
  drawUniforms.pointSize = draw.pointSize;
  drawUniforms.viewportW = draw.viewportW;
  drawUniforms.viewportH = draw.viewportH;
  id<MTLBuffer> drawUniformBuffer = [c.device newBufferWithBytes:&drawUniforms
                                                            length:sizeof(drawUniforms)
                                                           options:MTLResourceStorageModeShared];
  id<MTLCommandBuffer> cmd = [c.queue commandBuffer];
  id<MTLRenderCommandEncoder> encoder = [cmd renderCommandEncoderWithDescriptor:pass];
  [encoder setRenderPipelineState:c.pointPipeline];
  [encoder setDepthStencilState:c.depthState];
  [encoder setVertexBuffer:c.vertexBuffer offset:0 atIndex:0];
  [encoder setVertexBuffer:drawUniformBuffer offset:0 atIndex:1];
  [encoder drawPrimitives:MTLPrimitiveTypePoint vertexStart:0 vertexCount:c.sampleCount];
  [encoder endEncoding];
  [cmd commit];
  [cmd waitUntilCompleted];
  c.plotReady = cmd.status == MTLCommandBufferStatusCompleted;
  return c.plotReady;
}

}

bool residentPathAvailable() {
  std::string error;
  return ensureInitialized(&error);
}

bool ingestResidentSource(const ResidentSourceDesc& desc, std::string* error) {
  if (!ensureInitialized(error)) return false;
  ResidentContext& c = ctx();
  std::lock_guard<std::mutex> lock(c.mutex);
  if (!importSharedEvent(c, desc.sharedEventHandleB64)) {
    if (error) *error = "Failed to import shared Metal event.";
    return false;
  }
  if (!importSourceTexture(c, desc)) {
    if (error) *error = "Failed to import IOSurface source texture.";
    return false;
  }
  int gridW = 0;
  int gridH = 0;
  c.gridStep = computeGrid(desc.width, desc.height, desc.qualityPointBudget, &gridW, &gridH);
  const int sampleCount = gridW * gridH;
  ensureSampleCapacity(c, sampleCount);
  c.pendingReadyValue = desc.readyValue;
  c.importedSequence = desc.sequence;
  c.importedContentHash = desc.contentHash;
  c.qualityPointBudget = std::max(1024, desc.qualityPointBudget);
  c.plotReady = false;
  return true;
}

bool updateResidentPlot(int remapKey,
                        const ResidentRemapParams& remap,
                        const ResidentDrawParams& draw,
                        ResidentPlotStatus* status,
                        std::string* error) {
  if (!ensureInitialized(error)) return false;
  ResidentContext& c = ctx();
  std::lock_guard<std::mutex> lock(c.mutex);
  if (c.sharedEvent == nil || c.sourceTexture == nil) {
    if (error) *error = "Resident source not ingested.";
    return false;
  }
  const bool needsResample = c.processedReadyValue != c.pendingReadyValue;
  const bool needsRemap = needsResample || c.cachedRemapKey != remapKey;
  int gridW = 0;
  int gridH = 0;
  c.gridStep = computeGrid(static_cast<int>(c.sourceTexture.width),
                           static_cast<int>(c.sourceTexture.height),
                           c.qualityPointBudget,
                           &gridW,
                           &gridH);
  const int sampleCount = gridW * gridH;
  ensureSampleCapacity(c, sampleCount);
  if (needsResample) {
    if (!runSample(c, sampleCount, error)) return false;
    c.processedReadyValue = c.pendingReadyValue;
  }
  if (needsRemap) {
    if (!runRemap(c, remap, sampleCount, error)) return false;
    c.cachedRemapKey = remapKey;
  }
  if (!renderPoints(c, draw, error)) return false;
  if (status) {
    status->active = true;
    status->plotReady = c.plotReady;
    status->sourceSequence = c.importedSequence;
    status->contentHash = c.importedContentHash;
    status->sampleCount = c.sampleCount;
    status->remapKey = remapKey;
  }
  return c.plotReady;
}

bool compositeResidentPlotToGl(void* nsglContext, int x, int y, int width, int height, std::string* error) {
  ResidentContext& c = ctx();
  std::lock_guard<std::mutex> lock(c.mutex);
  if (nsglContext == nullptr || c.plotSurface == nullptr || !c.plotReady) {
    if (error) *error = "Resident plot surface unavailable.";
    return false;
  }
  NSOpenGLContext* glCtx = (__bridge NSOpenGLContext*)nsglContext;
  CGLContextObj cgl = [glCtx CGLContextObj];
  if (cgl == nullptr) return false;
  glEnable(GL_TEXTURE_RECTANGLE_ARB);
  static GLuint plotGlTex = 0;
  if (plotGlTex == 0) glGenTextures(1, &plotGlTex);
  glBindTexture(GL_TEXTURE_RECTANGLE_ARB, plotGlTex);
  CGLError err = CGLTexImageIOSurface2D(cgl,
                                        GL_TEXTURE_RECTANGLE_ARB,
                                        GL_RGBA,
                                        c.plotWidth,
                                        c.plotHeight,
                                        GL_BGRA,
                                        GL_UNSIGNED_INT_8_8_8_8_REV,
                                        c.plotSurface,
                                        0);
  if (err != kCGLNoError) {
    if (error) *error = "CGLTexImageIOSurface2D failed.";
    return false;
  }
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glColor4f(1, 1, 1, 1);
  glBegin(GL_QUADS);
  glTexCoord2f(0, 0);
  glVertex2i(x, y);
  glTexCoord2f(static_cast<float>(c.plotWidth), 0);
  glVertex2i(x + width, y);
  glTexCoord2f(static_cast<float>(c.plotWidth), static_cast<float>(c.plotHeight));
  glVertex2i(x + width, y + height);
  glTexCoord2f(0, static_cast<float>(c.plotHeight));
  glVertex2i(x, y + height);
  glEnd();
  glBindTexture(GL_TEXTURE_RECTANGLE_ARB, 0);
  glDisable(GL_TEXTURE_RECTANGLE_ARB);
  return true;
}

void releaseResidentPlot() {
  ResidentContext& c = ctx();
  std::lock_guard<std::mutex> lock(c.mutex);
  c.samplePipeline = nil;
  c.remapPipeline = nil;
  c.pointPipeline = nil;
  c.depthState = nil;
  c.sampleBuffer = nil;
  c.remapUniformBuffer = nil;
  c.drawUniformBuffer = nil;
  c.vertexBuffer = nil;
  c.colorBuffer = nil;
  c.sourceTexture = nil;
  c.sharedEvent = nil;
  c.plotColorTexture = nil;
  if (c.plotSurface != nullptr) {
    CFRelease(c.plotSurface);
    c.plotSurface = nullptr;
  }
  if (c.sourceSurface != nullptr) {
    CFRelease(c.sourceSurface);
    c.sourceSurface = nullptr;
  }
  c.plotWidth = 0;
  c.plotHeight = 0;
  c.sampleCapacity = 0;
  c.sampleCount = 0;
  c.pendingReadyValue = 0;
  c.processedReadyValue = 0;
  c.cachedRemapKey = -1;
  c.plotReady = false;
  c.initialized = false;
  CiePlotResident::stopIOSurfacePortListener();
}

}

bool residentPathAvailable() { return resident::residentPathAvailable(); }
bool ingestResidentSource(const ResidentSourceDesc& desc, std::string* error) { return resident::ingestResidentSource(desc, error); }
bool updateResidentPlot(int remapKey,
                        const ResidentRemapParams& remap,
                        const ResidentDrawParams& draw,
                        ResidentPlotStatus* status,
                        std::string* error) {
  return resident::updateResidentPlot(remapKey, remap, draw, status, error);
}
bool compositeResidentPlotToGl(void* nsglContext, int x, int y, int width, int height, std::string* error) {
  return resident::compositeResidentPlotToGl(nsglContext, x, y, width, height, error);
}
void releaseResidentPlot() { resident::releaseResidentPlot(); }

}

