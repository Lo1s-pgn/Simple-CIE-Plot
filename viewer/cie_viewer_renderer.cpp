#include "cie_viewer_renderer.h"
#include "cie_viewer_app_state.h"
#include "cie_viewer_chromaticity_draw.h"
#include "cie_viewer_glass.h"
#include "cie_viewer_gl_api.h"
#include "cie_viewer_hud_text.h"
#if defined(LSP_CIE_PLOT_VIEWER)
#include "cie_viewer_imgui_sidebar.h"
#endif
#include "cie_viewer_log.h"
#include "cie_viewer_math.h"
#include "cie_viewer_mesh.h"
#include "cie_viewer_payload.h"
#include "color/ColorManagement.h"
#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>

#if defined(__APPLE__)
#include "metal/CIE_plotMetal.h"
#include "cie_viewer_resident.h"
#elif defined(CIE_PLOT_VIEWER_HAS_CUDA)
#include "cuda/CIE_plotCuda.h"
#endif

#if defined(LSP_CIE_PLOT_VIEWER)
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl2.h"
#endif

namespace cie_viewer {

ViewerPaintBundle* g_viewerPaintBundle = nullptr;

float derivedDensityScaleForViewerPointSize(float pointSize) {
  const float size = clampf(pointSize, 0.35f, 3.0f);
  if (size <= 1.0f) {
    return clampf(std::pow(0.6f / size, 0.6f), 0.85f, 1.3f);
  }
  const float t = clampf((size - 1.0f) / 2.0f, 0.0f, 1.0f);
  return clampf(0.85f + 0.20f * std::pow(t, 0.75f), 0.85f, 1.05f);
}

PointSelectionSpec makePointSelectionSpec(uint64_t sourceSerial,
                                         size_t fullPointCount,
                                         float densityForView) {
  PointSelectionSpec spec{};
  spec.sourceSerial = sourceSerial;
  spec.fullPointCount = fullPointCount;
  spec.visiblePointCount = fullPointCount == 0
                               ? 0
                               : std::min(fullPointCount,
                                          std::max<size_t>(1, static_cast<size_t>(std::lround(
                                              static_cast<double>(fullPointCount) *
                                              clampf(densityForView, 0.1f, 4.0f)))));
  spec.needsThinning = spec.visiblePointCount > 0 && spec.visiblePointCount < fullPointCount;
  return spec;
}

bool buildCpuSampledPointDrawBuffers(const MeshData& mesh,
                                     const PointSelectionSpec& spec,
                                     PointDrawBuffers* out) {
  if (!out) return false;
  out->cpuVerts.clear();
  out->cpuColors.clear();
  out->verts = 0;
  out->colors = 0;
  out->pointCount = 0;
  out->available = false;
  out->sourceSerial = spec.sourceSerial;
  out->visiblePointCount = spec.visiblePointCount;
  if (!spec.needsThinning || mesh.pointCount == 0 || mesh.pointVerts.size() < mesh.pointCount * 3u ||
      mesh.pointColors.size() < mesh.pointCount * 4u) {
    return false;
  }
  out->cpuVerts.reserve(spec.visiblePointCount * 3u);
  out->cpuColors.reserve(spec.visiblePointCount * 4u);
  const double maxIndex = static_cast<double>(mesh.pointCount - 1);
  const double denom = static_cast<double>(std::max<size_t>(1, spec.visiblePointCount - 1));
  for (size_t i = 0; i < spec.visiblePointCount; ++i) {
    const size_t srcIndex = static_cast<size_t>(std::llround((static_cast<double>(i) / denom) * maxIndex));
    const size_t clampedIndex = std::min(srcIndex, mesh.pointCount - 1);
    const size_t vertOffset = clampedIndex * 3u;
    const size_t colorOffset = clampedIndex * 4u;
    out->cpuVerts.insert(out->cpuVerts.end(),
                         mesh.pointVerts.begin() + static_cast<std::ptrdiff_t>(vertOffset),
                         mesh.pointVerts.begin() + static_cast<std::ptrdiff_t>(vertOffset + 3u));
    out->cpuColors.insert(out->cpuColors.end(),
                          mesh.pointColors.begin() + static_cast<std::ptrdiff_t>(colorOffset),
                          mesh.pointColors.begin() + static_cast<std::ptrdiff_t>(colorOffset + 4u));
  }
  out->pointCount = spec.visiblePointCount;
  out->available = !out->cpuVerts.empty() && !out->cpuColors.empty();
  return out->available;
}

#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
bool buildInputCloudSampledCudaBuffers(InputCloudCudaCache* sourceCache,
                                       InputCloudSampleCudaCache* sampleCache,
                                       const PointSelectionSpec& spec,
                                       std::string* error) {
  if (!sourceCache || !sampleCache || !spec.needsThinning || sourceCache->verts == 0 || sourceCache->colors == 0) return false;
  if (sampleCache->available && sampleCache->builtSerial == spec.sourceSerial &&
      sampleCache->pointCount == static_cast<GLsizei>(spec.visiblePointCount) &&
      sampleCache->verts != 0 && sampleCache->colors != 0) {
    return true;
  }
  const ViewerGlBufferApi& bufferApi = viewerGlBufferApi();
  auto ensureBuffer = [&](GLuint* id) {
    if (*id == 0) bufferApi.genBuffers(1, id);
    return *id != 0;
  };
  if (!bufferApi.available || !ensureBuffer(&sampleCache->verts) || !ensureBuffer(&sampleCache->colors)) {
    if (error) *error = "cuda-sampled-buffer-allocation";
    return false;
  }
  bufferApi.bindBuffer(GL_ARRAY_BUFFER, sampleCache->verts);
  bufferApi.bufferData(GL_ARRAY_BUFFER,
                       static_cast<ViewerGLsizeiptr>(spec.visiblePointCount * 3u * sizeof(float)),
                       nullptr,
                       GL_DYNAMIC_DRAW);
  bufferApi.bindBuffer(GL_ARRAY_BUFFER, sampleCache->colors);
  bufferApi.bufferData(GL_ARRAY_BUFFER,
                       static_cast<ViewerGLsizeiptr>(spec.visiblePointCount * 4u * sizeof(float)),
                       nullptr,
                       GL_DYNAMIC_DRAW);
  bufferApi.bindBuffer(GL_ARRAY_BUFFER, 0);
  CIE_plotCuda::InputSampleRequest request{};
  request.fullPointCount = static_cast<int>(spec.fullPointCount);
  request.visiblePointCount = static_cast<int>(spec.visiblePointCount);
  return CIE_plotCuda::buildInputSampledMesh(reinterpret_cast<CIE_plotCuda::InputCache*>(sourceCache),
                                                 reinterpret_cast<CIE_plotCuda::InputSampleCache*>(sampleCache),
                                                 request,
                                                 spec.sourceSerial,
                                                 error);
}
#endif

bool buildInputPointDrawBuffers(const MeshData& mesh,
                                const PointSelectionSpec& spec,
                                const ViewerGpuCapabilities& gpuCaps,
                                ComputeSessionState* sessionState,
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
                                InputCloudCudaCache* fullCudaCache,
                                InputCloudSampleCudaCache* sampleCudaCache,
#endif
                                bool diagnosticsEnabled,
                                PointDrawBuffers* out) {
  if (!out) return false;
  *out = PointDrawBuffers{};
  out->sourceSerial = spec.sourceSerial;
  out->visiblePointCount = spec.visiblePointCount;
  if (!spec.needsThinning) return false;
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
  std::string reason;
  if (sessionWantsCuda(gpuCaps) && sessionState && !sessionState->inputCudaSamplingDemoted &&
      fullCudaCache && sampleCudaCache && fullCudaCache->available && fullCudaCache->builtSerial == spec.sourceSerial) {
    if (buildInputCloudSampledCudaBuffers(fullCudaCache, sampleCudaCache, spec, &reason)) {
      out->verts = sampleCudaCache->verts;
      out->colors = sampleCudaCache->colors;
      out->pointCount = spec.visiblePointCount;
      out->sourceSerial = spec.sourceSerial;
      out->visiblePointCount = spec.visiblePointCount;
      out->available = true;
      if (diagnosticsEnabled) logViewerDiagnostic(true, "Input thinning backend: cuda-sampled");
      return true;
    }
    sessionState->inputCudaSamplingDemoted = true;
    logViewerEvent(std::string("CUDA input thinning demoted to CPU: ") + (reason.empty() ? "runtime-failure" : reason));
    if (diagnosticsEnabled) logViewerDiagnostic(true, std::string("Input thinning fallback: cuda -> cpu reason=") + (reason.empty() ? "runtime-failure" : reason));
  }
#else
  (void)gpuCaps;
  (void)sessionState;
  (void)diagnosticsEnabled;
#endif
  return buildCpuSampledPointDrawBuffers(mesh, spec, out);
}

void viewerPaintOneFrame() {
  if (!g_viewerPaintBundle) return;
  static thread_local int paintDepth = 0;
  if (paintDepth > 0) return;
  ++paintDepth;
  ViewerPaintBundle& B = *g_viewerPaintBundle;
  GLFWwindow* window = B.window;
  AppState& app = *B.app;
  ResolvedPayload& resolved = *B.resolved;
  MeshData& mesh = *B.mesh;
  MeshData& overlayMesh = *B.overlayMesh;
  PointBufferCache& meshPointBufferCache = *B.meshPointBufferCache;
  PointBufferCache& overlayPointBufferCache = *B.overlayPointBufferCache;
  PointDrawBuffers& sampledPointDraw = *B.sampledPointDraw;
  HudTextRenderer& hudText = *B.hudText;
  HudTextRenderer& hudSymbolText = *B.hudSymbolText;
  ResolvedPayload plotResolved = resolved;
#if defined(LSP_CIE_PLOT_VIEWER)
  app.cieOverlayPrimaries = std::clamp(app.cieOverlayPrimaries, 0,
                                       static_cast<int>(WorkshopColor::primariesCount()) - 1);
  plotResolved.chromaticityOverlayPrimaries = app.cieOverlayPrimaries;
  plotResolved.pointSize = app.viewerPointSize;
  plotResolved.pointDensity = derivedDensityScaleForViewerPointSize(app.viewerPointSize);
#endif
  const ResolvedPayload& drawResolved = plotResolved;
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
  OverlayCudaCache& overlayCudaCache = *B.overlayCudaCache;
  InputCloudCudaCache& inputCloudCudaCache = *B.inputCloudCudaCache;
  InputCloudSampleCudaCache& inputCloudSampleCudaCache = *B.inputCloudSampleCudaCache;
#endif

#if defined(LSP_CIE_PLOT_VIEWER)
  glfwSetWindowTitle(window, "LSP - Simple CIE Plot");
#endif

#if defined(LSP_CIE_PLOT_VIEWER)
bool cieShiftOrthoFrame = false;
#endif
int width = 1, height = 1;
glfwGetFramebufferSize(window, &width, &height);
int sidebarFbW = 0;
int plotGlWidth = width;
#if defined(LSP_CIE_PLOT_VIEWER)
if (width > 96 && height > 64) {
  sidebarFbW = cieSidebarWidthInFramebufferPixels(window, width);
  plotGlWidth = std::max(64, width - sidebarFbW);
}
cieShiftOrthoFrame =
    (width > 96 && height > 64 && sidebarFbW > 0 && plotGlWidth < width && app.cam.orthographic);
#endif
float backgroundR = resolved.backgroundColorR;
float backgroundG = resolved.backgroundColorG;
float backgroundB = resolved.backgroundColorB;
glViewport(0, 0, width, height);
glClearColor(backgroundR, backgroundG, backgroundB, 1.0f);
glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
#if defined(LSP_CIE_PLOT_VIEWER)
// plein écran
glViewport(0, 0, cieShiftOrthoFrame ? width : plotGlWidth, height);
#endif
glMatrixMode(GL_PROJECTION);
glLoadIdentity();
const float plotAspect = height > 0 ? static_cast<float>(plotGlWidth) / static_cast<float>(height) : 1.0f;
const float fovy = kViewerFovYDegrees;



const float zNear = clampf(app.cam.distance * 0.025f, 0.0018f, 0.08f);
const float zFar = 100.0f;
#if defined(LSP_CIE_PLOT_VIEWER)
{
  const float orthoHalfHeight = std::max(kMinOrthoHalfHeight, app.cam.distance * tanHalfFovDegrees(fovy));
  if (cieShiftOrthoFrame) {
    const float fullAspect = static_cast<float>(width) / static_cast<float>(height);
    const float fullHalfW = orthoHalfHeight * fullAspect;
    const float shift = orthoHalfHeight * static_cast<float>(sidebarFbW) / static_cast<float>(height);
    glOrtho(static_cast<double>(-fullHalfW + shift), static_cast<double>(fullHalfW + shift),
            static_cast<double>(-orthoHalfHeight), static_cast<double>(orthoHalfHeight),
            static_cast<double>(zNear), static_cast<double>(zFar));
  } else {
    const float orthoHalfWidth = orthoHalfHeight * plotAspect;
    glOrtho(-orthoHalfWidth, orthoHalfWidth, -orthoHalfHeight, orthoHalfHeight, zNear, zFar);
  }
}
#endif
glMatrixMode(GL_MODELVIEW);
glLoadIdentity();
glTranslatef(app.cam.panX, app.cam.panY, -app.cam.distance);
float rotM[16];
quatToMatrix(Quat{app.cam.qx, app.cam.qy, app.cam.qz, app.cam.qw}, rotM);
glMultMatrixf(rotM);
float modelRotM[16];
quatToMatrix(app.modelOrientation, modelRotM);
glMultMatrixf(modelRotM);

#if defined(LSP_CIE_PLOT_VIEWER)
GLdouble cieRulerModelMatrix[16];
GLdouble cieRulerProjMatrix[16];
GLint cieRulerViewport[4];
bool cieRulerMatsValid = false;
glGetDoublev(GL_MODELVIEW_MATRIX, cieRulerModelMatrix);
glGetDoublev(GL_PROJECTION_MATRIX, cieRulerProjMatrix);
glGetIntegerv(GL_VIEWPORT, cieRulerViewport);
cieRulerMatsValid = true;
#endif

glEnable(GL_DEPTH_TEST);
glEnable(GL_BLEND);
glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

const HudTextRenderer* overlayTextRenderer = preferredHudRenderer(&hudText, &hudSymbolText);
#if defined(LSP_CIE_PLOT_VIEWER)
ChromaticityGuideVisibility cieGuideVis{};
cieGuideVis.showInputTriangle = app.cieShowInputTriangle;
cieGuideVis.showReferenceTriangle = app.cieShowReferenceTriangle;
cieGuideVis.planckianLocus = app.cieShowPlanckianLocus;
cieGuideVis.showDiagramGrid = app.cieShowDiagramGrid;
cieGuideVis.showWavelengthLabels = app.cieShowWavelengthLabels;
drawGuideForPlotMode(drawResolved, app.cam, height, fovy, overlayTextRenderer, &cieGuideVis,
                     app.cieChromaticityDiagram);
#endif



const float densityForView = std::max(0.35f, drawResolved.pointDensity);
const PointSelectionSpec pointSelection =
    makePointSelectionSpec(mesh.serial, mesh.pointCount, densityForView);
const float* activePointVerts = mesh.pointVerts.empty() ? nullptr : mesh.pointVerts.data();
const float* activePointColors = mesh.pointColors.empty() ? nullptr : mesh.pointColors.data();
size_t activePointCount = mesh.pointCount;
const bool sampledDrawReady =
    buildInputPointDrawBuffers(mesh,
                               pointSelection,
                               app.gpuCaps,
                               &app.computeSession,
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
                               &inputCloudCudaCache,
                               &inputCloudSampleCudaCache,
#endif
                               app.diagTransitions,
                               &sampledPointDraw);
const bool useSampledCpuArrays = sampledDrawReady && sampledPointDraw.available &&
                                 sampledPointDraw.verts == 0 && sampledPointDraw.colors == 0 &&
                                 !sampledPointDraw.cpuVerts.empty() && !sampledPointDraw.cpuColors.empty();
if (useSampledCpuArrays) {
  activePointVerts = sampledPointDraw.cpuVerts.data();
  activePointColors = sampledPointDraw.cpuColors.data();
  activePointCount = sampledPointDraw.pointCount;
} else if (pointSelection.needsThinning && sampledDrawReady) {
  activePointCount = sampledPointDraw.pointCount;
}
float pointSize = 2.5f;
if (mesh.resolution <= 25) pointSize = 3.3f;
else if (mesh.resolution <= 41) pointSize = 2.9f;
pointSize *= std::max(0.5f, drawResolved.pointSize);
pointSize *= std::pow(densityForView, -0.12f);

const float zoomComp = clampf(std::pow(6.0f / std::max(0.2f, app.cam.distance), 0.52f), 0.90f, 2.35f);
pointSize = clampf(pointSize * zoomComp, 1.0f, 24.0f);
#if defined(__APPLE__)
bool residentPlotDrawn = false;
if (app.residentState.active && CIE_plotMetal::residentPathAvailable()) {
  const int remapKey = makeResidentRemapKey(plotResolved,
                                            app.cieChromaticityDiagram,
                                            app.cieHighlightNegativeValues,
                                            app.viewerDotBrightness);
  const float size = clampf(plotResolved.pointSize, 0.35f, 3.0f);
  float pointAlpha = 1.0f;
  if (size > 1.5f) {
    const float t = clampf((size - 1.5f) / 1.5f, 0.0f, 1.0f);
    const float eased = t * t * (3.0f - 2.0f * t);
    pointAlpha = clampf(1.0f + 0.28f * eased, 1.0f, 1.28f);
  }
  const CIE_plotMetal::ResidentRemapParams remap =
      buildResidentRemapParams(plotResolved, app.cieChromaticityDiagram, app.cieHighlightNegativeValues,
                               app.viewerDotBrightness, pointAlpha);
  GLfloat modelView[16];
  GLfloat projection[16];
  glGetFloatv(GL_MODELVIEW_MATRIX, modelView);
  glGetFloatv(GL_PROJECTION_MATRIX, projection);
  CIE_plotMetal::ResidentDrawParams drawParams{};
  buildResidentDrawParams(modelView, projection, pointSize, plotGlWidth, height, &drawParams);
  CIE_plotMetal::ResidentPlotStatus plotStatus{};
  std::string residentError;
  if (CIE_plotMetal::updateResidentPlot(remapKey, remap, drawParams, &plotStatus, &residentError)) {
    app.residentState.plotReady = plotStatus.plotReady;
    app.residentState.sampleCount = plotStatus.sampleCount;
    app.residentState.cachedRemapKey = plotStatus.remapKey;
    app.residentState.cachedSequence = plotStatus.sourceSequence;
    app.residentState.cachedContentHash = plotStatus.contentHash;
    if (plotStatus.plotReady &&
        CIE_plotMetal::compositeResidentPlotToGl(B.nativeGlContext, 0, 0, plotGlWidth, height, &residentError)) {
      residentPlotDrawn = true;
      if (app.diagTransitions && app.lastDrawSourceLabel != "resident-metal-plot") {
        logViewerDiagnostic(true, "Draw source changed: resident-metal-plot");
        app.lastDrawSourceLabel = "resident-metal-plot";
      }
    }
  } else if (!residentError.empty()) {
    logViewerEvent(std::string("Resident plot update failed: ") + residentError);
  }
}
#endif
const bool useSquarePoints = drawResolved.pointShape == "Square";
if (useSquarePoints) {
  glDisable(GL_POINT_SMOOTH);
} else {
  glEnable(GL_POINT_SMOOTH);
  glHint(GL_POINT_SMOOTH_HINT, GL_NICEST);
}

glEnableClientState(GL_VERTEX_ARRAY);
glEnableClientState(GL_COLOR_ARRAY);
const ViewerGlBufferApi& glBufferApi = viewerGlBufferApi();
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
const bool useOverlayCudaBuffers =
    overlayMesh.pointCount > 0 && app.gpuCaps.cudaComputeEnabled &&
    overlayCudaCache.available &&
    overlayCudaCache.builtSerial == overlayMesh.serial &&
    overlayCudaCache.verts != 0 && overlayCudaCache.colors != 0 &&
    overlayCudaCache.pointCount > 0;
#else
const bool useOverlayCudaBuffers = false;
#endif
const bool useOverlayPointBuffers =
    !useOverlayCudaBuffers &&
    overlayMesh.pointCount > 0 && ensurePointBufferCacheUploaded(overlayMesh, &overlayPointBufferCache);
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
const bool useInputCudaBuffers =
    !pointSelection.needsThinning &&
    activePointCount == mesh.pointCount && app.gpuCaps.cudaComputeEnabled &&
    inputCloudCudaCache.available &&
    inputCloudCudaCache.builtSerial == mesh.serial &&
    inputCloudCudaCache.verts != 0 && inputCloudCudaCache.colors != 0 &&
    inputCloudCudaCache.pointCount > 0;
const bool useInputSampledCudaBuffers =
    pointSelection.needsThinning && sampledDrawReady && sampledPointDraw.available &&
    app.gpuCaps.cudaComputeEnabled &&
    sampledPointDraw.verts != 0 && sampledPointDraw.colors != 0 &&
    sampledPointDraw.pointCount == activePointCount;
#else
const bool useInputCudaBuffers = false;
const bool useInputSampledCudaBuffers = false;
#endif
const bool usePointBuffers =
    !useInputCudaBuffers &&
    !useInputSampledCudaBuffers &&
    activePointCount == mesh.pointCount && activePointVerts == mesh.pointVerts.data() &&
    activePointColors == mesh.pointColors.data() && ensurePointBufferCacheUploaded(mesh, &meshPointBufferCache);
const bool haveDrawablePointSource = useInputSampledCudaBuffers ||
                                     useInputCudaBuffers || usePointBuffers ||
                                     (activePointVerts != nullptr && activePointColors != nullptr);
const std::string drawSourceLabel = pointDrawSourceLabel(useInputCudaBuffers,
                                                         usePointBuffers,
                                                         useInputSampledCudaBuffers,
                                                         useSampledCpuArrays,
                                                         activePointVerts != nullptr && activePointColors != nullptr);
if (app.diagTransitions && drawSourceLabel != app.lastDrawSourceLabel) {
  std::ostringstream os;
  os << "Draw source changed: mode=" << resolved.sourceMode
     << " meshSerial=" << mesh.serial
     << " meshPoints=" << activePointCount
     << " source=" << drawSourceLabel;
  logViewerDiagnostic(true, os.str());
  app.lastDrawSourceLabel = drawSourceLabel;
}
glPointSize(pointSize);
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
if (useInputSampledCudaBuffers) {
  glBufferApi.bindBuffer(GL_ARRAY_BUFFER, sampledPointDraw.verts);
  glVertexPointer(3, GL_FLOAT, 0, nullptr);
  glBufferApi.bindBuffer(GL_ARRAY_BUFFER, sampledPointDraw.colors);
  glColorPointer(4, GL_FLOAT, 0, nullptr);
} else if (useInputCudaBuffers) {
  glBufferApi.bindBuffer(GL_ARRAY_BUFFER, inputCloudCudaCache.verts);
  glVertexPointer(3, GL_FLOAT, 0, nullptr);
  glBufferApi.bindBuffer(GL_ARRAY_BUFFER, inputCloudCudaCache.colors);
  glColorPointer(4, GL_FLOAT, 0, nullptr);
} else
#endif
if (usePointBuffers) {
  glBufferApi.bindBuffer(GL_ARRAY_BUFFER, meshPointBufferCache.verts);
  glVertexPointer(3, GL_FLOAT, 0, nullptr);
  glBufferApi.bindBuffer(GL_ARRAY_BUFFER, meshPointBufferCache.colors);
  glColorPointer(4, GL_FLOAT, 0, nullptr);
} else {
  glVertexPointer(3, GL_FLOAT, 0, activePointVerts);
  glColorPointer(4, GL_FLOAT, 0, activePointColors);
}
#if defined(__APPLE__)
if (!residentPlotDrawn)
#endif
{
  if (activePointCount > 0 && haveDrawablePointSource) {
    glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(activePointCount));
  }
}
if (overlayMesh.pointCount > 0) {

  const float overlayPointSize = std::max(1.0f, pointSize * 0.72f);
  glDisable(GL_DEPTH_TEST);
  glDepthMask(GL_FALSE);
  glPointSize(overlayPointSize);
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
  if (useOverlayCudaBuffers) {
    glBufferApi.bindBuffer(GL_ARRAY_BUFFER, overlayCudaCache.verts);
    glVertexPointer(3, GL_FLOAT, 0, nullptr);
    glBufferApi.bindBuffer(GL_ARRAY_BUFFER, overlayCudaCache.colors);
    glColorPointer(4, GL_FLOAT, 0, nullptr);
  } else
#endif
  if (useOverlayPointBuffers) {
    glBufferApi.bindBuffer(GL_ARRAY_BUFFER, overlayPointBufferCache.verts);
    glVertexPointer(3, GL_FLOAT, 0, nullptr);
    glBufferApi.bindBuffer(GL_ARRAY_BUFFER, overlayPointBufferCache.colors);
    glColorPointer(4, GL_FLOAT, 0, nullptr);
  } else {
    glVertexPointer(3, GL_FLOAT, 0, overlayMesh.pointVerts.empty() ? nullptr : overlayMesh.pointVerts.data());
    glColorPointer(4, GL_FLOAT, 0, overlayMesh.pointColors.empty() ? nullptr : overlayMesh.pointColors.data());
  }
  glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(overlayMesh.pointCount));
  glDepthMask(GL_TRUE);
  glEnable(GL_DEPTH_TEST);
}
#if defined(LSP_CIE_PLOT_VIEWER)
{
  const PlotRemapSpec cieRemapForDraw =
      makePlotRemapSpecWithChromaticityDiagram(plotResolved, app.cieChromaticityDiagram);
  drawChromaticityGuideOverPointCloud(cieRemapForDraw, cieGuideVis, app.cam, height, fovy,
                                      overlayTextRenderer);
}
const bool cieChromaticityRulersReady =
    app.cieShowDiagramGrid && cieRulerMatsValid && overlayTextRenderer && overlayTextRenderer->available;
if (cieChromaticityRulersReady) {
  drawChromaticityScreenAxisRulers(
      makePlotRemapSpecWithChromaticityDiagram(plotResolved, app.cieChromaticityDiagram), cieRulerModelMatrix,
      cieRulerProjMatrix, cieRulerViewport, sidebarFbW, *overlayTextRenderer, ChromaticityRulerLayer::Backdrop);
}
glViewport(0, 0, width, height);
if (width > 96 && height > 64 && sidebarFbW > 0 && plotGlWidth < width) {
  cieGlassBlurSidebarBehindPanel(plotGlWidth, sidebarFbW, width, height, cieChromaticityRulersReady);
}
if (cieChromaticityRulersReady) {
  drawChromaticityScreenAxisRulers(
      makePlotRemapSpecWithChromaticityDiagram(plotResolved, app.cieChromaticityDiagram), cieRulerModelMatrix,
      cieRulerProjMatrix, cieRulerViewport, sidebarFbW, *overlayTextRenderer, ChromaticityRulerLayer::Foreground);
}
#endif
if (useOverlayCudaBuffers || useOverlayPointBuffers ||
    useInputSampledCudaBuffers ||
    useInputCudaBuffers || usePointBuffers) {
  glBufferApi.bindBuffer(GL_ARRAY_BUFFER, 0);
}
glDisableClientState(GL_COLOR_ARRAY);
glDisableClientState(GL_VERTEX_ARRAY);

int indicatorSlot = 0;
auto indicatorYOffset = [&](int slot) {
  return 30.0f + static_cast<float>(slot) * 26.0f;
};
const float slowPulse = clampf(static_cast<float>((app.slowFeedbackUntil - glfwGetTime()) / 0.18), 0.0f, 1.0f);
const bool combinedSlowModifierHeld =
    app.shiftHeld && !app.ctrlHeld && (app.altHeld || app.superHeld || app.rollKeyHeld);
const float slowIndicatorStrength =
    std::max(slowPulse, combinedSlowModifierHeld ? 0.55f : 0.0f);
if (slowIndicatorStrength > 0.0f) {
  drawSlowModifierIndicator(width,
                            height,
                            34.0f,
                            indicatorYOffset(indicatorSlot++),
                            0.50f + 0.50f * slowIndicatorStrength,
                            overlayTextRenderer);
}
if (app.panMode) {
  drawModifierSymbolIndicator(width, height, 'P', 34.0f, indicatorYOffset(indicatorSlot++), 1.0f);
}
if (app.rollMode) {
  const float feedback = clampf(static_cast<float>((app.rollFeedbackUntil - glfwGetTime()) / 0.18), 0.0f, 1.0f);
  const float breathe = 0.5f + 0.5f * std::sin(static_cast<float>(glfwGetTime()) * 8.0f);
  drawRollDirectionIndicator(width, height, app.rollDirection,
                             0.30f + 0.70f * std::max(feedback, breathe * 0.6f),
                             indicatorYOffset(indicatorSlot++),
                             &hudSymbolText,
                             &hudText);
}
if (app.orientAxisLock != 0) {
  const float pulse = clampf(static_cast<float>((app.orientAxisFeedbackUntil - glfwGetTime()) / 0.18), 0.0f, 1.0f);
  drawOrientationLockIndicator(width, height, app.orientAxisLock, pulse, indicatorYOffset(indicatorSlot++));
}
const float speedPulse = clampf(static_cast<float>((app.speedFeedbackUntil - glfwGetTime()) / 0.18), 0.0f, 1.0f);
if (speedPulse > 0.0f) {
  drawModifierSymbolIndicator(width,
                              height,
                              'S',
                              34.0f,
                              indicatorYOffset(indicatorSlot++),
                              0.55f + 0.45f * speedPulse);
}

#if defined(LSP_CIE_PLOT_VIEWER)
ImGui_ImplOpenGL2_NewFrame();
ImGui_ImplGlfw_NewFrame();
ImGui::NewFrame();
buildCieImGuiPanel(window, app);
ImGui::Render();
ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
#endif

glfwSwapBuffers(window);

  --paintDepth;
}

}

