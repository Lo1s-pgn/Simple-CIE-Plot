#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <limits>
#include <array>
#include <iomanip>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#else
#include <cerrno>
#include <csignal>
#include <dlfcn.h>
#include <fcntl.h>
#include <spawn.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
extern char **environ;
#endif

#if defined(__APPLE__)
#include <OpenGL/gl.h>
#else
#include <GL/gl.h>
#endif

#include "ofxKeySyms.h"
#include "ofxsImageEffect.h"
#include "ofxsInteract.h"
#include "ofxsMultiThread.h"
#include "ofxsParam.h"
#include "color/ColorManagement.h"
#include "log/LSPCiePlotLog.h"
#include "version_gen.h"
#include "LSPCiePlotConstants.h"
#include "LSPCiePlotTypes.h"
#include "LSPCiePlotUtil.h"
#include "LSPCiePlotSampling.h"
#include "LSPCiePlotDescribe.h"


#if defined(CIE_PLOT_HAS_CUDA)
#include <cuda_runtime_api.h>
#endif

#if defined(__APPLE__)
#include "LSPCiePlotMetal.h"
#endif

using namespace OFX;
using namespace LSPCiePlot;

namespace {

class CIE_plotEffect : public ImageEffect {
 public:
  explicit CIE_plotEffect(OfxImageEffectHandle handle)
      : ImageEffect(handle) {
    dstClip_ = fetchClip(kOfxImageEffectOutputClipName);
    srcClip_ = fetchClip(kOfxImageEffectSimpleSourceClipName);

    cubeViewerQuality_ = getChoiceValue("cubeViewerQuality", 0.0, 0);
    cubeViewerRequested_ = false;
    cubeViewerConnected_ = false;
    cubeViewerWindowUsable_ = false;
    senderId_ = buildSenderId();
    syncSecretViewerColorParams(0.0);

    {
      const std::string versionStr = PLUGIN_VERSION_STR;
      OFX::ImageEffectHostDescription* host = OFX::getImageEffectHostDescription();
      const std::string hostName = host ? host->hostName : "unknown";
      const std::string hostLabel = host ? host->hostLabel : "";
      std::string hostVersion;
      if (host) {
        if (!host->versionLabel.empty()) {
          hostVersion = host->versionLabel;
        } else if (host->versionMajor != 0 || host->versionMinor != 0 || host->versionMicro != 0) {
          hostVersion = std::to_string(host->versionMajor) + "." + std::to_string(host->versionMinor) + "." +
                        std::to_string(host->versionMicro);
        }
      }
      const std::string buildInfo = __DATE__;
      const std::string bundlePath = LSPCiePlotLog::getPluginBundleRootPath();
      LSP_CIE_PLOT_LOG_SESSION_START(
          LSP_CIE_PLOT_OFX_LABEL, versionStr, hostName, hostLabel, hostVersion, buildInfo, bundlePath, "");
    }
  }

  ~CIE_plotEffect() override {
    stopStatusThread();
    stopControlListener();
    stopIoWorker();
    cubeViewerRequested_ = false;
  }

  void getClipPreferences(ClipPreferencesSetter& clipPreferences) override {
    clipPreferences.setOutputFrameVarying(true);
  }

  void syncPrivateData(void) override {
    flushStatusLabelToHost();
    syncSecretViewerColorParams(0.0);
    ImageEffect::syncPrivateData();
  }

  void render(const RenderArguments& args) override {
    flushStatusLabelToHost();
    std::unique_ptr<Image> dst(dstClip_->fetchImage(args.time));
    if (!dst) return;
    std::unique_ptr<Image> src(srcClip_->fetchImage(args.time));
    const auto renderNow = std::chrono::steady_clock::now();
    const std::string settingsKey = currentCloudSettingsKey(args.time);
    const std::string steadyCloudSourceId = currentSourceIdentifier(src.get());
    const bool needCloudWork = cubeViewerRequested_;
    const bool previewMode = shouldUseInteractivePreview(renderNow);
    const bool firstHandoff = cubeViewerInputCloudRefreshPending_;
    const bool steadyState = shouldEmitSteadyStateCloud(args.time, steadyCloudSourceId, settingsKey, previewMode);
    const bool needCloud = needCloudWork && (firstHandoff || steadyState);
    if (cubeViewerRequested_ && !cubeViewerConnected_) {
      pushParamsUpdate(args.time, "render/connect");
    }
    std::unique_ptr<Image> cloudSrc;
    if (needCloud && srcClip_ != nullptr) {
      cloudSrc.reset(srcClip_->fetchImage(args.time));
      if (!cloudSrc) {
        const OfxRectD rod = srcClip_->getRegionOfDefinition(args.time);
        cloudSrc.reset(srcClip_->fetchImage(args.time, rod));
      }
      if (!cloudSrc) {
        cubeViewerDebugLog("Failed to fetch full-source image for cloud build; falling back to render-window source.");
      }
    }
    Image* cloudImage = cloudSrc ? cloudSrc.get() : src.get();
    const std::string cloudSourceId = currentSourceIdentifier(cloudImage);
    CloudBuildResult built{};

    if (tryRenderGpuBackends(cloudImage, dst.get(), args, needCloud, previewMode, &built, nullptr)) {
      bool cloudChanged = false;
      const std::string effectiveSettingsKey = currentCloudSettingsKey(args.time);
      if (built.success && promoteBuiltCloud(built, cloudSourceId, effectiveSettingsKey, &cloudChanged)) {
        if (cloudChanged) {
          const std::string reason = firstHandoff ? "first-handoff/render" : "steady-state/render";
          if (built.residentSource) {
            enqueueSourceMessage(args.time, built.payload, reason);
          } else {
            enqueueCloudMessage(args.time, built.payload, reason);
          }
        }
        lastCloudTime_ = args.time;
        lastCloudBuiltAt_ = std::chrono::steady_clock::now();
        lastCloudSourceId_ = cloudSourceId;
        lastCloudSettingsKey_ = effectiveSettingsKey;
        cubeViewerInputCloudRefreshPending_ = false;
      } else if (built.success && firstHandoff) {
        (void)trySendCachedCloud(args.time, "first-handoff/rejected-smaller-source");
      }

      if (!needCloud || built.success) {
        return;
      }
    }

    copySourceToDestination(src.get(), dst.get(), args.renderWindow);
    if (!needCloud || !cloudImage) return;

    built = buildInputCloudPayload(cloudImage, args.time, previewMode);
    if (!built.success) return;
    bool cloudChanged = false;
    const std::string effectiveSettingsKey = currentCloudSettingsKey(args.time);
    if (!promoteBuiltCloud(built, cloudSourceId, effectiveSettingsKey, &cloudChanged)) {
      if (firstHandoff) {
        (void)trySendCachedCloud(args.time, "first-handoff/rejected-smaller-source");
      }
      return;
    }

    if (cloudChanged) {
      enqueueCloudMessage(args.time, built.payload, firstHandoff ? "first-handoff/render" : "steady-state/render");
    }
    lastCloudTime_ = args.time;
    lastCloudBuiltAt_ = std::chrono::steady_clock::now();
    lastCloudSourceId_ = cloudSourceId;
    lastCloudSettingsKey_ = effectiveSettingsKey;
    cubeViewerInputCloudRefreshPending_ = false;
  }

  void changedParam(const InstanceChangedArgs& args, const std::string& paramName) override {
    flushStatusLabelToHost();
    if (paramName == "openCubeViewer") {
      cubeViewerDebugLog("changedParam(openCubeViewer)");
      openCubeViewerSession(args.time);
      return;
    }
    if (paramName == "cubeViewerPerformanceMode") {
      if (cubeViewerRequested_) pushParamsUpdate(args.time, "cubeViewerPerformanceMode");
      return;
    }
    if (paramName == "cubeViewerQuality") {
      cubeViewerQuality_ = getChoiceValue("cubeViewerQuality", args.time, 0);
      cubeViewerDebugLog(std::string("changedParam(cubeViewerQuality) -> ") + qualityLabelForIndex(cubeViewerQuality_));
      invalidateCubeViewerCloudState();
      if (cubeViewerRequested_) {
        pushParamsUpdate(args.time, "cubeViewerQuality");
      }
      return;
    }
    if (paramName == "cubeViewerOverflowHighlightColor") {
      if (cubeViewerRequested_) {
        pushParamsUpdate(args.time, "cubeViewerOverflowHighlightColor");
        (void)trySendCachedCloud(args.time, "cubeViewerOverflowHighlightColor");
      }
      return;
    }
    if (paramName == "cubeViewerHighlightNegatives") {
      if (cubeViewerRequested_) {
        pushParamsUpdate(args.time, "cubeViewerHighlightNegatives");
      }
      return;
    }
    if (paramName == "cubeViewerBackgroundColor") {
      if (cubeViewerRequested_) {
        pushParamsUpdate(args.time, "cubeViewerBackgroundColor");
      }
      return;
    }
    if (paramName == "cubeViewerChromaticityInputPrimaries" ||
        paramName == "cubeViewerChromaticityInputTransfer") {
      cubeViewerDebugLog(std::string("changedParam(") + paramName + ")");
      invalidateCubeViewerCloudState();
      if (cubeViewerRequested_) {
        pushParamsUpdate(args.time, paramName);
        (void)trySendCachedCloud(args.time, paramName);
      }
      return;
    }
    if (paramName == "supportWebsite") {
      openUrl(kWebsiteUrl);
      return;
    }
    if (paramName == "supportReportIssue") {
      openUrl(kIssueUrl);
      return;
    }
    if (paramName == "supportOpenLog") {
      openLogExternally();
      return;
    }
  }

 private:
  Clip* dstClip_ = nullptr;
  Clip* srcClip_ = nullptr;

  std::mutex stateMutex_;
  std::mutex ioMutex_;
  std::condition_variable ioCv_;
  std::thread ioThread_;
  std::thread statusThread_;
  bool ioStop_ = false;
  bool statusStop_ = false;
  std::mutex statusMutex_;
  std::string pendingStatusText_ = "Disconnected";
  bool statusDirty_ = false;
  std::string statusCache_;
  PendingMessage pendingParams_;
  PendingMessage pendingCloud_;
  std::atomic<bool> cloudQueuedOrInFlight_{false};
  std::atomic<int64_t> lastViewerTransportActivityMs_{0};
  std::string senderId_;
  std::atomic<uint64_t> seqCounter_{1};
  std::string pluginControlSocketPath_;
  std::thread controlThread_;
  std::atomic<bool> controlStop_{false};
  bool cubeViewerRequested_ = false;
  bool cubeViewerConnected_ = false;
  bool cubeViewerWindowUsable_ = false;
  int cubeViewerQuality_ = 0;
  bool cubeViewerInputCloudRefreshPending_ = false;
  CachedCloud cachedCloud_;
  double lastCloudTime_ = std::numeric_limits<double>::quiet_NaN();
  std::chrono::steady_clock::time_point lastCloudBuiltAt_{};
  std::chrono::steady_clock::time_point previewModeUntil_{};
  std::chrono::steady_clock::time_point lastHeartbeatAt_{};
  ViewerProbeResult lastLoggedHeartbeatProbe_{};
  bool hasLoggedHeartbeatProbe_ = false;
  std::string lastCloudSourceId_;
  std::string lastCloudSettingsKey_;
  std::vector<float> stageSrc_;
  std::recursive_mutex stageMutex_;

  std::string buildSenderId() const {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    std::ostringstream oss;
    oss << "cube-" << now << "-" << std::this_thread::get_id();
    return oss.str();
  }



  bool shouldAcceptBuiltCloudLocked(
      const CloudBuildResult& built,
      const std::string& sourceId,
      const std::string& settingsKey,
      std::string* reason) const {
    if (!built.success || built.sourceWidth <= 0 || built.sourceHeight <= 0) {
      if (reason) *reason = "invalid-build";
      return false;
    }
    if (!cachedCloud_.valid) {
      if (reason) *reason = "cache-empty";
      return true;
    }
    if (cachedCloud_.quality != built.quality || cachedCloud_.resolution != built.resolution) {
      if (reason) *reason = "quality-changed";
      return true;
    }
    if (cachedCloud_.sourceId != sourceId || cachedCloud_.settingsKey != settingsKey) {
      if (reason) *reason = "source-changed";
      return true;
    }
    if (cachedCloud_.contentHash != 0 && built.contentHash != 0 && cachedCloud_.contentHash == built.contentHash) {
      if (reason) *reason = "unchanged-content";
      return false;
    }
    const int cachedPixels = cachedCloud_.sourceWidth * cachedCloud_.sourceHeight;
    const int builtPixels = built.sourceWidth * built.sourceHeight;
    if (cachedPixels > 0 && builtPixels < cachedPixels) {
      if (reason) *reason = "smaller-source";
      return false;
    }
    if (reason) *reason = "same-or-larger-source";
    return true;
  }



  bool promoteBuiltCloud(
      const CloudBuildResult& built,
      const std::string& sourceId,
      const std::string& settingsKey,
      bool* changed = nullptr) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    std::string decisionReason;
    if (!shouldAcceptBuiltCloudLocked(built, sourceId, settingsKey, &decisionReason)) {
      if (changed) *changed = false;
      cubeViewerDebugLog(std::string("Rejected cloud payload: reason=") + decisionReason +
                         " built=" + std::to_string(built.sourceWidth) + "x" + std::to_string(built.sourceHeight) +
                         " cached=" + std::to_string(cachedCloud_.sourceWidth) + "x" + std::to_string(cachedCloud_.sourceHeight) +
                         " quality=" + built.quality +
                         " res=" + std::to_string(built.resolution));
      return decisionReason == "unchanged-content";
    }
    cachedCloud_.payload = built.payload;
    cachedCloud_.paramHash = built.paramHash;
    cachedCloud_.quality = built.quality;
    cachedCloud_.sourceId = sourceId;
    cachedCloud_.settingsKey = settingsKey;
    cachedCloud_.contentHash = built.contentHash;
    cachedCloud_.resolution = built.resolution;
    cachedCloud_.sourceWidth = built.sourceWidth;
    cachedCloud_.sourceHeight = built.sourceHeight;
    cachedCloud_.residentSource = built.residentSource;
    cachedCloud_.valid = true;
    if (changed) *changed = true;
    cubeViewerDebugLog(std::string("Accepted cloud payload: reason=") + decisionReason +
                       " source=" + std::to_string(built.sourceWidth) + "x" + std::to_string(built.sourceHeight) +
                       " quality=" + built.quality +
                       " res=" + std::to_string(built.resolution));
    return true;
  }

  void copySourceToDestination(Image* src, Image* dst, const OfxRectI& renderWindow) {
    const int width = renderWindow.x2 - renderWindow.x1;
    if (!src) {
      for (int y = renderWindow.y1; y < renderWindow.y2; ++y) {
        float* dstPix = reinterpret_cast<float*>(dst->getPixelAddress(renderWindow.x1, y));
        if (!dstPix) continue;
        std::fill(dstPix, dstPix + width * 4, 0.0f);
      }
      return;
    }

    for (int y = renderWindow.y1; y < renderWindow.y2; ++y) {
      float* dstPix = reinterpret_cast<float*>(dst->getPixelAddress(renderWindow.x1, y));
      const float* srcPix = reinterpret_cast<const float*>(src->getPixelAddress(renderWindow.x1, y));
      if (!dstPix || !srcPix) continue;
      std::memcpy(dstPix, srcPix, static_cast<size_t>(width) * 4u * sizeof(float));
    }
  }






  bool ensureStageBuffer(size_t pixelCount) {
    std::lock_guard<std::recursive_mutex> lock(stageMutex_);
    const size_t needed = pixelCount * 4u;
    if (stageSrc_.size() < needed) {
      stageSrc_.assign(needed, 0.0f);
    } else if (needed > 0u && stageSrc_.size() > needed + (needed / 2u)) {
      stageSrc_.assign(needed, 0.0f);
    }
    return true;
  }

  float* stageSrcPtr() {
    return stageSrc_.empty() ? nullptr : stageSrc_.data();
  }

  bool getBoolValue(const std::string& name, double time, bool fallback) {
    if (auto* p = fetchBooleanParam(name)) {
      bool value = fallback;
      p->getValueAtTime(time, value);
      return value;
    }
    return fallback;
  }

  int getChoiceValue(const std::string& name, double time, int fallback) {
    if (auto* p = fetchChoiceParam(name)) {
      int value = fallback;
      p->getValueAtTime(time, value);
      return value;
    }
    return fallback;
  }

  std::array<double, 3> getRGBValue(const std::string& name, double time, const std::array<double, 3>& fallback) {
    if (auto* p = fetchRGBParam(name)) {
      double r = fallback[0];
      double g = fallback[1];
      double b = fallback[2];
      p->getValueAtTime(time, r, g, b);
      return {r, g, b};
    }
    return fallback;
  }

  void setStatusLabel(const std::string& text) {
    bool changed = false;
    {
      std::lock_guard<std::mutex> lock(statusMutex_);
      if (pendingStatusText_ != text) {
        pendingStatusText_ = text;
        statusDirty_ = true;
        changed = true;
      }
    }
    if (changed) {
      cubeViewerDebugLog(std::string("Viewer status -> ") + text);
    }
  }

  void flushStatusLabelToHost() {
    std::string text;
    {
      std::lock_guard<std::mutex> lock(statusMutex_);
      if (!statusDirty_) return;
      text = pendingStatusText_;
      statusDirty_ = false;
    }
    if (statusCache_ == text) return;
    statusCache_ = text;
  }

  void syncSecretViewerColorParams(double ) {
    if (auto* p = fetchBooleanParam("cubeViewerHighlightNegatives")) {
      p->setIsSecret(true);
      p->setEnabled(false);
    }
    if (auto* p = fetchRGBParam("cubeViewerOverflowHighlightColor")) {
      p->setIsSecret(true);
      p->setEnabled(false);
    }
    if (auto* p = fetchRGBParam("cubeViewerBackgroundColor")) {
      p->setIsSecret(true);
      p->setEnabled(false);
    }
  }

  int currentChromaticityInputPrimariesChoice(double time) {
    return std::clamp(getChoiceValue("cubeViewerChromaticityInputPrimaries", time,
                                     WorkshopColor::primariesChoiceIndex(
                                         WorkshopColor::ColorPrimariesId::DavinciWideGamut)),
                      0, static_cast<int>(WorkshopColor::primariesCount()) - 1);
  }

  int currentChromaticityInputTransferChoice(double time) {
    return std::clamp(getChoiceValue("cubeViewerChromaticityInputTransfer", time,
                                     WorkshopColor::transferFunctionChoiceIndex(
                                         WorkshopColor::TransferFunctionId::DavinciIntermediate)),
                      0, static_cast<int>(WorkshopColor::transferFunctionCount()) - 1);
  }

  void invalidateCubeViewerCloudState() {
    cubeViewerInputCloudRefreshPending_ = true;
    lastCloudTime_ = std::numeric_limits<double>::quiet_NaN();
    lastCloudBuiltAt_ = std::chrono::steady_clock::time_point{};
    lastCloudSourceId_.clear();
    lastCloudSettingsKey_.clear();
    {
      std::lock_guard<std::mutex> lock(stateMutex_);
      cachedCloud_ = CachedCloud{};
    }
  }

  // if a param changes how the cloud should look, it belongs in this key or the viewer can keep old data
  std::string currentCloudSettingsKey(double time) {
    const int qualityIndex = getChoiceValue("cubeViewerQuality", time, cubeViewerQuality_);
    constexpr int samplingMode = 0;
    const int chromaticityInputPrimaries = currentChromaticityInputPrimariesChoice(time);
    const int chromaticityInputTransfer = currentChromaticityInputTransferChoice(time);
    const auto overflowColor = getRGBValue("cubeViewerOverflowHighlightColor", time, {1.0, 0.0, 0.0});
    const auto backgroundColor = getRGBValue("cubeViewerBackgroundColor", time, {0.0, 0.0, 0.0});
    std::ostringstream oss;
    oss << "quality=" << qualityLabelForIndex(qualityIndex)
        << "|resolution=" << qualityResolutionForIndex(qualityIndex)
        << "|sampling=" << samplingModeLabelForIndex(samplingMode)
        << "|occupancyFill=1"
        << "|scale=100%"
        << "|plotMode=chromaticity"
        << "|chromaticityInputPrimaries=" << chromaticityInputPrimaries
        << "|chromaticityInputTransfer=" << chromaticityInputTransfer
        << "|highlightNegatives=" << (getBoolValue("cubeViewerHighlightNegatives", time, true) ? 1 : 0)
        << "|overflowColor=" << overflowColor[0] << "," << overflowColor[1] << "," << overflowColor[2]
        << "|backgroundColor=" << backgroundColor[0] << "," << backgroundColor[1] << "," << backgroundColor[2];
    return oss.str();
  }

  std::string currentSourceIdentifier(Image* img) {
    if (!img) return {};
    const std::string& uniqueId = img->getUniqueIdentifier();
    return uniqueId;
  }



  std::string buildParamsPayload(double time) {
    const uint64_t seq = seqCounter_.fetch_add(1, std::memory_order_relaxed);
    const int qualityIndex = getChoiceValue("cubeViewerQuality", time, cubeViewerQuality_);
    constexpr int samplingMode = 0;
    constexpr int pointShape = 0;
    const int resolution = qualityResolutionForIndex(qualityIndex);
    constexpr bool onTop = true;
    constexpr double kViewerPointSizeForPayload = 1.1;
    const double pointSize = kViewerPointSizeForPayload;
    const double pointDensity = derivedDensityScaleForPointSize(pointSize);
    const int chromaticityInputPrimaries = currentChromaticityInputPrimariesChoice(time);
    const int chromaticityInputTransfer = currentChromaticityInputTransferChoice(time);
    const int chromaticityOverlayPrimaries =
        WorkshopColor::primariesChoiceIndex(WorkshopColor::ColorPrimariesId::Rec709);
    constexpr bool chromaticityPlanckianLocus = true;
    const bool highlightOverflow = getBoolValue("cubeViewerHighlightNegatives", time, true);
    const auto overflowColor = getRGBValue("cubeViewerOverflowHighlightColor", time, {1.0, 0.0, 0.0});
    const auto backgroundColor = getRGBValue("cubeViewerBackgroundColor", time, {0.0, 0.0, 0.0});
    const std::string cloudSettingsKey = currentCloudSettingsKey(time);
    std::ostringstream oss;
    oss << "{\"type\":\"params\",\"seq\":" << seq
        << ",\"senderId\":\"" << jsonEscape(senderId_) << "\""
        << ",\"pluginControlSocket\":\"" << jsonEscape(pluginControlSocketPath_) << "\""
        << ",\"sourceMode\":\"input\""
        << ",\"plotMode\":\"chromaticity\""
        << ",\"cloudSettingsKey\":\"" << jsonEscape(cloudSettingsKey) << "\""
        << ",\"chromaticityInputPrimaries\":" << chromaticityInputPrimaries
        << ",\"chromaticityInputTransfer\":" << chromaticityInputTransfer
        << ",\"chromaticityOverlayPrimaries\":" << chromaticityOverlayPrimaries
        << ",\"chromaticityPlanckianLocus\":" << (chromaticityPlanckianLocus ? 1 : 0)
        << ",\"alwaysOnTop\":" << (onTop ? 1 : 0)
        << ",\"quality\":\"" << qualityLabelForIndex(qualityIndex) << "\""
        << ",\"sampling\":\"" << samplingModeLabelForIndex(samplingMode) << "\""
        << ",\"occupancyFill\":1"
        << ",\"scale\":\"100%\""
        << ",\"pointShape\":\"" << pointShapeLabelForIndex(pointShape) << "\""
        << ",\"resolution\":" << resolution
        << ",\"pointSize\":" << pointSize
        << ",\"pointDensity\":" << pointDensity
        << ",\"highlightOverflow\":" << (highlightOverflow ? 1 : 0)
        << ",\"overflowHighlightColorR\":" << overflowColor[0]
        << ",\"overflowHighlightColorG\":" << overflowColor[1]
        << ",\"overflowHighlightColorB\":" << overflowColor[2]
        << ",\"viewerBackgroundColorR\":" << backgroundColor[0]
        << ",\"viewerBackgroundColorG\":" << backgroundColor[1]
        << ",\"viewerBackgroundColorB\":" << backgroundColor[2]
        << ",\"version\":\"" << PLUGIN_VERSION_STR << "\"}\n";
    cubeViewerDebugLog(std::string("Built params payload: plotMode=chromaticity") +
                       " quality=" + qualityLabelForIndex(qualityIndex) +
                       " sampling=" + samplingModeLabelForIndex(samplingMode) +
                       " res=" + std::to_string(resolution) +
                       " highlightOverflow=" + (highlightOverflow ? "1" : "0") +
                       " cloudKey=" + cloudSettingsKey);
    return oss.str();
  }

  std::string buildInputCloudJson(
      const std::string& points,
      const std::string& paramHash,
      const std::string& settingsKey,
      int resolution,
      int qualityIndex) {
    const uint64_t seq = seqCounter_.fetch_add(1, std::memory_order_relaxed);
    std::ostringstream oss;
    oss << "{\"type\":\"input_cloud\",\"seq\":" << seq
        << ",\"senderId\":\"" << jsonEscape(senderId_) << "\""
        << ",\"quality\":\"" << qualityLabelForIndex(qualityIndex) << "\""
        << ",\"resolution\":" << resolution
        << ",\"paramHash\":\"" << jsonEscape(paramHash) << "\""
        << ",\"settingsKey\":\"" << jsonEscape(settingsKey) << "\""
        << ",\"points\":\"" << jsonEscape(points) << "\""
        << "}\n";
    return oss.str();
  }

  std::string buildSourceJson(const CIE_plotMetal::SourcePublishResult& pub,
                              const std::string& settingsKey,
                              int qualityIndex,
                              int inputPrimaries,
                              int inputTransfer) {
    const uint64_t seq = seqCounter_.fetch_add(1, std::memory_order_relaxed);
    std::ostringstream oss;
    oss << "{\"type\":\"source\",\"seq\":" << seq
        << ",\"senderId\":\"" << jsonEscape(senderId_) << "\""
        << ",\"ioSurfaceId\":" << pub.ioSurfaceId
        << ",\"slot\":" << pub.slot
        << ",\"width\":" << pub.width
        << ",\"height\":" << pub.height
        << ",\"fullWidth\":" << pub.fullWidth
        << ",\"fullHeight\":" << pub.fullHeight
        << ",\"format\":\"" << jsonEscape(pub.format) << "\""
        << ",\"readyValue\":" << pub.readyValue
        << ",\"sequence\":" << pub.sequence
        << ",\"contentHash\":" << pub.contentHash
        << ",\"sharedEventHandle\":\"" << jsonEscape(pub.sharedEventHandleB64) << "\""
        << ",\"inputPrimaries\":" << inputPrimaries
        << ",\"inputTransfer\":" << inputTransfer
        << ",\"quality\":\"" << qualityLabelForIndex(qualityIndex) << "\""
        << ",\"settingsKey\":\"" << jsonEscape(settingsKey) << "\""
        << "}\n";
    return oss.str();
  }

  WorkshopColor::Vec3f transformCloudSampleForPlot(double , float r, float g, float b) {
    return WorkshopColor::Vec3f{r, g, b};
  }

  void appendCloudPointSample(std::string* pts, bool* first, float xNorm, float yNorm, float zNegBlend, float r, float g,
                            float b) const {
    if (!pts || !first) return;
    if (!*first) pts->push_back(';');
    *first = false;
    char sample[96];
    const int n =
        std::snprintf(sample, sizeof(sample), "%.6f %.6f %.6f %.6f %.6f %.6f", xNorm, yNorm, zNegBlend, r, g, b);
    if (n > 0) pts->append(sample, static_cast<size_t>(n));
  }

  int occupancyBinIndex(float r, float g, float b) const {
    constexpr int kCoreBins = 16;
    constexpr int kOverflowBinsPerAxis = kCoreBins + 2;
    const auto toBin = [kCoreBins, kOverflowBinsPerAxis](float v) -> int {
      if (v < 0.0f) return 0;
      if (v > 1.0f) return kOverflowBinsPerAxis - 1;
      return 1 + std::clamp(static_cast<int>(std::floor(v * static_cast<float>(kCoreBins))), 0, kCoreBins - 1);
    };
    constexpr int binsPerAxis = kOverflowBinsPerAxis;
    const int ri = toBin(r);
    const int gi = toBin(g);
    const int bi = toBin(b);
    return (ri * binsPerAxis + gi) * binsPerAxis + bi;
  }

  template <typename FetchPixelFn>
  CloudBuildResult buildInputCloudPayloadFromWholeImageSamples(int width,
                                                             int height,
                                                             double time,
                                                             bool previewMode,
                                                             FetchPixelFn&& fetchPixel,
                                                             const float* negBlendPerPixel = nullptr) {
    CloudBuildResult out;
    if (width <= 0 || height <= 0) return out;

    struct OccupancyCandidate {
      float xNorm = 0.0f;
      float yNorm = 0.0f;
      float negBlendWeight = 0.0f;
      float r = 0.0f;
      float g = 0.0f;
      float b = 0.0f;
      int bin = 0;
      int binRank = 0;
      uint32_t tie = 0;
    };

    auto negBlendAt = [width, height, negBlendPerPixel](int x, int y) -> float {
      if (!negBlendPerPixel || x < 0 || y < 0 || x >= width || y >= height) return 0.0f;
      return negBlendPerPixel[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)];
    };

    const int qualityIndex = getChoiceValue("cubeViewerQuality", time, cubeViewerQuality_);
    constexpr int samplingMode = 0;
    const int resolution = qualityResolutionForIndex(qualityIndex);
    const int scaledWidth = width;
    const int scaledHeight = height;
    const int pointCount = std::max(512, qualityPointCountForIndex(qualityIndex, previewMode));
    const int maxPrimaryAttempts = pointCount;
    std::string pts;
    pts.reserve(static_cast<size_t>(pointCount) * 52u);
    bool first = true;
    constexpr int occupancyBinsPerAxis = 18;
    std::vector<int> occupancy(static_cast<size_t>(occupancyBinsPerAxis * occupancyBinsPerAxis * occupancyBinsPerAxis), 0);
    int primaryAttempts = 0;
    int primaryAccepted = 0;

    auto sampleUvForAttempt = [&](int attemptIndex, double* outU, double* outV) {
      double u = 0.0;
      double v = 0.0;
      const int grid = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(pointCount)))));
      const int gx = attemptIndex % grid;
      const int gy = attemptIndex / grid;
      u = (static_cast<double>(gx) + 0.5) / static_cast<double>(grid);
      v = (static_cast<double>(gy) + 0.5) / static_cast<double>(grid);
      *outU = std::clamp(u, 0.0, 1.0);
      *outV = std::clamp(v, 0.0, 1.0);
    };

    for (int attemptIndex = 0; attemptIndex < maxPrimaryAttempts && primaryAccepted < pointCount; ++attemptIndex) {
      double u = 0.0;
      double v = 0.0;
      sampleUvForAttempt(attemptIndex, &u, &v);
      ++primaryAttempts;
      const int sx = std::clamp(static_cast<int>(u * static_cast<double>(scaledWidth - 1)), 0, scaledWidth - 1);
      const int sy = std::clamp(static_cast<int>(v * static_cast<double>(scaledHeight - 1)), 0, scaledHeight - 1);
      const int x = std::clamp(static_cast<int>(((static_cast<double>(sx) + 0.5) / static_cast<double>(scaledWidth)) * static_cast<double>(width)), 0, width - 1);
      const int y = std::clamp(static_cast<int>(((static_cast<double>(sy) + 0.5) / static_cast<double>(scaledHeight)) * static_cast<double>(height)), 0, height - 1);
      const float* pix = fetchPixel(x, y);
      if (!pix) continue;
      const WorkshopColor::Vec3f linearSample =
          transformCloudSampleForPlot(time, pix[0], pix[1], pix[2]);
      const float r = linearSample.x;
      const float g = linearSample.y;
      const float b = linearSample.z;
      const float xNorm = static_cast<float>((static_cast<double>(x) + 0.5) / static_cast<double>(width));
      const float yNorm = static_cast<float>((static_cast<double>(y) + 0.5) / static_cast<double>(height));
      appendCloudPointSample(&pts, &first, xNorm, yNorm, negBlendAt(x, y), r, g, b);
      ++occupancy[occupancyBinIndex(r, g, b)];
      ++primaryAccepted;
    }

    {
      const int extraPointCount = std::max(2048, pointCount / (previewMode ? 4 : 2));
      const int candidateTarget = std::min(std::max(extraPointCount * 3, 8192), previewMode ? 32768 : 131072);
      const int maxCandidateAttempts = candidateTarget;
      std::vector<int> binCandidateRank(occupancy.size(), 0);
      std::vector<OccupancyCandidate> candidates;
      candidates.reserve(static_cast<size_t>(candidateTarget));
      for (int attemptIndex = 0; attemptIndex < maxCandidateAttempts &&
                                static_cast<int>(candidates.size()) < candidateTarget; ++attemptIndex) {
        double u = halton(static_cast<uint32_t>(attemptIndex + 1), 2);
        double v = halton(static_cast<uint32_t>(attemptIndex + 1), 3);
        const int sx = std::clamp(static_cast<int>(u * static_cast<double>(scaledWidth - 1)), 0, scaledWidth - 1);
        const int sy = std::clamp(static_cast<int>(v * static_cast<double>(scaledHeight - 1)), 0, scaledHeight - 1);
        const int x = std::clamp(static_cast<int>(((static_cast<double>(sx) + 0.5) / static_cast<double>(scaledWidth)) * static_cast<double>(width)), 0, width - 1);
        const int y = std::clamp(static_cast<int>(((static_cast<double>(sy) + 0.5) / static_cast<double>(scaledHeight)) * static_cast<double>(height)), 0, height - 1);
        const float* pix = fetchPixel(x, y);
        if (!pix) continue;
        const WorkshopColor::Vec3f linearSample =
            transformCloudSampleForPlot(time, pix[0], pix[1], pix[2]);
        const float r = linearSample.x;
        const float g = linearSample.y;
        const float b = linearSample.z;
        const int bin = occupancyBinIndex(r, g, b);
        OccupancyCandidate candidate{};
        candidate.xNorm = static_cast<float>((static_cast<double>(x) + 0.5) / static_cast<double>(width));
        candidate.yNorm = static_cast<float>((static_cast<double>(y) + 0.5) / static_cast<double>(height));
        candidate.negBlendWeight = negBlendAt(x, y);
        candidate.r = r;
        candidate.g = g;
        candidate.b = b;
        candidate.bin = bin;
        candidate.binRank = binCandidateRank[bin]++;
        candidate.tie = static_cast<uint32_t>(attemptIndex);
        candidates.push_back(candidate);
      }
      std::sort(candidates.begin(), candidates.end(), [&](const OccupancyCandidate& a, const OccupancyCandidate& b) {
        if (occupancy[a.bin] != occupancy[b.bin]) return occupancy[a.bin] < occupancy[b.bin];
        if (a.binRank != b.binRank) return a.binRank < b.binRank;
        return a.tie < b.tie;
      });
      const int appendCount = std::min<int>(extraPointCount, static_cast<int>(candidates.size()));
      pts.reserve(pts.size() + static_cast<size_t>(appendCount) * 52u);
      for (int i = 0; i < appendCount; ++i) {
        const auto& candidate = candidates[static_cast<size_t>(i)];
        appendCloudPointSample(&pts, &first, candidate.xNorm, candidate.yNorm, candidate.negBlendWeight, candidate.r,
                               candidate.g, candidate.b);
      }
    }

    std::ostringstream hash;
    hash << width << 'x' << height << ':' << resolution << ':' << qualityLabelForIndex(qualityIndex)
         << ":sampling=" << samplingModeLabelForIndex(samplingMode)
         << ":occupancyFill=1"
         << ":scale=100%";
    out.paramHash = hash.str();
    out.contentHash = fnv1a64(pts);
    out.payload = buildInputCloudJson(pts, out.paramHash, currentCloudSettingsKey(time), resolution, qualityIndex);
    out.quality = qualityLabelForIndex(qualityIndex);
    out.resolution = resolution;
    out.sourceWidth = width;
    out.sourceHeight = height;
    out.success = !pts.empty();
    if (!out.success) {
      cubeViewerDebugLog(std::string("Whole-image cloud build produced zero samples (attempts=") +
                         std::to_string(primaryAttempts) + " accepted=" + std::to_string(primaryAccepted) + ").");
    } else {
      cubeViewerDebugLog(std::string("Built whole-image cloud payload: quality=") + out.quality +
                         " sampling=" + samplingModeLabelForIndex(samplingMode) +
                         " occupancyFill=1" +
                         " attempts=" + std::to_string(primaryAttempts) +
                         " accepted=" + std::to_string(primaryAccepted) +
                         " res=" + std::to_string(out.resolution) +
                         " pointBytes=" + std::to_string(pts.size()) +
                         " hash=" + out.paramHash);
    }
    return out;
  }

  CloudBuildResult buildInputCloudPayloadFromWholeImage(Image* src, double time, bool previewMode) {
    CloudBuildResult out;
    if (!src) return out;
    const OfxRectI bounds = src->getBounds();
    const int width = bounds.x2 - bounds.x1;
    const int height = bounds.y2 - bounds.y1;
    return buildInputCloudPayloadFromWholeImageSamples(width, height, time, previewMode, [&](int x, int y) -> const float* {
      return reinterpret_cast<const float*>(src->getPixelAddress(bounds.x1 + x, bounds.y1 + y));
    });
  }

  CloudBuildResult buildInputCloudPayloadFromWholeImageBuffer(const float* srcBase,
                                                              size_t srcRowBytes,
                                                              int width,
                                                              int height,
                                                              double time,
                                                              bool previewMode,
                                                              const float* negBlendPerPixel = nullptr) {
    return buildInputCloudPayloadFromWholeImageSamples(
        width,
        height,
        time,
        previewMode,
        [&](int x, int y) -> const float* {
          if (!srcBase) return nullptr;
          const char* rowBase = reinterpret_cast<const char*>(srcBase) + static_cast<size_t>(y) * srcRowBytes;
          return reinterpret_cast<const float*>(rowBase) + static_cast<size_t>(x) * 4u;
        },
        negBlendPerPixel);
  }

  CloudBuildResult buildInputCloudPayload(Image* src, double time, bool previewMode) {
    return buildInputCloudPayloadFromWholeImage(src, time, previewMode);
  }


  CloudBuildResult buildInputCloudPayloadFromBuffer(const float* srcBase,
                                                    size_t srcRowBytes,
                                                    int width,
                                                    int height,
                                                    double time,
                                                    bool previewMode,
                                                    const float* negBlendPerPixel = nullptr) {
    return buildInputCloudPayloadFromWholeImageBuffer(srcBase, srcRowBytes, width, height, time, previewMode,
                                                      negBlendPerPixel);
  }

  bool fullSourceDimensions(Image* src, int* width, int* height, int* x1, int* y1) {
    if (!src || !width || !height || !x1 || !y1) return false;
    const OfxRectI bounds = src->getBounds();
    const int w = bounds.x2 - bounds.x1;
    const int h = bounds.y2 - bounds.y1;
    if (w <= 0 || h <= 0) return false;
    *width = w;
    *height = h;
    *x1 = bounds.x1;
    *y1 = bounds.y1;
    return true;
  }

#if defined(CIE_PLOT_HAS_CUDA)
  bool renderCUDAHostBuffers(
      Image* src,
      Image* dst,
      const RenderArguments& args,
      bool needCloud,
      bool previewMode,
      CloudBuildResult* built,
      const OverlayStripData* overlay) {
    if (!args.isEnabledCudaRender || args.pCudaStream == nullptr || !src || !dst) return false;
    const void* srcRaw = src->getPixelData();
    void* dstRaw = dst->getPixelData();
    if (!srcRaw || !dstRaw) return false;

    const int renderWidth = args.renderWindow.x2 - args.renderWindow.x1;
    const int renderHeight = args.renderWindow.y2 - args.renderWindow.y1;
    const size_t packedRowBytes = static_cast<size_t>(renderWidth) * 4u * sizeof(float);
    size_t srcRowBytes = static_cast<size_t>(std::abs(src->getRowBytes()));
    size_t dstRowBytes = static_cast<size_t>(std::abs(dst->getRowBytes()));
    if (srcRowBytes == 0) srcRowBytes = packedRowBytes;
    if (dstRowBytes == 0) dstRowBytes = packedRowBytes;
    if (srcRowBytes < packedRowBytes || dstRowBytes < packedRowBytes) return false;

    const size_t offset =
        static_cast<size_t>(args.renderWindow.y1) * srcRowBytes + static_cast<size_t>(args.renderWindow.x1) * 4u * sizeof(float);
    const size_t dstOffset =
        static_cast<size_t>(args.renderWindow.y1) * dstRowBytes + static_cast<size_t>(args.renderWindow.x1) * 4u * sizeof(float);
    const char* srcBytes = reinterpret_cast<const char*>(srcRaw) + offset;
    char* dstBytes = reinterpret_cast<char*>(dstRaw) + dstOffset;
    cudaStream_t stream = reinterpret_cast<cudaStream_t>(args.pCudaStream);

    if (cudaMemcpy2DAsync(dstBytes, dstRowBytes, srcBytes, srcRowBytes, packedRowBytes, static_cast<size_t>(renderHeight),
                          cudaMemcpyDeviceToDevice, stream) != cudaSuccess) {
      return false;
    }

    if (overlay != nullptr && overlay->width > 0 && overlay->height > 0 && !overlay->pixels.empty()) {
      const size_t overlayPackedRowBytes = static_cast<size_t>(overlay->width) * 4u * sizeof(float);
      const size_t overlayDstOffset =
          static_cast<size_t>(overlay->y1) * dstRowBytes + static_cast<size_t>(overlay->x1) * 4u * sizeof(float);
      char* overlayDstBytes = reinterpret_cast<char*>(dstRaw) + overlayDstOffset;
      if (cudaMemcpy2DAsync(overlayDstBytes,
                            dstRowBytes,
                            overlay->pixels.data(),
                            overlayPackedRowBytes,
                            overlayPackedRowBytes,
                            static_cast<size_t>(overlay->height),
                            cudaMemcpyHostToDevice,
                            stream) != cudaSuccess) {
        return false;
      }
    }

    if (!needCloud) return true;


    int fullWidth = 0;
    int fullHeight = 0;
    int fullX1 = 0;
    int fullY1 = 0;
    if (!fullSourceDimensions(src, &fullWidth, &fullHeight, &fullX1, &fullY1)) return false;
    const size_t fullPackedRowBytes = static_cast<size_t>(fullWidth) * 4u * sizeof(float);
    const size_t fullOffset =
        static_cast<size_t>(fullY1) * srcRowBytes + static_cast<size_t>(fullX1) * 4u * sizeof(float);
    const char* fullSrcBytes = reinterpret_cast<const char*>(srcRaw) + fullOffset;
    if (!ensureStageBuffer(static_cast<size_t>(fullWidth) * static_cast<size_t>(fullHeight))) return false;
    float* readback = stageSrcPtr();
    if (!readback) return false;
    if (cudaMemcpy2DAsync(readback,
                          fullPackedRowBytes,
                          fullSrcBytes,
                          srcRowBytes,
                          fullPackedRowBytes,
                          static_cast<size_t>(fullHeight),
                          cudaMemcpyDeviceToHost,
                          stream) != cudaSuccess) {
      return false;
    }
    if (cudaStreamSynchronize(stream) != cudaSuccess) return false;
    if (built != nullptr) {
      *built = buildInputCloudPayloadFromBuffer(readback, fullPackedRowBytes, fullWidth, fullHeight, args.time, previewMode);
    }
    return true;
  }
#endif

  bool tryRenderGpuBackends(
      Image* src,
      Image* dst,
      const RenderArguments& args,
      bool needCloud,
      bool previewMode,
      CloudBuildResult* built,
      const OverlayStripData* overlay) {
#if defined(CIE_PLOT_HAS_CUDA)
    if (renderCUDAHostBuffers(src, dst, args, needCloud, previewMode, built, overlay)) return true;
#endif
#if defined(__APPLE__)
    if (src && dst && args.isEnabledMetalRender && args.pMetalCmdQ != nullptr && src->getPixelData() != nullptr &&
        dst->getPixelData() != nullptr) {
      const int renderWidth = args.renderWindow.x2 - args.renderWindow.x1;
      const int renderHeight = args.renderWindow.y2 - args.renderWindow.y1;
      const size_t packedRowBytes = static_cast<size_t>(renderWidth) * 4u * sizeof(float);
      size_t srcRowBytes = static_cast<size_t>(std::abs(src->getRowBytes()));
      size_t dstRowBytes = static_cast<size_t>(std::abs(dst->getRowBytes()));
      if (srcRowBytes == 0) srcRowBytes = packedRowBytes;
      if (dstRowBytes == 0) dstRowBytes = packedRowBytes;
      if (!needCloud) {
        if (CIE_plotMetal::copyHostBuffers(src->getPixelData(),
                                                 dst->getPixelData(),
                                                 renderWidth,
                                                 renderHeight,
                                                 srcRowBytes,
                                                 dstRowBytes,
                                                 args.renderWindow.x1,
                                                 args.renderWindow.y1,
                                                 args.pMetalCmdQ,
                                                 overlay != nullptr ? overlay->pixels.data() : nullptr,
                                                 overlay != nullptr ? overlay->x1 : 0,
                                                 overlay != nullptr ? overlay->y1 : 0,
                                                 overlay != nullptr ? overlay->width : 0,
                                                 overlay != nullptr ? overlay->height : 0)) {
          return true;
        }
      } else {
        int fullWidth = 0;
        int fullHeight = 0;
        int fullX1 = 0;
        int fullY1 = 0;
        if (!fullSourceDimensions(src, &fullWidth, &fullHeight, &fullX1, &fullY1)) return false;
        const int qualityIndex = getChoiceValue("cubeViewerQuality", args.time, cubeViewerQuality_);
        CIE_plotMetal::SourcePublishResult pub{};
        std::ostringstream hashSeed;
        hashSeed << fullWidth << 'x' << fullHeight << ':' << fullX1 << ',' << fullY1;
        const uint64_t seedHash = fnv1a64(hashSeed.str());
        if (CIE_plotMetal::publishResidentSource(src->getPixelData(),
                                                 dst->getPixelData(),
                                                 renderWidth,
                                                 renderHeight,
                                                 srcRowBytes,
                                                 dstRowBytes,
                                                 args.renderWindow.x1,
                                                 args.renderWindow.y1,
                                                 args.pMetalCmdQ,
                                                 fullWidth,
                                                 fullHeight,
                                                 fullX1,
                                                 fullY1,
                                                 qualityIndex,
                                                 seedHash,
                                                 &pub) &&
            pub.success) {
          if (built != nullptr) {
            built->success = true;
            built->residentSource = true;
            built->contentHash = pub.contentHash;
            built->sourceWidth = pub.fullWidth;
            built->sourceHeight = pub.fullHeight;
            built->quality = qualityLabelForIndex(qualityIndex);
            built->resolution = qualityResolutionForIndex(qualityIndex);
            built->paramHash = currentCloudSettingsKey(args.time);
            built->payload = buildSourceJson(pub,
                                             currentCloudSettingsKey(args.time),
                                             qualityIndex,
                                             currentChromaticityInputPrimariesChoice(args.time),
                                             currentChromaticityInputTransferChoice(args.time));
            cubeViewerDebugLog(std::string("Published resident source slot=") + std::to_string(pub.slot) +
                               " proxy=" + std::to_string(pub.width) + "x" + std::to_string(pub.height) +
                               " seq=" + std::to_string(pub.sequence) +
                               " hash=" + std::to_string(pub.contentHash));
          }
          return true;
        }
        const size_t fullPackedRowBytes = static_cast<size_t>(fullWidth) * 4u * sizeof(float);
        if (!ensureStageBuffer(static_cast<size_t>(fullWidth) * static_cast<size_t>(fullHeight))) return false;
        float* readback = stageSrcPtr();
        if (!readback) return false;
        cubeViewerDebugLog("Resident source publish failed; falling back to Metal readback cloud path.");
        if (CIE_plotMetal::copyHostBuffersReadback(src->getPixelData(),
                                                         dst->getPixelData(),
                                                         fullWidth,
                                                         fullHeight,
                                                         srcRowBytes,
                                                         dstRowBytes,
                                                         fullX1,
                                                         fullY1,
                                                         args.pMetalCmdQ,
                                                         readback,
                                                         fullPackedRowBytes)) {
          if (built != nullptr) {
            *built = buildInputCloudPayloadFromBuffer(readback, fullPackedRowBytes, fullWidth, fullHeight, args.time, previewMode);
          }
          return true;
        }
      }
    }
#endif
    return false;
  }

  bool shouldUseInteractivePreview(std::chrono::steady_clock::time_point now) {
    return now < previewModeUntil_;
  }

  int steadyStateCloudIntervalMs(bool previewMode) const {
    if (previewMode) return 10;
    switch (cubeViewerQuality_) {
      case 0: return 20;
      case 1: return 32;
      default: return 48;
    }
  }

  bool shouldEmitSteadyStateCloud(double time, const std::string& sourceId, const std::string& settingsKey, bool previewMode) {
    if (!cubeViewerRequested_) return false;
    if (cubeViewerInputCloudRefreshPending_) return false;
    const auto now = std::chrono::steady_clock::now();
    const bool interpretationMismatch =
        (!settingsKey.empty() && settingsKey != lastCloudSettingsKey_) ||
        (!sourceId.empty() && sourceId != lastCloudSourceId_);
    if (!interpretationMismatch && cloudQueuedOrInFlight_.load(std::memory_order_relaxed)) return false;
    if (!settingsKey.empty() && settingsKey != lastCloudSettingsKey_) return true;
    if (!sourceId.empty() && sourceId != lastCloudSourceId_) {
      if (getBoolValue("cubeViewerPerformanceMode", time, false) && lastCloudBuiltAt_ != std::chrono::steady_clock::time_point{}) {
        const auto elapsedSinceLastBuild =
            std::chrono::duration_cast<std::chrono::milliseconds>(now - lastCloudBuiltAt_).count();
        if (elapsedSinceLastBuild < 750) return false;
      }
      return true;
    }
    if (lastCloudBuiltAt_ == std::chrono::steady_clock::time_point{}) return true;
    const auto elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(now - lastCloudBuiltAt_).count();
    int intervalMs = steadyStateCloudIntervalMs(previewMode);
    if (getBoolValue("cubeViewerPerformanceMode", time, false)) intervalMs = std::max(intervalMs, 750);
    return elapsedMs >= intervalMs;
  }

  int64_t monotonicNowMs() const {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
  }

  void markViewerTransportActivity() {
    lastViewerTransportActivityMs_.store(monotonicNowMs(), std::memory_order_relaxed);
  }

  void startIoWorker() {
    if (ioThread_.joinable()) return;
    ioStop_ = false;
    ioThread_ = std::thread([this]() { ioWorkerLoop(); });
  }

  void stopIoWorker() {
    {
      std::lock_guard<std::mutex> lock(ioMutex_);
      ioStop_ = true;
    }
    ioCv_.notify_all();
    if (ioThread_.joinable()) ioThread_.join();
  }

  void startStatusThread() {
    if (statusThread_.joinable()) return;
    statusStop_ = false;
    statusThread_ = std::thread([this]() { statusLoop(); });
  }

  void stopStatusThread() {
    statusStop_ = true;
    if (statusThread_.joinable()) statusThread_.join();
  }

  void releaseViewerRuntimeResources() {
    {
      std::lock_guard<std::mutex> lock(ioMutex_);
      pendingParams_ = PendingMessage{};
      pendingCloud_ = PendingMessage{};
      cloudQueuedOrInFlight_.store(false, std::memory_order_relaxed);
    }
    lastViewerTransportActivityMs_.store(0, std::memory_order_relaxed);
    {
      std::lock_guard<std::recursive_mutex> lock(stageMutex_);
      stageSrc_.clear();
      stageSrc_.shrink_to_fit();
    }
#if defined(__APPLE__)
    CIE_plotMetal::resetResidentSourcePublisher();
#endif
  }

  void markViewerInactive(const std::string& reason) {
    cubeViewerRequested_ = false;
    cubeViewerConnected_ = false;
    cubeViewerWindowUsable_ = false;
    cubeViewerInputCloudRefreshPending_ = false;
    lastCloudBuiltAt_ = std::chrono::steady_clock::time_point{};
    lastHeartbeatAt_ = std::chrono::steady_clock::time_point{};
    lastCloudSourceId_.clear();
    lastCloudSettingsKey_.clear();
    releaseViewerRuntimeResources();
    setStatusLabel("Disconnected");
    cubeViewerDebugLog(reason);
  }

  void statusLoop() {
    int failedProbeCount = 0;
    while (!statusStop_) {
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
      if (statusStop_) break;
      if (!cubeViewerRequested_) {
        failedProbeCount = 0;
        continue;
      }

      ViewerProbeResult probe = probeViewer();
      if (!probe.ok) {
        const bool hadViewerSession = cubeViewerConnected_ || cubeViewerWindowUsable_ ||
                                      lastHeartbeatAt_ != std::chrono::steady_clock::time_point{};
        const auto now = std::chrono::steady_clock::now();
        const auto msSinceHeartbeat = lastHeartbeatAt_ == std::chrono::steady_clock::time_point{}
                                          ? std::chrono::milliseconds::max().count()
                                          : std::chrono::duration_cast<std::chrono::milliseconds>(now - lastHeartbeatAt_).count();
        const int64_t lastTransportActivityMs = lastViewerTransportActivityMs_.load(std::memory_order_relaxed);
        const int64_t msSinceTransportActivity =
            lastTransportActivityMs > 0 ? (monotonicNowMs() - lastTransportActivityMs)
                                        : std::numeric_limits<int64_t>::max();
        const bool transportBusy = cloudQueuedOrInFlight_.load(std::memory_order_relaxed) ||
                                   msSinceTransportActivity < 3000;
        if (hadViewerSession && transportBusy) {
          failedProbeCount = 0;
          setStatusLabel("Live");
          cubeViewerDebugLog("Viewer probe deferred while transport is still active.");
          continue;
        }

        ++failedProbeCount;
        cubeViewerConnected_ = false;
        cubeViewerWindowUsable_ = false;
        if (hadViewerSession && failedProbeCount >= 5 && msSinceHeartbeat >= 1000) {
          markViewerInactive("Viewer closed or unreachable; auto-disconnecting.");
          failedProbeCount = 0;
          continue;
        }
        if (failedProbeCount == 1 || failedProbeCount % 10 == 0) {
          cubeViewerDebugLog(hadViewerSession
                                 ? std::string("Viewer probe failed after connection; retrying. count=") + std::to_string(failedProbeCount)
                                 : "Viewer probe failed while connecting; retrying.");
        }
        setStatusLabel("Connecting...");
        continue;
      }

      failedProbeCount = 0;
      cubeViewerConnected_ = true;
      cubeViewerWindowUsable_ = probe.visible && !probe.iconified;
      lastHeartbeatAt_ = std::chrono::steady_clock::now();
      if (!probe.visible || probe.iconified) {
        markViewerInactive(probe.iconified ? "Viewer minimized; auto-disconnecting."
                                           : "Viewer hidden; auto-disconnecting.");
        continue;
      }

      setStatusLabel("Live");
    }
  }

  void enqueueParamsMessage(const std::string& payload, const std::string& reason) {
    markViewerTransportActivity();
    {
      std::lock_guard<std::mutex> lock(ioMutex_);
      pendingParams_.payload = payload;
      pendingParams_.reason = reason;
      pendingParams_.valid = true;
    }
    cubeViewerDebugLog(std::string("Queued params payload bytes=") + std::to_string(payload.size()) +
                       " reason=" + reason);
    ioCv_.notify_one();
  }



  void enqueueCloudMessage(double time, const std::string& payload, const std::string& reason) {
    // params right before cloud so cloudSettingsKey always matches what the viewer just got
    if (cubeViewerRequested_) {
      enqueueParamsMessage(buildParamsPayload(time), std::string("with-cloud/") + reason);
    }
    markViewerTransportActivity();
    {
      std::lock_guard<std::mutex> lock(ioMutex_);
      pendingCloud_.payload = payload;
      pendingCloud_.reason = reason;
      pendingCloud_.valid = true;
      cloudQueuedOrInFlight_.store(true, std::memory_order_relaxed);
    }
    cubeViewerDebugLog(std::string("Queued cloud payload bytes=") + std::to_string(payload.size()) +
                       " reason=" + reason);
    ioCv_.notify_one();
  }

  void enqueueSourceMessage(double time, const std::string& payload, const std::string& reason) {
    if (cubeViewerRequested_) {
      enqueueParamsMessage(buildParamsPayload(time), std::string("with-source/") + reason);
    }
    markViewerTransportActivity();
    {
      std::lock_guard<std::mutex> lock(ioMutex_);
      pendingCloud_.payload = payload;
      pendingCloud_.reason = reason;
      pendingCloud_.valid = true;
      cloudQueuedOrInFlight_.store(true, std::memory_order_relaxed);
    }
    cubeViewerDebugLog(std::string("Queued source payload bytes=") + std::to_string(payload.size()) +
                       " reason=" + reason);
    ioCv_.notify_one();
  }



  bool trySendCachedCloud(double time, const std::string& reason) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    if (!cachedCloud_.valid) {
      cubeViewerDebugLog(std::string("Cached cloud miss: reason=") + reason);
      return false;
    }
    const int qualityIndex = getChoiceValue("cubeViewerQuality", time, cubeViewerQuality_);
    const int resolution = qualityResolutionForIndex(qualityIndex);
    const std::string settingsKey = currentCloudSettingsKey(time);
    if (cachedCloud_.resolution != resolution ||
        cachedCloud_.quality != qualityLabelForIndex(qualityIndex) ||
        cachedCloud_.settingsKey != settingsKey) {
      cubeViewerDebugLog(std::string("Cached cloud stale for current settings: reason=") + reason);
      return false;
    }
    if (cachedCloud_.residentSource) {
      enqueueSourceMessage(time, cachedCloud_.payload, reason + "/cached");
    } else {
      enqueueCloudMessage(time, cachedCloud_.payload, reason + "/cached");
    }
    cubeViewerInputCloudRefreshPending_ = false;
    cubeViewerDebugLog(std::string("Cached cloud queued: reason=") + reason +
                       " quality=" + cachedCloud_.quality +
                       " res=" + std::to_string(cachedCloud_.resolution) +
                       (cachedCloud_.residentSource ? " resident=1" : ""));
    return true;
  }


  // ne pas bloquer
  void ioWorkerLoop() {
    for (;;) {
      PendingMessage params;
      PendingMessage cloud;
      {
        std::unique_lock<std::mutex> lock(ioMutex_);
        ioCv_.wait(lock, [this] { return ioStop_ || pendingParams_.valid || pendingCloud_.valid; });
        if (ioStop_) break;
        if (pendingParams_.valid) {
          params = pendingParams_;
          pendingParams_.valid = false;
        }
        if (pendingCloud_.valid) {
          cloud = pendingCloud_;
          pendingCloud_.valid = false;
        }
      }
      if (params.valid) {
        cubeViewerDebugLog(std::string("Sending params payload bytes=") + std::to_string(params.payload.size()) +
                           " reason=" + params.reason);
        if (sendViewerMessageWithRetry(params.payload, false)) {
          markViewerTransportActivity();
          cubeViewerConnected_ = true;
          cubeViewerWindowUsable_ = true;
          setStatusLabel("Live");
          cubeViewerDebugLog("Params payload send succeeded.");
          LSPCiePlotLog::writeInfoLine(std::string("params sent bytes=") + std::to_string(params.payload.size()) +
                                       " reason=" + params.reason);
        } else {
          cubeViewerDebugLog("Params payload send failed.");
          LSP_CIE_PLOT_LOG_ERROR("params_send_failed reason=" + params.reason);
        }
      }
      if (cloud.valid) {
        cubeViewerDebugLog(std::string("Sending cloud payload bytes=") + std::to_string(cloud.payload.size()) +
                           " reason=" + cloud.reason);
        if (sendViewerMessageWithRetry(cloud.payload, true)) {
          markViewerTransportActivity();
          cubeViewerConnected_ = true;
          cubeViewerWindowUsable_ = true;
          setStatusLabel("Live");
          const bool isSource = cloud.payload.find("\"type\":\"source\"") != std::string::npos;
          cubeViewerDebugLog(isSource ? "Source payload send succeeded." : "Cloud payload send succeeded.");
          LSPCiePlotLog::writeInfoLine(std::string(isSource ? "source sent bytes=" : "cloud sent bytes=") +
                                       std::to_string(cloud.payload.size()) + " reason=" + cloud.reason);
        } else {
          cubeViewerDebugLog("Cloud payload send failed.");
          LSP_CIE_PLOT_LOG_ERROR("cloud_send_failed reason=" + cloud.reason);
          cubeViewerInputCloudRefreshPending_ = true;
          {
            std::lock_guard<std::mutex> lock(stateMutex_);
            cachedCloud_.contentHash = 0;
          }
        }
        cloudQueuedOrInFlight_.store(false, std::memory_order_relaxed);
      }
    }
  }

  bool sendViewerMessageWithRetry(const std::string& payload, bool isCloud) {
    const auto retrySleep = cubeViewerConnected_ ? std::chrono::milliseconds(25)
                                                 : std::chrono::milliseconds(60);
    const auto retryBudget = cubeViewerConnected_ ? std::chrono::milliseconds(180)
                                                  : std::chrono::milliseconds(4500);
    const auto deadline = std::chrono::steady_clock::now() + retryBudget;
    int attempt = 1;
    for (;;) {
      if (sendViewerMessage(payload)) return true;
      const auto now = std::chrono::steady_clock::now();
      if (now >= deadline) break;
      cubeViewerDebugLog(std::string(isCloud ? "Cloud" : "Params") +
                         " payload send retry " + std::to_string(attempt) +
                         " budgetMs=" + std::to_string(
                             std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count()));
      ++attempt;
      std::this_thread::sleep_for(retrySleep);
    }
    cubeViewerDebugLog(std::string(isCloud ? "Cloud" : "Params") +
                       " payload send exhausted retry budget after attempts=" + std::to_string(attempt));
    return false;
  }

  bool sendViewerMessage(const std::string& payload) {
#if defined(_WIN32)
    const std::string pipe = cubeViewerPipeName();
    HANDLE pipeHandle = openViewerPipeHandle(pipe);
    if (pipeHandle == INVALID_HANDLE_VALUE) return false;
    DWORD totalWritten = 0;
    BOOL ok = TRUE;
    while (totalWritten < payload.size()) {
      DWORD chunkWritten = 0;
      const DWORD remaining = static_cast<DWORD>(std::min<size_t>(payload.size() - totalWritten, 1u << 20));
      ok = WriteFile(pipeHandle, payload.data() + totalWritten, remaining, &chunkWritten, nullptr);
      if (!ok || chunkWritten == 0) break;
      totalWritten += chunkWritten;
    }
    CloseHandle(pipeHandle);
    return ok && totalWritten == payload.size();
#else
    const std::string sock = cubeViewerPipeName();
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return false;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", sock.c_str());
    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
      cubeViewerDebugLog(std::string("socket connect failed errno=") + std::to_string(errno));
      ::close(fd);
      return false;
    }
    size_t total = 0;
    while (total < payload.size()) {
      const ssize_t sent = ::send(fd, payload.data() + total, payload.size() - total, MSG_NOSIGNAL);
      if (sent <= 0) {
        cubeViewerDebugLog(std::string("socket send failed after ") + std::to_string(total) + "/" +
                           std::to_string(payload.size()) + " errno=" + std::to_string(errno));
        ::close(fd);
        return false;
      }
      total += static_cast<size_t>(sent);
    }
    ::close(fd);
    return true;
#endif
  }



  ViewerProbeResult probeViewer() {
    ViewerProbeResult result;
    const uint64_t seq = seqCounter_.fetch_add(1, std::memory_order_relaxed);
    std::ostringstream payload;
    payload << "{\"type\":\"heartbeat\",\"seq\":" << seq
            << ",\"senderId\":\"" << jsonEscape(senderId_) << "\"}\n";

#if defined(_WIN32)
    const std::string pipe = cubeViewerPipeName();
    HANDLE pipeHandle = openViewerPipeHandle(pipe);
    if (pipeHandle == INVALID_HANDLE_VALUE) return result;
    DWORD written = 0;
    if (!WriteFile(pipeHandle, payload.str().data(), static_cast<DWORD>(payload.str().size()), &written, nullptr)) {
      CloseHandle(pipeHandle);
      return result;
    }
    char buffer[256] = {};
    DWORD read = 0;
    if (!ReadFile(pipeHandle, buffer, sizeof(buffer) - 1, &read, nullptr)) {
      CloseHandle(pipeHandle);
      return result;
    }
    CloseHandle(pipeHandle);
    std::string reply(buffer, buffer + read);
#else
    const std::string sock = cubeViewerPipeName();
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return result;
    timeval tv{};
    tv.tv_sec = 0;
    tv.tv_usec = 100000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", sock.c_str());
    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
      cubeViewerDebugLog(std::string("heartbeat connect failed errno=") + std::to_string(errno));
      ::close(fd);
      return result;
    }
    const std::string msg = payload.str();
    size_t total = 0;
    while (total < msg.size()) {
      const ssize_t sent = ::send(fd, msg.data() + total, msg.size() - total, MSG_NOSIGNAL);
      if (sent <= 0) {
        cubeViewerDebugLog(std::string("heartbeat send failed after ") + std::to_string(total) + "/" +
                           std::to_string(msg.size()) + " errno=" + std::to_string(errno));
        ::close(fd);
        return result;
      }
      total += static_cast<size_t>(sent);
    }
    char buffer[256] = {};
    const ssize_t r = ::recv(fd, buffer, sizeof(buffer) - 1, 0);
    ::close(fd);
    if (r <= 0) return result;
    std::string reply(buffer, buffer + r);
#endif
    result.ok = reply.find("\"type\":\"heartbeat_ack\"") != std::string::npos;
    result.visible = reply.find("\"visible\":0") == std::string::npos;
    result.iconified = reply.find("\"iconified\":1") != std::string::npos;
    result.focused = reply.find("\"focused\":0") == std::string::npos;
    if (result.ok && (!hasLoggedHeartbeatProbe_ || !sameViewerProbeState(result, lastLoggedHeartbeatProbe_))) {
      cubeViewerDebugLog(std::string("Heartbeat ok visible=") + (result.visible ? "1" : "0") +
                         " iconified=" + (result.iconified ? "1" : "0") +
                         " focused=" + (result.focused ? "1" : "0"));
      lastLoggedHeartbeatProbe_ = result;
      hasLoggedHeartbeatProbe_ = true;
    }
    return result;
  }



  void ensurePluginControlSocketPath() {
    if (!pluginControlSocketPath_.empty()) return;
#if defined(_WIN32)
    std::ostringstream oss;
    oss << "\\\\.\\pipe\\LSP_CIE_PLOT_CTRL_" << GetCurrentProcessId() << '_' << std::hex
        << (fnv1a64(senderId_) & 0xffffffu);
    pluginControlSocketPath_ = oss.str();
#else
    std::ostringstream oss;
    oss << "/tmp/lspciec_" << static_cast<int>(getpid()) << '_' << std::hex << (fnv1a64(senderId_) & 0xffffffu)
        << ".sock";
    pluginControlSocketPath_ = oss.str();
#endif
  }

  bool handleViewerControlJsonLine(const std::string& line) {
    if (line.find("\"type\":\"shutdown_control\"") != std::string::npos) {
      return true;
    }
    return false;
  }

#if defined(_WIN32)
  void controlListenerLoopWin() {
    while (!controlStop_.load(std::memory_order_relaxed)) {
      HANDLE h = CreateNamedPipeA(
          pluginControlSocketPath_.c_str(),
          PIPE_ACCESS_INBOUND,
          PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
          255,
          65536,
          65536,
          0,
          nullptr);
      if (h == INVALID_HANDLE_VALUE) {
        Sleep(50);
        continue;
      }
      const BOOL connected =
          ConnectNamedPipe(h, nullptr) ? TRUE : (GetLastError() == ERROR_PIPE_CONNECTED);
      if (!connected) {
        CloseHandle(h);
        continue;
      }
      std::string buffer;
      while (!controlStop_.load(std::memory_order_relaxed)) {
        DWORD avail = 0;
        if (!PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr)) break;
        if (avail == 0) {
          Sleep(20);
          continue;
        }
        char chunk[4096];
        DWORD n = 0;
        if (!ReadFile(h, chunk, sizeof(chunk), &n, nullptr) || n == 0) break;
        buffer.append(chunk, static_cast<size_t>(n));
        size_t newline = std::string::npos;
        while ((newline = buffer.find('\n')) != std::string::npos) {
          std::string ln = buffer.substr(0, newline);
          buffer.erase(0, newline + 1);
          if (handleViewerControlJsonLine(ln)) {
            controlStop_.store(true, std::memory_order_relaxed);
            break;
          }
        }
        if (controlStop_.load(std::memory_order_relaxed)) break;
      }
      DisconnectNamedPipe(h);
      CloseHandle(h);
      if (controlStop_.load(std::memory_order_relaxed)) break;
    }
  }
#else
  void controlListenerLoopUnix() {
    const std::string sockPath = pluginControlSocketPath_;
    ::unlink(sockPath.c_str());
    const int server = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (server < 0) return;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (sockPath.size() >= sizeof(addr.sun_path)) {
      ::close(server);
      return;
    }
    std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", sockPath.c_str());
    if (::bind(server, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
      ::close(server);
      return;
    }
    if (::listen(server, 4) != 0) {
      ::close(server);
      return;
    }
    while (!controlStop_.load(std::memory_order_relaxed)) {
      fd_set rfds;
      FD_ZERO(&rfds);
      FD_SET(server, &rfds);
      timeval tv{};
      tv.tv_sec = 0;
      tv.tv_usec = 250000;
      const int ready = ::select(server + 1, &rfds, nullptr, nullptr, &tv);
      if (ready <= 0) continue;
      const int client = ::accept(server, nullptr, nullptr);
      if (client < 0) continue;
      std::string buffer;
      char chunk[4096];
      while (!controlStop_.load(std::memory_order_relaxed)) {
        const ssize_t nr = ::recv(client, chunk, sizeof(chunk), 0);
        if (nr <= 0) break;
        buffer.append(chunk, chunk + static_cast<size_t>(nr));
        size_t newline = std::string::npos;
        while ((newline = buffer.find('\n')) != std::string::npos) {
          std::string ln = buffer.substr(0, newline);
          buffer.erase(0, newline + 1);
          if (handleViewerControlJsonLine(ln)) {
            controlStop_.store(true, std::memory_order_relaxed);
            break;
          }
        }
        if (controlStop_.load(std::memory_order_relaxed)) break;
      }
      ::close(client);
      if (controlStop_.load(std::memory_order_relaxed)) break;
    }
    ::close(server);
    ::unlink(sockPath.c_str());
  }
#endif

  void controlListenerLoop() {
#if defined(_WIN32)
    controlListenerLoopWin();
#else
    controlListenerLoopUnix();
#endif
  }

  void startControlListener() {
    ensurePluginControlSocketPath();
    if (pluginControlSocketPath_.empty()) return;
    if (controlThread_.joinable()) return;
    controlStop_.store(false, std::memory_order_relaxed);
    controlThread_ = std::thread([this]() { controlListenerLoop(); });
  }

  void stopControlListener() {
    if (!controlThread_.joinable()) return;
    controlStop_.store(true, std::memory_order_relaxed);
    wakePluginControlSocket(pluginControlSocketPath_,
                            std::string("{\"type\":\"shutdown_control\"}\n"));
    controlThread_.join();
#if !defined(_WIN32)
    if (!pluginControlSocketPath_.empty()) {
      ::unlink(pluginControlSocketPath_.c_str());
    }
#endif
    controlStop_.store(false, std::memory_order_relaxed);
  }

  void openCubeViewerSession(double time) {
    startControlListener();
    startIoWorker();
    startStatusThread();
    ViewerProbeResult existing = probeViewer();
    if (existing.ok) {
      cubeViewerDebugLog("Reusing already running viewer instance.");
      const uint64_t seq = seqCounter_.fetch_add(1, std::memory_order_relaxed);
      std::ostringstream payload;
      payload << "{\"type\":\"bring_to_front\",\"seq\":" << seq
              << ",\"senderId\":\"" << jsonEscape(senderId_) << "\"}\n";
      (void)sendViewerMessage(payload.str());
    } else {
      launchViewerProcess();
    }
    cubeViewerRequested_ = true;
    markViewerTransportActivity();
    cubeViewerConnected_ = existing.ok;
    cubeViewerWindowUsable_ = existing.ok ? (existing.visible && !existing.iconified) : true;
    cubeViewerInputCloudRefreshPending_ = true;
    lastCloudBuiltAt_ = std::chrono::steady_clock::time_point{};
    lastHeartbeatAt_ = existing.ok ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    {
      std::lock_guard<std::mutex> lock(ioMutex_);
      pendingCloud_.valid = false;
      cloudQueuedOrInFlight_.store(false, std::memory_order_relaxed);
    }
    pushParamsUpdate(time, "openCubeViewer");
    (void)trySendCachedCloud(time, "openCubeViewer");
    setStatusLabel(existing.ok ? "Live" : "Connecting...");
    flushStatusLabelToHost();
    cubeViewerDebugLog("Cube viewer session opened.");
    LSPCiePlotLog::writeInfoLine(std::string("viewer session opened senderId=") + senderId_ +
                                 (existing.ok ? " reuse=1" : " reuse=0"));
  }

  void pushParamsUpdate(double time, const std::string& reason) {
    if (!cubeViewerRequested_) return;
    enqueueParamsMessage(buildParamsPayload(time), reason);
  }

  std::vector<std::string> viewerExecutableCandidates() const {
    std::vector<std::string> out;
    const std::string exeName = viewerExecutableName();
    const std::string modulePath = pluginModulePath();
    const std::string moduleDir = parentDir(modulePath);
    const std::string bundleRoot = findBundleRootFromModule(modulePath);
    const char* envOverride = std::getenv("LSP_CIE_PLOT_VIEWER_EXE");
    if (!envOverride || envOverride[0] == '\0') envOverride = std::getenv("CIE_PLOT_VIEWER_EXE");
    if (envOverride && envOverride[0] != '\0') {
      const std::string envPath(envOverride);
      out.push_back(envPath);
      if (!isAbsolutePath(envPath) && !moduleDir.empty()) out.push_back(joinPath(moduleDir, envPath));
    }
    if (!bundleRoot.empty()) {
#if defined(_WIN32)
      out.push_back(joinPath(joinPath(joinPath(bundleRoot, "Contents"), "Win64"), exeName));
#elif defined(__APPLE__)
      out.push_back(joinPath(joinPath(joinPath(bundleRoot, "Contents"), "MacOS"), exeName));
#else
      out.push_back(joinPath(joinPath(joinPath(bundleRoot, "Contents"), "Linux-x86-64"), exeName));
#endif
    }
    if (!moduleDir.empty()) {
      out.push_back(joinPath(moduleDir, exeName));
      const std::string contentsDir = parentDir(moduleDir);
      if (!contentsDir.empty()) {
        out.push_back(joinPath(contentsDir, exeName));
        out.push_back(joinPath(joinPath(contentsDir, "Resources"), exeName));
      }
    }
    const std::string cwdCandidate = joinPath(std::filesystem::current_path().string(), exeName);
    out.push_back(cwdCandidate);
    out.push_back(exeName);
    std::vector<std::string> unique;
    for (const auto& candidate : out) {
      if (candidate.empty()) continue;
      if (std::find(unique.begin(), unique.end(), candidate) == unique.end()) {
        unique.push_back(candidate);
      }
    }
    return unique;
  }



  void launchViewerProcess() {
    const auto candidates = viewerExecutableCandidates();
    std::ostringstream attempted;
#if defined(_WIN32)
    for (const auto& candidate : candidates) {
      const bool literalCandidate = candidate == std::string(viewerExecutableName());
      if (!literalCandidate && !fileExistsForLaunch(candidate)) {
        attempted << (attempted.tellp() > 0 ? "; " : "") << candidate;
        continue;
      }
      cubeViewerDebugLog(std::string("Launching viewer from: ") + candidate);
      STARTUPINFOA si{};
      PROCESS_INFORMATION pi{};
      si.cb = sizeof(si);
      std::string cmdLine = "\"" + candidate + "\"";
      const BOOL ok = CreateProcessA(
          nullptr,
          cmdLine.data(),
          nullptr,
          nullptr,
          FALSE,
          CREATE_NEW_PROCESS_GROUP,
          nullptr,
          literalCandidate ? nullptr : parentDir(candidate).c_str(),
          &si,
          &pi);
      if (ok == TRUE) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        cubeViewerDebugLog(std::string("CreateProcess succeeded: ") + candidate);
        return;
      }
      attempted << (attempted.tellp() > 0 ? "; " : "") << candidate << " (err=" << GetLastError() << ")";
    }
    cubeViewerDebugLog(std::string("Viewer launch failed. attempted: ") + attempted.str());
    setStatusLabel("Viewer launch failed");
#else
    for (const auto& candidate : candidates) {
      const bool literalCandidate = candidate == std::string(viewerExecutableName());
      if (!literalCandidate && !fileExistsForLaunch(candidate)) {
        attempted << (attempted.tellp() > 0 ? "; " : "") << candidate;
        continue;
      }
      cubeViewerDebugLog(std::string("Launching viewer from: ") + candidate);
      pid_t pid = 0;
      const std::string exe = candidate;
      char* const argv[] = {const_cast<char*>(exe.c_str()), nullptr};
      const int spawnErr = posix_spawn(&pid, exe.c_str(), nullptr, nullptr, argv, environ);
      if (spawnErr == 0) {
        cubeViewerDebugLog(std::string("posix_spawn succeeded: ") + candidate);
        return;
      }
      attempted << (attempted.tellp() > 0 ? "; " : "") << candidate << " (err=" << spawnErr << ")";
    }
    cubeViewerDebugLog(std::string("Viewer launch failed. attempted: ") + attempted.str());
    setStatusLabel("Viewer launch failed");
#endif
  }
};
class CIE_plotFactory : public PluginFactoryHelper<CIE_plotFactory> {
 public:
  CIE_plotFactory()
      : PluginFactoryHelper<CIE_plotFactory>(PLUGIN_OFX_IDENTIFIER, PLUGIN_VERSION_MAJOR, PLUGIN_VERSION_MINOR) {}

  void load() override {}
  void unload() override {}

  void describe(ImageEffectDescriptor& d) override {
    d.setLabels(LSP_CIE_PLOT_OFX_LABEL, LSP_CIE_PLOT_OFX_LABEL, LSP_CIE_PLOT_OFX_LABEL);
    d.setPluginGrouping(kPluginGrouping);
    d.setPluginDescription("CIE chromaticity point cloud from the image, with a live viewer (LSP).");
    d.addSupportedContext(eContextFilter);
    d.addSupportedContext(eContextGeneral);
    d.addSupportedBitDepth(eBitDepthFloat);
    d.setSingleInstance(false);
    d.setSupportsTiles(false);
    d.setSupportsMultiResolution(false);
    d.setTemporalClipAccess(false);
  }

  void describeInContext(ImageEffectDescriptor& d, ContextEnum context) override {
    describeCiePlotInContext(d, context);
  }

  ImageEffect* createInstance(OfxImageEffectHandle h, ContextEnum) override {
    return new CIE_plotEffect(h);
  }
};

}

void OFX::Plugin::getPluginIDs(OFX::PluginFactoryArray& ids) {
  static CIE_plotFactory p;
  ids.push_back(&p);
}


