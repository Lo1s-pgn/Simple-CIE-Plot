#pragma once

#include <string>
#include <vector>

#include <GLFW/glfw3.h>

#include "cie_viewer_gl_api.h"
#include "text/FontRenderer.h"

namespace cie_viewer {

struct HudTextRenderer {
  WorkshopText::FontAtlas atlas;
  GLuint texture = 0;
  bool available = false;
  float nominalPixelSize = 18.0f;
  float rasterPixelSize = 18.0f;
};

float hudEffectiveTextScale(const HudTextRenderer& r, float scale);
bool initializeHudTextRenderer(HudTextRenderer* renderer, GLFWwindow* window);
bool initializeHudSymbolRenderer(HudTextRenderer* renderer, GLFWwindow* window);
void releaseHudTextRenderer(HudTextRenderer* renderer);
const HudTextRenderer* preferredHudRenderer(const HudTextRenderer* primary,
                                            const HudTextRenderer* fallback = nullptr);

void drawWorldAtlasText(const HudTextRenderer& renderer,
                        const std::string& text,
                        float baselineX,
                        float baselineY,
                        float z,
                        float scale,
                        float alpha,
                        float r,
                        float g,
                        float b);
void drawWorldAtlasTextShadowed(const HudTextRenderer& renderer,
                                const std::string& text,
                                float baselineX,
                                float baselineY,
                                float z,
                                float scale,
                                float alpha,
                                float r,
                                float g,
                                float b,
                                float shadowOffset);
void drawWorldAtlasTextShadowedBlackOutline(const HudTextRenderer& renderer,
                                            const std::string& text,
                                            float baselineX,
                                            float baselineY,
                                            float z,
                                            float scale,
                                            float alpha,
                                            float r,
                                            float g,
                                            float b,
                                            float shadowOffset,
                                            float outlineWorld);
float worldAtlasScaleForHeight(const HudTextRenderer& renderer, float targetHeight);
void drawHudTextLineRaw(const HudTextRenderer& renderer,
                        const std::string& text,
                        float x,
                        float baselineY,
                        float scaleEffective,
                        float alpha,
                        float r,
                        float g,
                        float b);
void drawHudTextLine(const HudTextRenderer& renderer,
                     const std::string& text,
                     float x,
                     float baselineY,
                     float scale,
                     float alpha,
                     float r,
                     float g,
                     float b);
void drawHudBackdrop(float x0, float y0, float x1, float y1, float strength);

}

