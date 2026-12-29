#pragma once

#include <GLFW/glfw3.h>

#include "cie_viewer_mesh.h"
#include "cie_viewer_hud_text.h"

namespace cie_viewer {

struct AppState;
struct ResolvedPayload;

struct ViewerPaintBundle {
  GLFWwindow* window = nullptr;
  void* nativeGlContext = nullptr;
  AppState* app = nullptr;
  ResolvedPayload* resolved = nullptr;
  MeshData* mesh = nullptr;
  MeshData* overlayMesh = nullptr;
  PointBufferCache* meshPointBufferCache = nullptr;
  PointBufferCache* overlayPointBufferCache = nullptr;
  PointDrawBuffers* sampledPointDraw = nullptr;
  HudTextRenderer* hudText = nullptr;
  HudTextRenderer* hudSymbolText = nullptr;
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
  OverlayCudaCache* overlayCudaCache = nullptr;
  InputCloudCudaCache* inputCloudCudaCache = nullptr;
  InputCloudSampleCudaCache* inputCloudSampleCudaCache = nullptr;
#endif
};

extern ViewerPaintBundle* g_viewerPaintBundle;


void viewerPaintOneFrame();

}
