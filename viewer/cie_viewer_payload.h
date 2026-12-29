#pragma once

#include <string>
#include <vector>

#include "cie_viewer_gl_api.h"
#include "color/ColorManagement.h"

namespace cie_viewer {

struct PlotRemapSpec {
  bool highlightOverflow = true;
  float overflowHighlightR = 1.0f;
  float overflowHighlightG = 0.0f;
  float overflowHighlightB = 0.0f;
  WorkshopColor::ChromaticityColorSpec chromaticity{};
  WorkshopColor::Mat3f chromaticityRgbToXyz{};
  WorkshopColor::Vec2f chromaticityWhite{};
};

struct ComputeSessionState {
  bool inputCudaSamplingDemoted = false;
};

struct ResolvedPayload {
  uint64_t seq = 0;
  std::string senderId;
  std::string sourceMode = "input";
  std::string cloudSettingsKey;
  bool alwaysOnTop = true;
  std::string quality = "Low";
  int resolution = 25;
  float pointSize = 1.4f;
  float dotBrightness = 2.5f;
  float pointDensity = 1.0f;
  std::string pointShape = "Circle";
  bool highlightOverflow = true;
  float overflowHighlightR = 1.0f;
  float overflowHighlightG = 0.0f;
  float overflowHighlightB = 0.0f;
  float backgroundColorR = 0.0f;
  float backgroundColorG = 0.0f;
  float backgroundColorB = 0.0f;
  bool identityOverlayEnabled = false;
  int chromaticityInputPrimaries =
      WorkshopColor::primariesChoiceIndex(WorkshopColor::ColorPrimariesId::DavinciWideGamut);
  int chromaticityInputTransfer =
      WorkshopColor::transferFunctionChoiceIndex(WorkshopColor::TransferFunctionId::DavinciIntermediate);
  int chromaticityOverlayPrimaries =
      WorkshopColor::primariesChoiceIndex(WorkshopColor::ColorPrimariesId::Rec709);
  bool plotDisplayLinear = false;
  int plotDisplayLinearTransfer = 0;
  bool chromaticityPlanckianLocus = true;
};

struct InputCloudPayload {
  uint64_t seq = 0;
  std::string senderId;
  std::string quality = "Low";
  int resolution = 25;
  std::string paramHash;
  std::string settingsKey;
  std::string points;
};

struct InputCloudSample {
  float xNorm = 0.5f;
  float yNorm = 0.5f;
  float negBlendWeight = 0.0f;
  float r = 0.0f;
  float g = 0.0f;
  float b = 0.0f;
};

PlotRemapSpec makePlotRemapSpec(const ResolvedPayload& payload);
PlotRemapSpec makePlotRemapSpecWithChromaticityDiagram(const ResolvedPayload& payload, int diagramChoice);

std::string overlayComputeReason(const ResolvedPayload& payload,
                                  const ViewerGpuCapabilities& gpuCaps,
                                  const ComputeSessionState* state);
std::string inputCloudComputeReason(const ResolvedPayload& payload,
                                     const ViewerGpuCapabilities& gpuCaps,
                                     const ComputeSessionState* state);

}

