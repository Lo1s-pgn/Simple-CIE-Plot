#pragma once

#include <cstddef>
#include <string>


#ifndef APIENTRY
#define APIENTRY
#endif

#if defined(__APPLE__)
#include <OpenGL/gl.h>
#else
#include <GL/gl.h>
#endif

namespace cie_viewer {

using ViewerGLsizeiptr = ptrdiff_t;
using ViewerGLintptr = ptrdiff_t;
using ViewerGLGenBuffersProc = void(APIENTRY *)(GLsizei, GLuint*);
using ViewerGLDeleteBuffersProc = void(APIENTRY *)(GLsizei, const GLuint*);
using ViewerGLBindBufferProc = void(APIENTRY *)(GLenum, GLuint);
using ViewerGLBufferDataProc = void(APIENTRY *)(GLenum, ViewerGLsizeiptr, const void*, GLenum);
using ViewerGLGetBufferSubDataProc = void(APIENTRY *)(GLenum, ViewerGLintptr, ViewerGLsizeiptr, void*);

struct ViewerGlBufferApi {
  bool available = false;
  ViewerGLGenBuffersProc genBuffers = nullptr;
  ViewerGLDeleteBuffersProc deleteBuffers = nullptr;
  ViewerGLBindBufferProc bindBuffer = nullptr;
  ViewerGLBufferDataProc bufferData = nullptr;
  ViewerGLGetBufferSubDataProc getBufferSubData = nullptr;
};

enum class ViewerComputeBackendKind {
  CpuRef,
  GlBuffer,
  CudaCompute,
  MetalCompute,
};

const char* backendKindLabel(ViewerComputeBackendKind kind);

struct ViewerGpuCapabilities {
  bool glBufferObjects = false;
  bool overlayComputeEnabled = false;
  bool inputComputeEnabled = false;
  bool cudaViewerAvailable = false;
  bool cudaInteropReady = false;
  bool cudaComputeEnabled = false;
  bool cudaStartupValidated = false;
  bool metalViewerAvailable = false;
  bool metalQueueReady = false;
  ViewerComputeBackendKind sessionBackend = ViewerComputeBackendKind::CpuRef;
  std::string activeBackendLabel = "cpu-ref";
  std::string roadmapLabel = "cpu-ref";
  std::string glVersion;
  std::string cudaDeviceName;
  std::string cudaReason;
  std::string cudaStartupReason;
  std::string metalDeviceName;
};

const ViewerGlBufferApi& viewerGlBufferApi();

std::string currentGlVersionString();

ViewerGpuCapabilities detectViewerGpuCapabilities();

bool sessionWantsCuda(const ViewerGpuCapabilities& gpuCaps);

}
