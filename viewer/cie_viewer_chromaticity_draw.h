#pragma once

#include "cie_viewer_gl_api.h"
#include "cie_viewer_hud_text.h"
#include "cie_viewer_math.h"
#include "cie_viewer_payload.h"
#include "color/ColorManagement.h"

namespace cie_viewer {

struct ChromaticityGuideVisibility {
  bool showInputTriangle = true;
  bool showReferenceTriangle = false;
  bool planckianLocus = true;
  bool showDiagramGrid = true;
  bool showWavelengthLabels = false;
};

enum class ChromaticityRulerLayer { Backdrop, Foreground };

Vec3 wavelengthGuideColor(float wavelengthNm);
float worldUnitsPerScreenPixel(const CameraState& cam, int viewportHeight, float fovyDegrees);

void drawChromaticityTriangle(const PlotRemapSpec& spec,
                              WorkshopColor::ColorPrimariesId primariesId,
                              float r,
                              float g,
                              float b,
                              float alpha);
void drawChromaticityBlackBodyGuide(const PlotRemapSpec& spec,
                                    const CameraState& cam,
                                    int viewportHeight,
                                    float fovyDegrees,
                                    const HudTextRenderer* hudText);
void drawChromaticityWhitePoint(const PlotRemapSpec& spec,
                                const CameraState& cam,
                                int viewportHeight,
                                float fovyDegrees);
void drawChromaticityWavelengthLabels(const PlotRemapSpec& spec,
                                      const CameraState& cam,
                                      int viewportHeight,
                                      float fovyDegrees,
                                      const HudTextRenderer& hudText);
void drawChromaticityScreenAxisRulers(const PlotRemapSpec& spec,
                                      const GLdouble modelMatrix[16],
                                      const GLdouble projMatrix[16],
                                      const GLint viewport[4],
                                      int sidebarFbPixels,
                                      const HudTextRenderer& hud,
                                      ChromaticityRulerLayer layer);
void drawChromaticityDiagramGridAndAxes(const PlotRemapSpec& spec, bool showGrid);
void drawChromaticityGuide(const PlotRemapSpec& spec,
                           const ChromaticityGuideVisibility& vis,
                           const CameraState& cam,
                           int viewportHeight,
                           float fovyDegrees,
                           const HudTextRenderer* hudText = nullptr);
void drawChromaticityGuideOverPointCloud(const PlotRemapSpec& spec,
                                         const ChromaticityGuideVisibility& vis,
                                         const CameraState& cam,
                                         int viewportHeight,
                                         float fovyDegrees,
                                         const HudTextRenderer* hudText);
void drawGuideForPlotMode(const ResolvedPayload& payload,
                          const CameraState& cam,
                          int viewportHeight,
                          float fovyDegrees,
                          const HudTextRenderer* hudText = nullptr,
                          const ChromaticityGuideVisibility* chromaticityVisibility = nullptr,
                          int viewerChromaticityDiagram = 0);
void drawOrientationLockIndicator(int width, int height, int axisLock, float pulse, float yOffset = 34.0f);
void drawRollDirectionIndicator(int width,
                                int height,
                                int direction,
                                float pulse,
                                float yOffset = 30.0f,
                                const HudTextRenderer* symbolText = nullptr,
                                const HudTextRenderer* hudText = nullptr);
void drawModifierSymbolIndicator(int width, int height, char symbol, float xOffset, float yOffset, float alpha);
void drawSlowModifierIndicator(int width,
                               int height,
                               float xOffset,
                               float yOffset,
                               float alpha,
                               const HudTextRenderer* textRenderer = nullptr);

}

