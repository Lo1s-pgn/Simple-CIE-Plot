#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <locale>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "color/ColorManagement.h"
#include "text/FontRenderer.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#if defined(_WIN32)
#define GLFW_EXPOSE_NATIVE_WIN32
#elif defined(__APPLE__)
#define GLFW_EXPOSE_NATIVE_COCOA
#define GLFW_EXPOSE_NATIVE_NSGL
#endif
#include <GLFW/glfw3.h>
#if defined(_WIN32) || defined(__APPLE__)
#include <GLFW/glfw3native.h>
#endif

#if defined(LSP_CIE_PLOT_VIEWER)
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl2.h"
#endif

#if defined(__APPLE__)
#include "metal/CIE_plotMetal.h"
#elif defined(CIE_PLOT_VIEWER_HAS_CUDA)
#include "cuda/CIE_plotCuda.h"
#endif

#include "cie_viewer_math.h"
#include "cie_viewer_camera.h"
#include "cie_viewer_log.h"
#include "cie_viewer_glass.h"
#include "cie_viewer_ipc.h"
#include "cie_viewer_renderer.h"
#include "cie_viewer_resident.h"
#include "cie_viewer_payload.h"
#include "cie_viewer_chromaticity_map.h"
#include "cie_viewer_chromaticity_draw.h"
#include "cie_viewer_app_state.h"
#include "cie_viewer_ipc_messages.h"
#if defined(LSP_CIE_PLOT_VIEWER)
#include "cie_viewer_imgui_sidebar.h"
#endif

namespace cie_viewer {

std::atomic<bool> gRun{true};
std::atomic<bool> gConnected{false};
std::atomic<bool> gBringToFront{false};
std::atomic<int> gWindowVisible{1};
std::atomic<int> gWindowIconified{0};
std::atomic<int> gWindowFocused{1};

void onSignal(int) {
  gRun.store(false);
}

bool nativeShiftModifierPressed();
bool nativeControlModifierPressed();
bool nativeAltModifierPressed();
bool nativeSuperModifierPressed();

bool nativeShiftModifierPressed() {
#if defined(__APPLE__)
  return (CIE_plotMetal::currentModifierFlags() & CIE_plotMetal::ModifierFlagShift) != 0;
#else
  return false;
#endif
}

bool nativeControlModifierPressed() {
#if defined(__APPLE__)
  return (CIE_plotMetal::currentModifierFlags() & CIE_plotMetal::ModifierFlagControl) != 0;
#else
  return false;
#endif
}

bool nativeAltModifierPressed() {
#if defined(__APPLE__)
  return (CIE_plotMetal::currentModifierFlags() & CIE_plotMetal::ModifierFlagAlt) != 0;
#else
  return false;
#endif
}

bool nativeSuperModifierPressed() {
#if defined(__APPLE__)
  return (CIE_plotMetal::currentModifierFlags() & CIE_plotMetal::ModifierFlagSuper) != 0;
#else
  return false;
#endif
}

#if defined(_WIN32)
void applyWindowsWindowIcon(GLFWwindow* window) {
  if (!window) return;
  HWND hwnd = glfwGetWin32Window(window);
  if (!hwnd) return;
  HMODULE module = GetModuleHandleW(nullptr);
  if (!module) return;
  HICON iconLarge = static_cast<HICON>(LoadImageW(module, L"GLFW_ICON", IMAGE_ICON,
                                                   GetSystemMetrics(SM_CXICON),
                                                   GetSystemMetrics(SM_CYICON), 0));
  HICON iconSmall = static_cast<HICON>(LoadImageW(module, L"GLFW_ICON", IMAGE_ICON,
                                                   GetSystemMetrics(SM_CXSMICON),
                                                   GetSystemMetrics(SM_CYSMICON), 0));
  if (iconLarge) SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(iconLarge));
  if (iconSmall) SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(iconSmall));
}

HANDLE acquireViewerSingletonMutex() {
  HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\CIE_plot_Singleton");
  if (!mutex) return nullptr;
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    CloseHandle(mutex);
    return nullptr;
  }
  return mutex;
}

void notifyExistingViewerBringToFront() {
  const std::string pipe = cieViewerPipePath();
  HANDLE pipeHandle = CreateFileA(pipe.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
  if (pipeHandle == INVALID_HANDLE_VALUE) return;
  const char* msg = "{\"type\":\"bring_to_front\",\"senderId\":\"viewer-bootstrap\"}\n";
  DWORD written = 0;
  WriteFile(pipeHandle, msg, static_cast<DWORD>(std::strlen(msg)), &written, nullptr);
  CloseHandle(pipeHandle);
}
#endif

const char* kViewerVersionString = "v0.1.7 beta";

bool parseInputCloudSamples(const InputCloudPayload& cloud, std::vector<InputCloudSample>* samples);
float pointAlphaScaleForPointSize(float pointSize);
float scaledPointAlpha(float baseAlpha, float pointSize);
bool buildInputCloudMeshCpu(const ResolvedPayload& payload,
                            const InputCloudPayload& cloud,
                            const std::vector<InputCloudSample>& samples,
                            int viewerChromaticityDiagram,
                            MeshData* out);


bool parseInputCloudSamples(const InputCloudPayload& cloud, std::vector<InputCloudSample>* samples) {
  if (!samples) return false;
  samples->clear();
  std::string flattened = cloud.points;
  std::replace(flattened.begin(), flattened.end(), ';', ' ');
  std::istringstream is(flattened);
  is.imbue(std::locale::classic());
  float x = 0.0f, y = 0.0f, z = 0.0f, r = 0.0f, g = 0.0f, b = 0.0f;
  while (is >> x >> y >> z >> r >> g >> b) {
    samples->push_back({clampf(x, 0.0f, 1.0f), clampf(y, 0.0f, 1.0f), z, r, g, b});
  }
  return !samples->empty();
}

bool senderMatchesCurrent(const std::string& currentSenderId, const std::string& senderId) {
  return currentSenderId.empty() || senderId.empty() || senderId == currentSenderId;
}


bool cloudMatchesResolved(const ResolvedPayload& resolved, const InputCloudPayload& cloud) {
  if (!senderMatchesCurrent(resolved.senderId, cloud.senderId)) return false;


  if (resolved.cloudSettingsKey.empty()) return !cloud.settingsKey.empty();
  return cloud.settingsKey == resolved.cloudSettingsKey;
}



float linearChannelToSrgb(float linear) {
  const float v = clamp01(linear);
  if (v <= 0.0031308f) {
    return v * 12.92f;
  }
  return 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
}


WorkshopColor::Vec3f chromaticityDanieleTonemapForward(WorkshopColor::Vec3f rgb) {
  constexpr float mx = 0.18f;
  constexpr float my = 0.1f;
  constexpr float py = 1.0f;
  constexpr float g = 1.15f;
  constexpr float o = 0.04f;
  const float mi = 0.5f * (my + std::sqrt(my * my + 4.0f * my * o));
  const float pi = 0.5f * (py + std::sqrt(py * py + 4.0f * py * o));
  const float ratio = mi / pi;
  const float powRatio = std::pow(ratio, 1.0f / g);
  const float s = ((1.0f - powRatio) / powRatio) * mx;

  auto ch = [&](float x) {
    x = std::max(0.0f, x);
    const float d = x + s;
    if (d <= 0.0f) {
      return 0.0f;
    }
    float y = pi * std::pow(x / d, g);
    return y * y / (y + o);
  };
  return {ch(rgb.x), ch(rgb.y), ch(rgb.z)};
}

static bool chromaticityUsesSceneDanieleTonemap(WorkshopColor::TransferFunctionId tf) {
  switch (tf) {
    case WorkshopColor::TransferFunctionId::SRgb:
    case WorkshopColor::TransferFunctionId::Gamma22:
    case WorkshopColor::TransferFunctionId::Gamma24:
    case WorkshopColor::TransferFunctionId::Gamma26:
    case WorkshopColor::TransferFunctionId::St2084PQ:
    case WorkshopColor::TransferFunctionId::Rec2100Hlg:
      return false;
    default:
      return true;
  }
}



void mapChromaticityCloudDisplayColor(const PlotRemapSpec& remap,
                                      float r,
                                      float g,
                                      float b,
                                      float dotBrightness,
                                      float* outR,
                                      float* outG,
                                      float* outB) {
  WorkshopColor::Vec3f linear =
      WorkshopColor::decodeToLinear({r, g, b}, remap.chromaticity.inputTransfer);

  const WorkshopColor::Vec3f xyz = WorkshopColor::mul(remap.chromaticityRgbToXyz, linear);
  if (!WorkshopColor::isFinite(xyz)) {
    *outR = *outG = *outB = 0.0f;
    return;
  }
  const float xyzSum = xyz.x + xyz.y + xyz.z;
  if (std::fabs(xyzSum) <= 1e-8f) {
    *outR = *outG = *outB = 0.0f;
    return;
  }

  static const WorkshopColor::Mat3f kXyzToLinearSrgb =
      WorkshopColor::xyzToRgbMatrix(WorkshopColor::ColorPrimariesId::Rec709);
  WorkshopColor::Vec3f lin709 = WorkshopColor::mul(kXyzToLinearSrgb, xyz);
  lin709.x = std::max(0.0f, lin709.x);
  lin709.y = std::max(0.0f, lin709.y);
  lin709.z = std::max(0.0f, lin709.z);

  const float bright = clampf(dotBrightness, 1.0f, 4.0f);
  lin709.x *= bright;
  lin709.y *= bright;
  lin709.z *= bright;

  if (chromaticityUsesSceneDanieleTonemap(remap.chromaticity.inputTransfer)) {
    lin709 = chromaticityDanieleTonemapForward(lin709);
    lin709 = WorkshopColor::clamp(lin709, 0.0f, 1.0f);
  }

  *outR = linearChannelToSrgb(lin709.x);
  *outG = linearChannelToSrgb(lin709.y);
  *outB = linearChannelToSrgb(lin709.z);
}


bool rgbHasNegativeChannel(float r, float g, float b) {
  return r < 0.0f || g < 0.0f || b < 0.0f;
}

bool overflowHighlightApplies(const PlotRemapSpec& spec, float r, float g, float b) {
  if (!spec.highlightOverflow) return false;
  return rgbHasNegativeChannel(r, g, b);
}

bool overflowHighlightAppliesToInputCloudSample(const PlotRemapSpec& spec, const InputCloudSample& sample) {
  if (!spec.highlightOverflow) return false;
  return overflowHighlightApplies(spec, sample.r, sample.g, sample.b);
}


float pointAlphaScaleForPointSize(float pointSize) {
  const float size = clampf(pointSize, 0.35f, 3.0f);
  if (size <= 1.5f) return 1.0f;
  const float t = clampf((size - 1.5f) / 1.5f, 0.0f, 1.0f);
  const float eased = t * t * (3.0f - 2.0f * t);
  return clampf(1.0f + 0.28f * eased, 1.0f, 1.28f);
}

float scaledPointAlpha(float baseAlpha, float pointSize) {
  return clampf(baseAlpha * pointAlphaScaleForPointSize(pointSize), 0.0f, 1.0f);
}



bool buildInputCloudMeshCpu(const ResolvedPayload& payload,
                            const InputCloudPayload& cloud,
                            const std::vector<InputCloudSample>& samples,
                            int viewerChromaticityDiagram,
                            MeshData* out) {
  if (!out) return false;
  const PlotRemapSpec remap = makePlotRemapSpecWithChromaticityDiagram(payload, viewerChromaticityDiagram);
  const float pointAlpha = scaledPointAlpha(1.0f, payload.pointSize);
  MeshData mesh{};
  mesh.resolution = cloud.resolution <= 25 ? 25 : (cloud.resolution <= 41 ? 41 : 57);
  mesh.quality = cloud.quality;
  mesh.paramHash = cloud.paramHash;
  mesh.serial = nextMeshSerial();
  for (const auto& sample : samples) {
    const float r = sample.r;
    const float g = sample.g;
    const float b = sample.b;
    const Vec3 pos = mapPointToPlotMode(remap, r, g, b);
    mesh.pointVerts.push_back(pos.x);
    mesh.pointVerts.push_back(pos.y);
    mesh.pointVerts.push_back(pos.z);
    float cr = 0.0f, cg = 0.0f, cb = 0.0f;
    const bool overflowPt = overflowHighlightAppliesToInputCloudSample(remap, sample);
    if (overflowPt) {
      cr = remap.overflowHighlightR;
      cg = remap.overflowHighlightG;
      cb = remap.overflowHighlightB;
    } else {
      mapChromaticityCloudDisplayColor(remap, r, g, b, payload.dotBrightness, &cr, &cg, &cb);
    }
    mesh.pointColors.push_back(cr);
    mesh.pointColors.push_back(cg);
    mesh.pointColors.push_back(cb);
    mesh.pointColors.push_back(pointAlpha);
  }
  if (mesh.pointVerts.empty()) return false;
  mesh.pointCount = mesh.pointVerts.size() / 3u;
  *out = std::move(mesh);
  return true;
}

void buildEmptyInputCloudMesh(const InputCloudPayload& cloud, MeshData* out) {
  if (!out) return;
  MeshData mesh{};
  mesh.resolution = cloud.resolution <= 25 ? 25 : (cloud.resolution <= 41 ? 41 : 57);
  mesh.quality = cloud.quality;
  mesh.paramHash = cloud.paramHash;
  mesh.serial = nextMeshSerial();
  mesh.pointCount = 0;
  *out = std::move(mesh);
}

bool buildInputCloudMesh(const ResolvedPayload& payload,
                         const ViewerGpuCapabilities& gpuCaps,
                         ComputeSessionState* sessionState,
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
                         InputCloudCudaCache* cudaCache,
#endif
                         const InputCloudPayload& cloud,
                         int viewerChromaticityDiagram,
                         MeshData* out) {
  if (!out) return false;
  std::vector<InputCloudSample> samples;
  std::vector<float> rawPoints;
  if (!parseInputCloudSamples(cloud, &samples)) return false;
  rawPoints.reserve(samples.size() * 3u);
  for (const auto& sample : samples) {
    rawPoints.push_back(sample.r);
    rawPoints.push_back(sample.g);
    rawPoints.push_back(sample.b);
  }
  if (rawPoints.empty()) {
    buildEmptyInputCloudMesh(cloud, out);
    return true;
  }
  (void)gpuCaps;
  (void)sessionState;
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
  (void)cudaCache;
#endif
  return buildInputCloudMeshCpu(payload, cloud, samples, viewerChromaticityDiagram, out);
}

int qualityPointBudgetFromLabel(const std::string& quality) {
  if (quality == "Medium") return 60000;
  if (quality == "High") return 110000;
  return 30000;
}

ResolvedPayload ciePayloadForInputCloudMesh(const ResolvedPayload& r, const AppState& app) {
  ResolvedPayload p = r;
  p.highlightOverflow = r.highlightOverflow && app.cieHighlightNegativeValues;
#if defined(LSP_CIE_PLOT_VIEWER)
  p.dotBrightness = app.viewerDotBrightness;
#endif
  return p;
}

bool platformRollModifierPressed(const AppState& app) {
  if (app.rollKeyHeld) return true;
#if defined(__APPLE__)
  return app.superHeld;
#else
  return false;
#endif
}

void refreshModifierState(GLFWwindow* window, AppState* app) {
  if (!window || !app) return;
  app->shiftHeld = (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                    glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS ||
                    nativeShiftModifierPressed());
  app->ctrlHeld = (glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
                   glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS ||
                   nativeControlModifierPressed());
  app->altHeld = (glfwGetKey(window, GLFW_KEY_LEFT_ALT) == GLFW_PRESS ||
                  glfwGetKey(window, GLFW_KEY_RIGHT_ALT) == GLFW_PRESS ||
                  nativeAltModifierPressed());
  app->superHeld = (glfwGetKey(window, GLFW_KEY_LEFT_SUPER) == GLFW_PRESS ||
                    glfwGetKey(window, GLFW_KEY_RIGHT_SUPER) == GLFW_PRESS ||
                    nativeSuperModifierPressed());
  app->rollKeyHeld = (glfwGetKey(window, GLFW_KEY_R) == GLFW_PRESS);
}

void applyMouseModifierBits(AppState* app, int mods) {
  if (!app) return;
  app->shiftHeld = app->shiftHeld || (mods & GLFW_MOD_SHIFT) != 0 || nativeShiftModifierPressed();
  app->ctrlHeld = app->ctrlHeld || (mods & GLFW_MOD_CONTROL) != 0 || nativeControlModifierPressed();
  app->altHeld = app->altHeld || (mods & GLFW_MOD_ALT) != 0 || nativeAltModifierPressed();
  app->superHeld = app->superHeld || (mods & GLFW_MOD_SUPER) != 0 || nativeSuperModifierPressed();
}

static void applyPlotViewCameraReset(AppState* app, bool ctrl, bool shift);

void keyCallback(GLFWwindow* window, int key, int , int action, int ) {
  AppState* app = reinterpret_cast<AppState*>(glfwGetWindowUserPointer(window));
  if (!app) return;
  refreshModifierState(window, app);
#if defined(LSP_CIE_PLOT_VIEWER)
  if (action == GLFW_PRESS && key == GLFW_KEY_ESCAPE) {
    glfwSetWindowShouldClose(window, GLFW_TRUE);
  }
  if (action == GLFW_PRESS && key == GLFW_KEY_R) {
    if (ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureKeyboard) return;
    applyPlotViewCameraReset(app, false, false);
  }
#endif
}

void tryActivateViewerOnHover(GLFWwindow* window, AppState* app) {
#if defined(__APPLE__)
  if (!window || !app) return;
  if (gWindowFocused.load()) return;
  const double now = glfwGetTime();
  if ((now - app->lastHoverActivationAttempt) < 0.12) return;
  app->lastHoverActivationAttempt = now;
  void* nativeWindow = glfwGetCocoaWindow(window);
  if (nativeWindow != nullptr && CIE_plotMetal::activateWindow(nativeWindow)) {
    gWindowFocused.store(1);
    refreshModifierState(window, app);
    logViewerEvent("Activated viewer on hover.");
  }
#else
  (void)window;
  (void)app;
#endif
}

void cursorEnterCallback(GLFWwindow* window, int entered) {
  AppState* app = reinterpret_cast<AppState*>(glfwGetWindowUserPointer(window));
  if (!window || !app || entered != GLFW_TRUE) return;
  tryActivateViewerOnHover(window, app);
}

void logComputeEligibilityTransitions(const ResolvedPayload& resolved, AppState* app) {
  if (!app || !app->diagTransitions) return;
  const std::string overlayReason = overlayComputeReason(resolved, app->gpuCaps, &app->computeSession);
  if (overlayReason != app->lastOverlayComputeReason) {
    logViewerDiagnostic(true, std::string("Overlay compute path: ") + overlayReason);
    app->lastOverlayComputeReason = overlayReason;
  }
  const std::string inputReason = inputCloudComputeReason(resolved, app->gpuCaps, &app->computeSession);
  if (inputReason != app->lastInputComputeReason) {
    logViewerDiagnostic(true, std::string("Input compute path: ") + inputReason);
    app->lastInputComputeReason = inputReason;
  }
}


static void applyPlotViewCameraReset(AppState* app, bool ctrl, bool shift) {
  if (!app) return;
  if (shift) {
    const int nextOrthoView = app->cam.orthographic ? (app->cam.orthographicView + 1) : 0;
    setOrthographicInspectionCamera(&app->cam, nextOrthoView);
  } else {
    app->modelOrientation = Quat{};
    if (ctrl) {
      resetChromaticityVectorscopeCamera(&app->cam, app->cieChromaticityDiagram);
    } else {
      resetChromaticityCamera(&app->cam, app->cieChromaticityDiagram);
    }
  }
  app->leftDown = false;
  app->panMode = false;
  app->shiftPanGesture = false;
  app->rollMode = false;
  app->zoomMode = false;
  app->panVelocityX = 0.0f;
  app->panVelocityY = 0.0f;
  app->orientAxisLock = 0;
  app->orientAxisFeedbackUntil = 0.0;
  app->rollFeedbackUntil = 0.0;
}

void mouseButtonCallback(GLFWwindow* window, int button, int action, int mods) {
  AppState* app = reinterpret_cast<AppState*>(glfwGetWindowUserPointer(window));
  if (!app) return;
#if defined(LSP_CIE_PLOT_VIEWER)
  if (ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureMouse) return;
#endif
  refreshModifierState(window, app);
  applyMouseModifierBits(app, mods);
  if (button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS) return;
  const double now = glfwGetTime();
  if ((now - app->lastClick) < 0.3) {
    const bool ctrl = app->ctrlHeld ||
                      glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
                      glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS ||
                      nativeControlModifierPressed() || (mods & GLFW_MOD_CONTROL) != 0;
    const bool shift = app->shiftHeld ||
                       glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                       glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS ||
                       nativeShiftModifierPressed() || (mods & GLFW_MOD_SHIFT) != 0;
    applyPlotViewCameraReset(app, ctrl, shift);
  }
  app->lastClick = now;
}

void cursorPosCallback(GLFWwindow* window, double xpos, double ypos) {
  AppState* app = reinterpret_cast<AppState*>(glfwGetWindowUserPointer(window));
  if (!app) return;
#if defined(LSP_CIE_PLOT_VIEWER)
  if (ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureMouse) return;
#endif
  tryActivateViewerOnHover(window, app);
  refreshModifierState(window, app);

  const int l = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT);
  const int m = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_MIDDLE);
  const int r = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT);
  const bool anyDown = (l == GLFW_PRESS || m == GLFW_PRESS || r == GLFW_PRESS);
  const bool shift = app->shiftHeld ||
                     glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                     glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS ||
                     nativeShiftModifierPressed();
  const bool alt = app->altHeld ||
                   glfwGetKey(window, GLFW_KEY_LEFT_ALT) == GLFW_PRESS ||
                   glfwGetKey(window, GLFW_KEY_RIGHT_ALT) == GLFW_PRESS ||
                   nativeAltModifierPressed();
  const bool rollModifier = platformRollModifierPressed(*app);

  if (anyDown && !app->leftDown) {
    app->leftDown = true;
#if defined(LSP_CIE_PLOT_VIEWER)
    (void)m;
    (void)shift;
    (void)rollModifier;
    (void)alt;
    app->zoomMode = (r == GLFW_PRESS);
    app->rollMode = false;
    app->panMode = (l == GLFW_PRESS) && !app->zoomMode;
    app->shiftPanGesture = false;
#endif
    app->lastX = xpos;
    app->lastY = ypos;
    app->panVelocityX = 0.0f;
    app->panVelocityY = 0.0f;
    app->orientAxisLock = 0;
    app->orientAxisFeedbackUntil = 0.0;
  } else if (!anyDown && app->leftDown) {
    const bool releasedFromPan = app->panMode;
    app->leftDown = false;
    app->panMode = false;
    app->shiftPanGesture = false;
    app->rollMode = false;
    app->zoomMode = false;
#if defined(LSP_CIE_PLOT_VIEWER)
    if (!releasedFromPan) {
      app->panVelocityX = 0.0f;
      app->panVelocityY = 0.0f;
    }
#endif
    app->orientAxisLock = 0;
    app->orientAxisFeedbackUntil = 0.0;
    app->rollFeedbackUntil = 0.0;
  }

  if (!app->leftDown) return;

  const float dx = static_cast<float>(xpos - app->lastX);
  const float dy = static_cast<float>(ypos - app->lastY);
  app->lastX = xpos;
  app->lastY = ypos;

  int width = 1, height = 1;
  glfwGetFramebufferSize(window, &width, &height);
  (void)width;

  if (app->zoomMode) {
    const bool ctrl = app->ctrlHeld ||
                      glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
                      glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS ||
                      nativeControlModifierPressed();
    const float zoomScale = ctrl ? 0.02f : (shift ? (0.01f * shiftPrecisionFactor()) : 0.01f);
    const float verticalZoomDrag = dy;
    const float horizontalZoomDrag = -dx;
    const float zoomDrag =
        (verticalZoomDrag * horizontalZoomDrag > 0.0f)
            ? (verticalZoomDrag + horizontalZoomDrag)
            : (std::fabs(verticalZoomDrag) >= std::fabs(horizontalZoomDrag)
                   ? verticalZoomDrag
                   : horizontalZoomDrag);
    if (ctrl) app->speedFeedbackUntil = glfwGetTime() + 0.18;
    if (!ctrl && shift) app->slowFeedbackUntil = glfwGetTime() + 0.18;
    app->cam.distance = clampf(app->cam.distance * std::exp(zoomDrag * zoomScale),
                               minCameraDistanceForView(app->cam),
                               kMaxCameraDistance);
    return;
  }
  if (app->panMode) {
    const bool ctrl = app->ctrlHeld ||
                      glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
                      glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS ||
                      nativeControlModifierPressed();
    const bool precisionPan = shift && !app->shiftPanGesture;
    const float zoomBlend = computeTightZoomBlend(app->cam.distance);
    const float distanceScale = clampf(app->cam.distance / 6.0f, 0.11f, 1.0f);
    const float panBoost = ctrl ? 2.15f : (precisionPan ? shiftPrecisionFactor() : 1.0f);
    const float panScale = (2.0f / static_cast<float>(std::max(1, height))) * distanceScale * panBoost;
    const float smoothing = 0.18f + zoomBlend * 0.62f;
    if (ctrl) app->speedFeedbackUntil = glfwGetTime() + 0.18;
    if (!ctrl && precisionPan) app->slowFeedbackUntil = glfwGetTime() + 0.18;
    app->panVelocityX = app->panVelocityX * smoothing + dx * (1.0f - smoothing);
    app->panVelocityY = app->panVelocityY * smoothing + dy * (1.0f - smoothing);
    app->cam.panX += app->panVelocityX * panScale;
    app->cam.panY -= app->panVelocityY * panScale;
    return;
  }

}

void scrollCallback(GLFWwindow* window, double xoffset, double yoffset) {
  AppState* app = reinterpret_cast<AppState*>(glfwGetWindowUserPointer(window));
  if (!app) return;
#if defined(LSP_CIE_PLOT_VIEWER)
  if (ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureMouse) return;
#endif
  refreshModifierState(window, app);
  const bool shift = app->shiftHeld ||
                     glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                     glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS ||
                     nativeShiftModifierPressed();
  const bool ctrl = app->ctrlHeld ||
                    glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
                    glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS ||
                    nativeControlModifierPressed();
  double scrollDelta = yoffset;
#if defined(__APPLE__)
  if (std::fabs(scrollDelta) < 1e-5 && std::fabs(xoffset) > 1e-5) {
    scrollDelta = xoffset;
  }
#endif
  const float scale = ctrl ? 0.20f : (shift ? (0.12f * shiftPrecisionFactor()) : 0.12f);
  if (ctrl) app->speedFeedbackUntil = glfwGetTime() + 0.18;
  if (!ctrl && shift) app->slowFeedbackUntil = glfwGetTime() + 0.18;
  app->cam.distance = clampf(app->cam.distance * std::exp(static_cast<float>(-scrollDelta) * scale),
                             minCameraDistanceForView(app->cam),
                             kMaxCameraDistance);
}

void windowCloseCallback(GLFWwindow*) {
  gRun.store(false);
}

void iconifyCallback(GLFWwindow*, int iconified) {
  gWindowIconified.store(iconified ? 1 : 0);
}

void focusCallback(GLFWwindow* window, int focused) {
  gWindowFocused.store(focused ? 1 : 0);
  AppState* app = reinterpret_cast<AppState*>(glfwGetWindowUserPointer(window));
  if (!app) return;
  if (focused) {
    app->lastHoverActivationAttempt = -10.0;
    refreshModifierState(window, app);
    return;
  }
  app->shiftHeld = false;
  app->ctrlHeld = false;
  app->altHeld = false;
  app->superHeld = false;
  app->rollKeyHeld = false;
}



void applyCiePanMomentum(GLFWwindow* window, AppState* app, const ResolvedPayload& resolved) {
  if (!window || !app) return;
  if (app->leftDown) return;
  static double s_prevTime = 0.0;
  const double now = glfwGetTime();
  const float dt = static_cast<float>(std::max(0.0, std::min(0.1, now - s_prevTime)));
  s_prevTime = now;
  if (dt <= 1e-8f) return;
  const float vx = std::fabs(app->panVelocityX);
  const float vy = std::fabs(app->panVelocityY);
  if (vx < 0.0012f && vy < 0.0012f) {
    app->panVelocityX = 0.0f;
    app->panVelocityY = 0.0f;
    return;
  }
  int width = 1;
  int height = 1;
  glfwGetFramebufferSize(window, &width, &height);
  const float zoomBlend = computeTightZoomBlend(app->cam.distance);
  const float distanceScale = clampf(app->cam.distance / 6.0f, 0.11f, 1.0f);
  const float panScale = (2.0f / static_cast<float>(std::max(1, height))) * distanceScale;
  const float step = (dt / (1.0f / 60.0f)) * 1.28f;
  const float decay = std::pow(0.93f, dt * 60.0f);
  app->cam.panX += app->panVelocityX * panScale * step;
  app->cam.panY -= app->panVelocityY * panScale * step;
  app->panVelocityX *= decay;
  app->panVelocityY *= decay;
  (void)zoomBlend;
}



void framebufferSizeCallback(GLFWwindow* w, int width, int height) {
  if (width > 0 && height > 0) {
    gWindowVisible.store(1);
  } else if (w && glfwGetWindowAttrib(w, GLFW_ICONIFIED)) {
    gWindowVisible.store(0);
  }


#if defined(LSP_CIE_PLOT_VIEWER)
  if (g_viewerPaintBundle && width > 0 && height > 0) {
    glfwMakeContextCurrent(w);
    viewerPaintOneFrame();
  }
#endif
}

#if defined(LSP_CIE_PLOT_VIEWER)
void windowRefreshCallback(GLFWwindow* w) {
  (void)w;
  if (!g_viewerPaintBundle) return;
  glfwMakeContextCurrent(g_viewerPaintBundle->window);
  viewerPaintOneFrame();
}
#endif


}

int main() {
  using namespace cie_viewer;
  std::signal(SIGINT, onSignal);
  std::signal(SIGTERM, onSignal);
  logViewerEvent(std::string("Viewer startup ok ") + kViewerVersionString);
  WorkshopColor::verifyKirk2019NumericCheckpoints(0.01f);

#if defined(_WIN32)
  HANDLE singletonMutex = acquireViewerSingletonMutex();
  if (singletonMutex == nullptr) {
    notifyExistingViewerBringToFront();
    return 0;
  }
#endif

  if (!glfwInit()) {
#if defined(_WIN32)
    CloseHandle(singletonMutex);
#endif
    return 1;
  }

#if defined(__APPLE__)
  glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 2);
  glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
#endif

  GLFWwindow* window = glfwCreateWindow(720, 600, "LSP - Simple CIE Plot", nullptr, nullptr);
  if (!window) {
    glfwTerminate();
#if defined(_WIN32)
    CloseHandle(singletonMutex);
#endif
    return 1;
  }

#if defined(LSP_CIE_PLOT_VIEWER)
  glfwSetWindowSizeLimits(window, kCieViewerMinWindowWidth, kCieViewerMinWindowHeight, GLFW_DONT_CARE,
                          GLFW_DONT_CARE);
#endif

#if defined(_WIN32)
  applyWindowsWindowIcon(window);
#endif
  glfwMakeContextCurrent(window);
  glfwSwapInterval(1);
  ViewerGpuCapabilities gpuCaps = detectViewerGpuCapabilities();
  {
    std::ostringstream os;
    os << "Viewer GPU capabilities: glVersion=" << gpuCaps.glVersion
       << " buffers=" << (gpuCaps.glBufferObjects ? "1" : "0")
       << " overlayCompute=" << (gpuCaps.overlayComputeEnabled ? "1" : "0")
       << " inputCompute=" << (gpuCaps.inputComputeEnabled ? "1" : "0")
       << " active=" << gpuCaps.activeBackendLabel
       << " roadmap=" << gpuCaps.roadmapLabel;
#if defined(__APPLE__)
    os << " metalViewer=" << (gpuCaps.metalViewerAvailable ? "1" : "0")
       << " metalQueue=" << (gpuCaps.metalQueueReady ? "1" : "0");
    if (!gpuCaps.metalDeviceName.empty()) os << " metalDevice=" << gpuCaps.metalDeviceName;
#elif defined(CIE_PLOT_VIEWER_HAS_CUDA)
     os << " cudaViewer=" << (gpuCaps.cudaViewerAvailable ? "1" : "0")
       << " cudaInterop=" << (gpuCaps.cudaInteropReady ? "1" : "0")
       << " cudaStartupValidated=" << (gpuCaps.cudaStartupValidated ? "1" : "0")
       << " sessionBackend=" << backendKindLabel(gpuCaps.sessionBackend);
     if (!gpuCaps.cudaDeviceName.empty()) os << " cudaDevice=" << gpuCaps.cudaDeviceName;
     if (!gpuCaps.cudaReason.empty()) os << " cudaReason=" << gpuCaps.cudaReason;
     if (!gpuCaps.cudaStartupReason.empty()) os << " cudaStartupReason=" << gpuCaps.cudaStartupReason;
#endif
    logViewerEvent(os.str());
  }

  AppState app{};

  resetChromaticityCamera(&app.cam, app.cieChromaticityDiagram);
  app.diagTransitions = viewerDiagnosticsEnabled();
  app.gpuCaps = gpuCaps;
  HudTextRenderer hudText{};
  HudTextRenderer hudSymbolText{};
  (void)initializeHudTextRenderer(&hudText, window);
  (void)initializeHudSymbolRenderer(&hudSymbolText, window);
  if (app.diagTransitions) {
    logViewerDiagnostic(true, std::string("Transition diagnostics enabled. log=") + viewerLogPath());
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
    std::ostringstream os;
    os << " cudaViewer=" << (gpuCaps.cudaViewerAvailable ? "1" : "0")
       << " cudaInterop=" << (gpuCaps.cudaInteropReady ? "1" : "0");
    if (!gpuCaps.cudaDeviceName.empty()) os << " cudaDevice=" << gpuCaps.cudaDeviceName;
    if (!gpuCaps.cudaReason.empty()) os << " cudaReason=" << gpuCaps.cudaReason;
    logViewerDiagnostic(true, os.str());
#endif
  }
  glfwSetWindowUserPointer(window, &app);
  refreshModifierState(window, &app);
  glfwSetKeyCallback(window, keyCallback);
  glfwSetCursorEnterCallback(window, cursorEnterCallback);
  glfwSetMouseButtonCallback(window, mouseButtonCallback);
  glfwSetCursorPosCallback(window, cursorPosCallback);
  glfwSetScrollCallback(window, scrollCallback);
  glfwSetWindowCloseCallback(window, windowCloseCallback);
  glfwSetWindowIconifyCallback(window, iconifyCallback);
  glfwSetWindowFocusCallback(window, focusCallback);
  glfwSetFramebufferSizeCallback(window, framebufferSizeCallback);
#if defined(LSP_CIE_PLOT_VIEWER)
  glfwSetWindowRefreshCallback(window, windowRefreshCallback);
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& imguiIo = ImGui::GetIO();
  imguiIo.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  applyCieImGuiStyle(window);
  ImGui_ImplGlfw_InitForOpenGL(window, true);
  ImGui_ImplOpenGL2_Init();
#endif

  cieViewerIpcInit(&gRun, &gConnected,
                   [](const std::string& line) { return cieViewerHandleIncomingLine(line); });
#if defined(_WIN32)
  HANDLE ipcThread = CreateThread(nullptr, 0, cieViewerIpcWin32ThreadProc, nullptr, 0, nullptr);
#else
  std::thread ipcThread(cieViewerIpcPosixThreadProc);
#endif

  MeshData mesh{};
  MeshData overlayMesh{};
  PointBufferCache meshPointBufferCache{};
  PointBufferCache overlayPointBufferCache{};
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
  OverlayCudaCache overlayCudaCache{};
  InputCloudCudaCache inputCloudCudaCache{};
  InputCloudSampleCudaCache inputCloudSampleCudaCache{};
#endif
  PointDrawBuffers sampledPointDraw{};
  ResolvedPayload resolved{};
  resolved.sourceMode = "input";
  resolved.quality = "Low";
  resolved.resolution = 25;
  mesh.quality = "Waiting";
  mesh.resolution = resolved.resolution;
  mesh.paramHash.clear();
  InputCloudPayload deferredCloud{};
  InputCloudPayload currentCloud{};
  bool hasDeferredCloud = false;
  bool hasCurrentCloud = false;
  uint64_t lastCloudSeq = 0;
  uint64_t lastSourceSeq = 0;
  uint64_t lastParamsSeq = 0;

  while (gRun.load() && !glfwWindowShouldClose(window)) {
    ViewerPaintBundle paintBundle{};
    paintBundle.window = window;
#if defined(__APPLE__)
    paintBundle.nativeGlContext = CIE_plotMetal::nativeGlContextFromGlfwWindow(window);
#endif
    paintBundle.app = &app;
    paintBundle.resolved = &resolved;
    paintBundle.mesh = &mesh;
    paintBundle.overlayMesh = &overlayMesh;
    paintBundle.meshPointBufferCache = &meshPointBufferCache;
    paintBundle.overlayPointBufferCache = &overlayPointBufferCache;
    paintBundle.sampledPointDraw = &sampledPointDraw;
    paintBundle.hudText = &hudText;
    paintBundle.hudSymbolText = &hudSymbolText;
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
    paintBundle.overlayCudaCache = &overlayCudaCache;
    paintBundle.inputCloudCudaCache = &inputCloudCudaCache;
    paintBundle.inputCloudSampleCudaCache = &inputCloudSampleCudaCache;
#endif
    g_viewerPaintBundle = &paintBundle;

    glfwPollEvents();
    if (gBringToFront.exchange(false)) {
      glfwShowWindow(window);
      glfwFocusWindow(window);
    }

    PendingMessage pendingParams;
    PendingMessage pendingCloud;
    PendingMessage pendingSource;
    bool haveParams = false;
    bool haveCloud = false;
    bool haveSource = false;
    {
      std::lock_guard<std::mutex> lock(gMsgMutex);
      if (gHasPendingParamsMsg) {
        pendingParams = gPendingParamsMsg;
        gHasPendingParamsMsg = false;
        haveParams = true;
      }
      if (gHasPendingCloudMsg) {
        pendingCloud = gPendingCloudMsg;
        gHasPendingCloudMsg = false;
        haveCloud = true;
      }
      if (gHasPendingSourceMsg) {
        pendingSource = gPendingSourceMsg;
        gHasPendingSourceMsg = false;
        haveSource = true;
      }
    }


    if (haveParams) {
      ResolvedPayload next{};
      if (parseParamsMessage(pendingParams.line, &next)) {
        if (next.seq <= lastParamsSeq) {
          logViewerEvent("Ignored stale params sequence.");
        } else {
          lastParamsSeq = next.seq;
          const std::string prevSourceMode = resolved.sourceMode;
          resolved = next;
          app.keepOnTop = resolved.alwaysOnTop;
#if defined(LSP_CIE_PLOT_VIEWER)
          if (!app.cieUiSeeded) {
            app.viewerPointSize = resolved.pointSize;
            app.cieShowPlanckianLocus = resolved.chromaticityPlanckianLocus;

            app.cieOverlayPrimaries = resolved.chromaticityOverlayPrimaries;
            app.cieUiSeeded = true;
          }
#endif
          if (app.diagTransitions && prevSourceMode != resolved.sourceMode) {
            std::ostringstream os;
            os << "Source mode transition: " << prevSourceMode << " -> " << resolved.sourceMode
               << " paramsSeq=" << resolved.seq
               << " meshSerial=" << mesh.serial
               << " meshPoints=" << mesh.pointCount
               << " deferredCloud=" << (hasDeferredCloud ? "1" : "0");
            logViewerDiagnostic(true, os.str());
          }
          {
            std::ostringstream os;
            os << "Params received: sender=" << resolved.senderId
               << " seq=" << resolved.seq
               << " mode=" << resolved.sourceMode
               << " quality=" << resolved.quality
               << " res=" << resolved.resolution
               << " pointSize=" << resolved.pointSize
               << " density=" << resolved.pointDensity
               << " pointShape=" << resolved.pointShape
               << " cloudKey=" << resolved.cloudSettingsKey;
            logViewerEvent(os.str());
          }
          logComputeEligibilityTransitions(resolved, &app);
          overlayMesh = MeshData{};
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
          overlayCudaCache.builtSerial = 0;
          overlayCudaCache.pointCount = 0;
#endif
          if (hasDeferredCloud && cloudMatchesResolved(resolved, deferredCloud)) {
            MeshData nextMesh{};
            if (buildInputCloudMesh(ciePayloadForInputCloudMesh(resolved, app), app.gpuCaps,
                                    &app.computeSession,
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
                                    &inputCloudCudaCache,
#endif
                                    deferredCloud, app.cieChromaticityDiagram, &nextMesh)) {
              mesh = std::move(nextMesh);
              app.cieHighlightAppliedInMesh = app.cieHighlightNegativeValues;
              app.cieDotBrightnessAppliedInMesh = app.viewerDotBrightness;
              app.cieChromaticityDiagramAppliedInMesh = app.cieChromaticityDiagram;
              currentCloud = deferredCloud;
              hasCurrentCloud = true;
              lastCloudSeq = deferredCloud.seq;
              hasDeferredCloud = false;
              logViewerEvent("Applied deferred input cloud after params switched to matching settings.");
            }
          } else if (hasCurrentCloud && cloudMatchesResolved(resolved, currentCloud)) {
            MeshData nextMesh{};
            if (buildInputCloudMesh(ciePayloadForInputCloudMesh(resolved, app), app.gpuCaps,
                                    &app.computeSession,
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
                                    &inputCloudCudaCache,
#endif
                                    currentCloud, app.cieChromaticityDiagram, &nextMesh)) {
              mesh = std::move(nextMesh);
              app.cieHighlightAppliedInMesh = app.cieHighlightNegativeValues;
              app.cieDotBrightnessAppliedInMesh = app.viewerDotBrightness;
              app.cieChromaticityDiagramAppliedInMesh = app.cieChromaticityDiagram;
              logViewerEvent("Rebuilt active input cloud after params update.");
            }
          } else {
            hasCurrentCloud = false;
            mesh = MeshData{};
            mesh.quality = "Waiting";
            mesh.resolution = resolved.resolution;
            mesh.paramHash.clear();
            logViewerEvent("Cleared stale input cloud after params changed settings.");
          }
        }
      }
    }

#if defined(__APPLE__)
    if (haveSource) {
      SourcePayload sp{};
      if (parseSourceMessage(pendingSource.line, &sp)) {
        {
          std::ostringstream os;
          os << "Source received: sender=" << sp.senderId
             << " seq=" << sp.seq
             << " proxy=" << sp.width << "x" << sp.height
             << " sequence=" << sp.sequence
             << " hash=" << sp.contentHash;
          logViewerEvent(os.str());
        }
        if (!senderMatchesCurrent(resolved.senderId, sp.senderId)) {
          logViewerEvent("Ignored source from non-active sender.");
        } else if (sp.seq <= lastSourceSeq) {
          logViewerEvent("Ignored stale source sequence.");
        } else if (resolved.sourceMode != "input") {
          logViewerEvent("Ignored source while viewer not in input mode.");
        } else if (!sourceMatchesResolved(resolved, sp)) {
          logViewerEvent("Ignored source until params match settings.");
        } else {
          CIE_plotMetal::ResidentSourceDesc desc{};
          desc.ioSurfaceId = sp.ioSurfaceId;
          desc.width = sp.width;
          desc.height = sp.height;
          desc.readyValue = sp.readyValue;
          desc.sequence = sp.sequence;
          desc.contentHash = sp.contentHash;
          desc.sharedEventHandleB64 = sp.sharedEventHandleB64;
          desc.qualityPointBudget = qualityPointBudgetFromLabel(sp.quality.empty() ? resolved.quality : sp.quality);
          std::string ingestError;
          if (CIE_plotMetal::ingestResidentSource(desc, &ingestError)) {
            app.residentState.active = true;
            app.residentState.plotReady = false;
            app.residentState.source = sp;
            app.residentState.cachedSequence = 0;
            app.residentState.cachedContentHash = 0;
            app.residentState.cachedRemapKey = -1;
            app.residentState.lastSourceSeq = sp.seq;
            lastSourceSeq = sp.seq;
            hasCurrentCloud = false;
            mesh = MeshData{};
            mesh.quality = sp.quality.empty() ? resolved.quality : sp.quality;
            mesh.resolution = resolved.resolution;
            logViewerEvent("Ingested resident GPU source.");
          } else {
            logViewerEvent(std::string("Resident source ingest failed: ") + ingestError);
            app.residentState.active = false;
          }
        }
      }
    }
#endif


    if (haveCloud) {
      InputCloudPayload cp{};
      if (parseInputCloudMessage(pendingCloud.line, &cp)) {
        {
          std::ostringstream os;
          os << "Input cloud received: sender=" << cp.senderId
             << " seq=" << cp.seq
             << " quality=" << cp.quality
             << " res=" << cp.resolution
             << " bytes=" << cp.points.size();
          logViewerEvent(os.str());
        }
        if (!senderMatchesCurrent(resolved.senderId, cp.senderId)) {
          logViewerEvent("Ignored input cloud from non-active sender.");
        } else if (cp.seq <= lastCloudSeq) {
          logViewerEvent("Ignored stale input cloud sequence.");
        } else if (resolved.sourceMode != "input") {
          deferredCloud = cp;
          hasDeferredCloud = true;
          logViewerEvent("Deferred input cloud until params switch viewer to input mode.");
        } else if (!cloudMatchesResolved(resolved, cp)) {
          deferredCloud = cp;
          hasDeferredCloud = true;
          logViewerEvent("Deferred input cloud until params match cloud settings.");
        } else {
          MeshData nextMesh{};
          if (buildInputCloudMesh(ciePayloadForInputCloudMesh(resolved, app), app.gpuCaps,
                                  &app.computeSession,
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
                                  &inputCloudCudaCache,
#endif
                                  cp, app.cieChromaticityDiagram, &nextMesh)) {
            mesh = std::move(nextMesh);
            app.cieHighlightAppliedInMesh = app.cieHighlightNegativeValues;
            app.cieDotBrightnessAppliedInMesh = app.viewerDotBrightness;
            app.cieChromaticityDiagramAppliedInMesh = app.cieChromaticityDiagram;
            currentCloud = cp;
            hasCurrentCloud = true;
            lastCloudSeq = cp.seq;
            hasDeferredCloud = false;
            app.residentState.active = false;
            std::ostringstream os;
            os << "Applied input cloud: seq=" << cp.seq
               << " points=" << (mesh.pointCount > 0 ? mesh.pointCount : (mesh.pointVerts.size() / 3u))
               << " quality=" << mesh.quality
               << " hash=" << mesh.paramHash;
            logViewerEvent(os.str());
          } else {
            logViewerEvent("Input cloud payload parsed but mesh build failed.");
          }
        }
      }
    }


    if (app.keepOnTop != app.appliedTopmost) {
      glfwSetWindowAttrib(window, GLFW_FLOATING, app.keepOnTop ? GLFW_TRUE : GLFW_FALSE);
      app.appliedTopmost = app.keepOnTop;
    }

    if (!app.residentState.active && hasCurrentCloud && resolved.sourceMode == "input" &&
        cloudMatchesResolved(resolved, currentCloud) &&
        (app.cieHighlightNegativeValues != app.cieHighlightAppliedInMesh ||
         app.viewerDotBrightness != app.cieDotBrightnessAppliedInMesh ||
         app.cieChromaticityDiagram != app.cieChromaticityDiagramAppliedInMesh)) {
      const bool cieDiagramChanged =
          app.cieChromaticityDiagram != app.cieChromaticityDiagramAppliedInMesh;
      MeshData nextMesh{};
      if (buildInputCloudMesh(ciePayloadForInputCloudMesh(resolved, app), app.gpuCaps, &app.computeSession,
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
                              &inputCloudCudaCache,
#endif
                              currentCloud, app.cieChromaticityDiagram, &nextMesh)) {
        mesh = std::move(nextMesh);
        app.cieHighlightAppliedInMesh = app.cieHighlightNegativeValues;
        app.cieDotBrightnessAppliedInMesh = app.viewerDotBrightness;
        app.cieChromaticityDiagramAppliedInMesh = app.cieChromaticityDiagram;
#if defined(LSP_CIE_PLOT_VIEWER)
        if (cieDiagramChanged) {
          resetChromaticityCamera(&app.cam, app.cieChromaticityDiagram);
          app.modelOrientation = Quat{};
          app.panVelocityX = 0.0f;
          app.panVelocityY = 0.0f;
        }
#endif
      }
    }
    applyCiePanMomentum(window, &app, resolved);
    viewerPaintOneFrame();
  }

  gRun.store(false);
  cieViewerIpcWakeShutdownPoke();
#if defined(_WIN32)
  WaitForSingleObject(ipcThread, INFINITE);
  CloseHandle(ipcThread);
  CloseHandle(singletonMutex);
#else
  if (ipcThread.joinable()) ipcThread.join();
#endif
  releasePointBufferCache(&meshPointBufferCache);
  releasePointBufferCache(&overlayPointBufferCache);
  releaseHudTextRenderer(&hudSymbolText);
  releaseHudTextRenderer(&hudText);
#if defined(LSP_CIE_PLOT_VIEWER)
  cieGlassReleaseGl();
  ImGui_ImplOpenGL2_Shutdown();
  ImGui_ImplGlfw_Shutdown();
  ImGui::DestroyContext();
#endif
#if defined(CIE_PLOT_VIEWER_HAS_CUDA) && !defined(__APPLE__)
  releaseOverlayCudaCache(&overlayCudaCache);
  releaseInputCloudCudaCache(&inputCloudCudaCache);
  releaseInputCloudSampleCudaCache(&inputCloudSampleCudaCache);
#endif
#if defined(__APPLE__)
  CIE_plotMetal::releaseResidentPlot();
#endif
  glfwDestroyWindow(window);
  glfwTerminate();
  return 0;
}

