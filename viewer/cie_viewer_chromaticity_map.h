#pragma once

#include "cie_viewer_math.h"
#include "cie_viewer_payload.h"
#include "color/ColorManagement.h"

namespace cie_viewer {

WorkshopColor::Vec2f mapChromaticityBasis(const PlotRemapSpec& spec, WorkshopColor::Vec2f xy);

Vec3 mapKirkRgToViewer(const PlotRemapSpec& spec, WorkshopColor::Vec2f rg);
Vec3 mapChromaticityCoordsToViewer(const PlotRemapSpec& spec, WorkshopColor::Vec2f xy, float zUnused);
Vec3 mapChromaticityPlot(const PlotRemapSpec& spec, float r, float g, float b);
Vec3 mapPointToPlotMode(const PlotRemapSpec& spec, float r, float g, float b);

}

