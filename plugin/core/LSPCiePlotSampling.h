#pragma once

#include "LSPCiePlotTypes.h"

#include <cstdint>

namespace LSPCiePlot {

bool sameViewerProbeState(const ViewerProbeResult& a, const ViewerProbeResult& b);

int qualityResolutionForIndex(int q);
int qualityPointCountForIndex(int q, bool previewMode);
const char* qualityLabelForIndex(int q);
float clampf(float v, float lo, float hi);
int getSamplingModeValue(int index, int fallback = 0);
int getPointShapeValue(int index, int fallback = 0);
const char* pointShapeLabelForIndex(int index);
const char* samplingModeLabelForIndex(int index);
float derivedDensityScaleForPointSize(double pointSize);
double halton(uint32_t index, uint32_t base);

}
