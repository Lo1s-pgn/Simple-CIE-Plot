#include "cie_viewer_gl_api.h"

#include "cie_viewer_log.h"

#include <string>

#include <GLFW/glfw3.h>

#if defined(__APPLE__)
#include "metal/CIE_plotMetal.h"
#elif defined(CIE_PLOT_VIEWER_HAS_CUDA)
#include "cuda/CIE_plotCuda.h"
#endif

namespace cie_viewer {

bool sessionWantsCuda(const ViewerGpuCapabilities& gpuCaps) {
  return gpuCaps.sessionBackend == ViewerComputeBackendKind::CudaCompute;
}

const char* backendKindLabel(ViewerComputeBackendKind kind) {
  switch (kind) {
    case ViewerComputeBackendKind::CudaCompute:
      return "cuda-compute-mesh";
    case ViewerComputeBackendKind::GlBuffer:
      return "gl-buffer";
    case ViewerComputeBackendKind::MetalCompute:
      return "metal-compute-mesh";
    case ViewerComputeBackendKind::CpuRef:
    default:
      return "cpu-ref";
  }
}

const ViewerGlBufferApi& viewerGlBufferApi() {
  static ViewerGlBufferApi api = []() {
    ViewerGlBufferApi a{};
    a.genBuffers = reinterpret_cast<ViewerGLGenBuffersProc>(glfwGetProcAddress("glGenBuffers"));
    a.deleteBuffers = reinterpret_cast<ViewerGLDeleteBuffersProc>(glfwGetProcAddress("glDeleteBuffers"));
    a.bindBuffer = reinterpret_cast<ViewerGLBindBufferProc>(glfwGetProcAddress("glBindBuffer"));
    a.bufferData = reinterpret_cast<ViewerGLBufferDataProc>(glfwGetProcAddress("glBufferData"));
    a.getBufferSubData = reinterpret_cast<ViewerGLGetBufferSubDataProc>(glfwGetProcAddress("glGetBufferSubData"));
    a.available =
        a.genBuffers != nullptr && a.deleteBuffers != nullptr && a.bindBuffer != nullptr && a.bufferData != nullptr;
    return a;
  }();
  return api;
}

std::string currentGlVersionString() {
  const GLubyte* version = glGetString(GL_VERSION);
  return version != nullptr ? reinterpret_cast<const char*>(version) : std::string();
}

#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
static bool runViewerCudaStartupSelfTest(std::string* reason) {
  const CIE_plotCuda::StartupValidationResult startup = CIE_plotCuda::validateStartup();
  if (!startup.ready) {
    if (reason) *reason = startup.reason.empty() ? std::string("CUDA startup validation failed.") : startup.reason;
    return false;
  }
  return true;
}
#endif

ViewerGpuCapabilities detectViewerGpuCapabilities() {
  ViewerGpuCapabilities caps{};
  caps.glVersion = currentGlVersionString();
  caps.glBufferObjects = viewerGlBufferApi().available;
  const bool overlayRequested = viewerEnvFlagEnabled("CIE_PLOT_OVERLAY_COMPUTE", true);
  const bool inputRequested = viewerEnvFlagEnabled("CIE_PLOT_INPUT_COMPUTE", true);
#if defined(__APPLE__)
  const CIE_plotMetal::ProbeResult metalProbe = CIE_plotMetal::probe();
  caps.metalViewerAvailable = metalProbe.available;
  caps.metalQueueReady = metalProbe.queueReady;
  caps.metalDeviceName = metalProbe.deviceName != nullptr ? metalProbe.deviceName : "";
  caps.overlayComputeEnabled = false;
  caps.inputComputeEnabled = false;
  caps.sessionBackend = caps.metalQueueReady ? ViewerComputeBackendKind::MetalCompute
                                              : (caps.glBufferObjects ? ViewerComputeBackendKind::GlBuffer
                                                                      : ViewerComputeBackendKind::CpuRef);
  caps.activeBackendLabel = caps.metalQueueReady ? "metal-compute-mesh"
                                                 : (caps.glBufferObjects ? "gl-buffer" : "cpu-ref");
  caps.roadmapLabel = caps.metalQueueReady ? "metal-compute-mesh-phase2" : "metal-phase2";
#else
#if defined(CIE_PLOT_VIEWER_HAS_CUDA)
  if (viewerCudaDisabled()) {
    caps.cudaReason = "disabled-by-env";
  } else {
    const CIE_plotCuda::ProbeResult cudaProbe = CIE_plotCuda::probe();
    caps.cudaViewerAvailable = cudaProbe.available;
    caps.cudaInteropReady = cudaProbe.interopReady;
    caps.cudaDeviceName = cudaProbe.deviceName != nullptr ? cudaProbe.deviceName : "";
    caps.cudaReason = cudaProbe.reason != nullptr ? cudaProbe.reason : "";
    if (caps.cudaInteropReady && (overlayRequested || inputRequested)) {
      std::string startupReason;
      caps.cudaStartupValidated = runViewerCudaStartupSelfTest(&startupReason);
      caps.cudaStartupReason = startupReason;
      caps.cudaComputeEnabled = caps.cudaStartupValidated;
    }
  }
#endif
  if (caps.cudaComputeEnabled) {
    caps.overlayComputeEnabled = overlayRequested;
    caps.inputComputeEnabled = inputRequested;
    caps.sessionBackend = ViewerComputeBackendKind::CudaCompute;
    caps.activeBackendLabel = backendKindLabel(caps.sessionBackend);
    caps.roadmapLabel = "cuda-compute-mesh-phase3";
  } else {
    caps.overlayComputeEnabled = false;
    caps.inputComputeEnabled = false;
    caps.sessionBackend = caps.glBufferObjects ? ViewerComputeBackendKind::GlBuffer
                                                : ViewerComputeBackendKind::CpuRef;
    caps.activeBackendLabel = caps.glBufferObjects ? "gl-buffer" : "cpu-ref";
    caps.roadmapLabel = caps.glBufferObjects ? "gl-buffer-phase1" : "cpu-ref";
  }
#endif
  return caps;
}

}
