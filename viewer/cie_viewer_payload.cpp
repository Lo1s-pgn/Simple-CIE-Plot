#include "cie_viewer_payload.h"

#include <algorithm>

namespace cie_viewer {

PlotRemapSpec makePlotRemapSpec(const ResolvedPayload& payload) {
  PlotRemapSpec spec{};
  spec.highlightOverflow = payload.highlightOverflow;
  spec.overflowHighlightR = payload.overflowHighlightR;
  spec.overflowHighlightG = payload.overflowHighlightG;
  spec.overflowHighlightB = payload.overflowHighlightB;
  spec.chromaticity.inputPrimaries =
      WorkshopColor::primariesIdFromChoiceIndex(payload.chromaticityInputPrimaries);
  spec.chromaticity.inputTransfer =
      WorkshopColor::transferFunctionIdFromChoiceIndex(payload.chromaticityInputTransfer);
  spec.chromaticity.overlayEnabled =
      WorkshopColor::overlayPrimariesChoiceEnabled(payload.chromaticityOverlayPrimaries);
  spec.chromaticity.overlayPrimaries =
      WorkshopColor::overlayPrimariesIdFromChoiceIndex(payload.chromaticityOverlayPrimaries);
  spec.chromaticityRgbToXyz = WorkshopColor::rgbToXyzMatrix(spec.chromaticity.inputPrimaries);
  spec.chromaticityWhite = WorkshopColor::whitePoint(spec.chromaticity.inputPrimaries);
  return spec;
}

PlotRemapSpec makePlotRemapSpecWithChromaticityDiagram(const ResolvedPayload& payload, int diagramChoice) {
  PlotRemapSpec spec = makePlotRemapSpec(payload);
  switch (std::clamp(diagramChoice, 0, 2)) {
    case 1:
      spec.chromaticity.diagramSpace = WorkshopColor::ChromaticityDiagramSpace::Cie1976Uvp;
      break;
    case 2:
      spec.chromaticity.diagramSpace = WorkshopColor::ChromaticityDiagramSpace::Kirk2019Rg;
      break;
    default:
      spec.chromaticity.diagramSpace = WorkshopColor::ChromaticityDiagramSpace::Cie1931Xy;
      break;
  }
  return spec;
}

std::string overlayComputeReason(const ResolvedPayload& payload,
                                 const ViewerGpuCapabilities& ,
                                 const ComputeSessionState* ) {
  if (!payload.identityOverlayEnabled) return "overlay-off";
  return "cpu-chromaticity";
}

std::string inputCloudComputeReason(const ResolvedPayload& payload,
                                    const ViewerGpuCapabilities& ,
                                    const ComputeSessionState* ) {
  if (payload.sourceMode != "input") return std::string("source-") + payload.sourceMode;
  return "cpu-chromaticity";
}

}

