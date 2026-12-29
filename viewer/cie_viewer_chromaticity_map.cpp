#include "cie_viewer_chromaticity_map.h"

#include <cmath>

namespace cie_viewer {

WorkshopColor::Vec2f mapChromaticityBasis(const PlotRemapSpec& spec, WorkshopColor::Vec2f xy) {
  return WorkshopColor::isFinite(xy) ? xy : spec.chromaticityWhite;
}

Vec3 mapKirkRgToViewer(const PlotRemapSpec& , WorkshopColor::Vec2f rg) {
  if (!WorkshopColor::isFinite(rg)) return Vec3{};
  const Vec3 out{(rg.x - 0.5f) * 3.0f, (rg.y - 0.5f) * 3.0f, 0.0f};
  return std::isfinite(out.x) && std::isfinite(out.y) ? out : Vec3{};
}

Vec3 mapChromaticityCoordsToViewer(const PlotRemapSpec& spec, WorkshopColor::Vec2f xy, float ) {
  xy = mapChromaticityBasis(spec, xy);
  const WorkshopColor::Vec2f whiteMapped = mapChromaticityBasis(spec, spec.chromaticityWhite);
  if (spec.chromaticity.diagramSpace == WorkshopColor::ChromaticityDiagramSpace::Cie1976Uvp) {
    WorkshopColor::Vec2f uv = WorkshopColor::xyToUvp(xy);
    if (!WorkshopColor::isFinite(uv)) uv = WorkshopColor::xyToUvp(whiteMapped);
    const WorkshopColor::Vec2f uv0 = WorkshopColor::xyToUvp(whiteMapped);
    if (!WorkshopColor::isFinite(uv) || !WorkshopColor::isFinite(uv0)) return Vec3{};
    const Vec3 out{(uv.x - uv0.x) * 3.0f, (uv.y - uv0.y) * 3.0f, 0.0f};
    return std::isfinite(out.x) && std::isfinite(out.y) ? out : Vec3{};
  }
  if (spec.chromaticity.diagramSpace == WorkshopColor::ChromaticityDiagramSpace::Kirk2019Rg) {
    const WorkshopColor::Vec3f xyz = WorkshopColor::xyToXyz(xy, 1.0f);
    WorkshopColor::Vec2f rg = WorkshopColor::xyzToKirkRg(xyz);
    if (!WorkshopColor::isFinite(rg)) return Vec3{};
    return mapKirkRgToViewer(spec, rg);
  }
  const Vec3 out{(xy.x - (1.0f / 3.0f)) * 3.0f, (xy.y - (1.0f / 3.0f)) * 3.0f, 0.0f};
  return std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.z) ? out : Vec3{};
}

Vec3 mapChromaticityPlot(const PlotRemapSpec& spec, float r, float g, float b) {
  WorkshopColor::Vec3f linear =
      WorkshopColor::decodeToLinear({r, g, b}, spec.chromaticity.inputTransfer);
  const WorkshopColor::Vec3f xyz = WorkshopColor::mul(spec.chromaticityRgbToXyz, linear);
  if (!WorkshopColor::isFinite(xyz)) {
    return mapChromaticityCoordsToViewer(spec, spec.chromaticityWhite, 0.0f);
  }
  const float xyzSum = xyz.x + xyz.y + xyz.z;
  if (std::fabs(xyzSum) <= 1e-8f) {
    return mapChromaticityCoordsToViewer(spec, spec.chromaticityWhite, 0.0f);
  }
  const WorkshopColor::XyY xyY = WorkshopColor::xyzToXyY(xyz, spec.chromaticityWhite);
  return mapChromaticityCoordsToViewer(spec, {xyY.x, xyY.y}, 0.0f);
}

Vec3 mapPointToPlotMode(const PlotRemapSpec& spec, float r, float g, float b) {
  return mapChromaticityPlot(spec, r, g, b);
}

}

