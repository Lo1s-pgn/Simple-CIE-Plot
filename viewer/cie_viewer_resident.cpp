#include "cie_viewer_resident.h"

#include "cie_viewer_chromaticity_map.h"

#include <algorithm>
#include <cmath>

namespace cie_viewer {

int makeResidentRemapKey(const ResolvedPayload& payload, int diagramChoice, bool highlightNegatives, float dotBrightness) {
  int key = diagramChoice;
  key = key * 31 + payload.chromaticityInputPrimaries;
  key = key * 31 + payload.chromaticityInputTransfer;
  key = key * 31 + (highlightNegatives ? 1 : 0);
  key = key * 31 + static_cast<int>(dotBrightness * 100.0f);
  key = key * 31 + (payload.highlightOverflow ? 1 : 0);
  return key;
}

bool sourceMatchesResolved(const ResolvedPayload& resolved, const SourcePayload& source) {
  if (source.senderId != resolved.senderId) return false;
  if (!source.settingsKey.empty() && !resolved.cloudSettingsKey.empty() && source.settingsKey != resolved.cloudSettingsKey) {
    return false;
  }
  if (!source.quality.empty() && !resolved.quality.empty() && source.quality != resolved.quality) return false;
  return true;
}

#if defined(__APPLE__)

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

CIE_plotMetal::ResidentRemapParams buildResidentRemapParams(const ResolvedPayload& payload,
                                                            int diagramChoice,
                                                            bool highlightNegatives,
                                                            float dotBrightness,
                                                            float pointAlpha) {
  const PlotRemapSpec remap = makePlotRemapSpecWithChromaticityDiagram(payload, diagramChoice);
  CIE_plotMetal::ResidentRemapParams out{};
  out.diagramSpace = std::clamp(diagramChoice, 0, 2);
  out.transferFunction = static_cast<int>(remap.chromaticity.inputTransfer);
  out.highlightOverflow = highlightNegatives && remap.highlightOverflow;
  out.useSceneDaniele = chromaticityUsesSceneDanieleTonemap(remap.chromaticity.inputTransfer);
  out.dotBrightness = std::clamp(dotBrightness, 1.0f, 4.0f);
  out.pointAlpha = pointAlpha;
  out.overflowRgba[0] = remap.overflowHighlightR;
  out.overflowRgba[1] = remap.overflowHighlightG;
  out.overflowRgba[2] = remap.overflowHighlightB;
  out.overflowRgba[3] = pointAlpha;
  for (int row = 0; row < 3; ++row) {
    for (int col = 0; col < 3; ++col) {
      out.rgbToXyz[row * 3 + col] = remap.chromaticityRgbToXyz.m[row][col];
    }
  }
  const WorkshopColor::Mat3f xyzToSrgb = WorkshopColor::xyzToRgbMatrix(WorkshopColor::ColorPrimariesId::Rec709);
  for (int row = 0; row < 3; ++row) {
    for (int col = 0; col < 3; ++col) {
      out.xyzToLinearSrgb[row * 3 + col] = xyzToSrgb.m[row][col];
    }
  }
  const WorkshopColor::Vec2f whiteMapped = mapChromaticityBasis(remap, remap.chromaticityWhite);
  out.whiteXy[0] = whiteMapped.x;
  out.whiteXy[1] = whiteMapped.y;
  if (remap.chromaticity.diagramSpace == WorkshopColor::ChromaticityDiagramSpace::Cie1976Uvp) {
    const WorkshopColor::Vec2f uv = WorkshopColor::xyToUvp(whiteMapped);
    out.diagramOrigin[0] = uv.x;
    out.diagramOrigin[1] = uv.y;
  } else if (remap.chromaticity.diagramSpace == WorkshopColor::ChromaticityDiagramSpace::Kirk2019Rg) {
    out.diagramOrigin[0] = 0.5f;
    out.diagramOrigin[1] = 0.5f;
  } else {
    out.diagramOrigin[0] = 1.0f / 3.0f;
    out.diagramOrigin[1] = 1.0f / 3.0f;
  }
  return out;
}

void buildResidentDrawParams(const float* modelView16,
                               const float* projection16,
                               float pointSize,
                               int viewportW,
                               int viewportH,
                               CIE_plotMetal::ResidentDrawParams* out) {
  if (!out || !modelView16 || !projection16) return;
  float mvp[16]{};
  for (int col = 0; col < 4; ++col) {
    for (int row = 0; row < 4; ++row) {
      float sum = 0.0f;
      for (int k = 0; k < 4; ++k) {
        sum += projection16[k * 4 + row] * modelView16[col * 4 + k];
      }
      mvp[col * 4 + row] = sum;
    }
  }
  std::copy(std::begin(mvp), std::end(mvp), std::begin(out->mvp));
  out->pointSize = pointSize;
  out->viewportW = viewportW;
  out->viewportH = viewportH;
}

#endif

}

