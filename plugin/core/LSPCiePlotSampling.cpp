#include "LSPCiePlotSampling.h"

#include "LSPCiePlotTypes.h"

#include <cmath>

namespace LSPCiePlot {
bool sameViewerProbeState(const ViewerProbeResult& a, const ViewerProbeResult& b) {
  return a.ok == b.ok && a.visible == b.visible && a.iconified == b.iconified && a.focused == b.focused;
}

int qualityResolutionForIndex(int q) {
  switch (q) {
    case 0: return 25;
    case 1: return 41;
    default: return 57;
  }
}

int qualityPointCountForIndex(int q, bool ) {
  int base = 30000;
  switch (q) {
    case 0: base = 30000; break;
    case 1: base = 60000; break;
    default: base = 110000; break;
  }
  return base;
}

const char* qualityLabelForIndex(int q) {
  switch (q) {
    case 0: return "Low";
    case 1: return "Medium";
    default: return "High";
  }
}

float clampf(float v, float lo, float hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

int getSamplingModeValue(int index, int fallback) {
  return index < 0 || index > 2 ? fallback : index;
}

int getPointShapeValue(int index, int fallback) {
  return index < 0 || index > 1 ? fallback : index;
}

const char* pointShapeLabelForIndex(int index) {
  switch (getPointShapeValue(index)) {
    case 1: return "Square";
    default: return "Circle";
  }
}

const char* samplingModeLabelForIndex(int index) {
  switch (getSamplingModeValue(index)) {
    case 1: return "Stratified";
    case 2: return "Random";
    default: return "Balanced";
  }
}

float derivedDensityScaleForPointSize(double pointSize) {
  const float size = clampf(static_cast<float>(pointSize), 0.35f, 3.0f);
  if (size <= 1.0f) {
    return clampf(std::pow(0.6f / size, 0.6f), 0.85f, 1.3f);
  }
  const float t = clampf((size - 1.0f) / 2.0f, 0.0f, 1.0f);
  return clampf(0.85f + 0.20f * std::pow(t, 0.75f), 0.85f, 1.05f);
}

double halton(uint32_t index, uint32_t base) {
  double f = 1.0;
  double r = 0.0;
  while (index > 0) {
    f /= static_cast<double>(base);
    r += f * static_cast<double>(index % base);
    index /= base;
  }
  return r;
}

}
