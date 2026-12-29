#include "cie_viewer_hud_text.h"
#include "cie_viewer_glass.h"
#include "cie_viewer_log.h"
#include <algorithm>
#include <cmath>
#include <filesystem>

namespace cie_viewer {

float hudEffectiveTextScale(const HudTextRenderer& r, float scale) {
  if (!r.available || r.rasterPixelSize <= 1e-6f) return scale;
  return scale * (r.nominalPixelSize / r.rasterPixelSize);
}

std::vector<std::string> defaultHudFontCandidates() {
  std::vector<std::string> paths;
  const std::string exeDir = viewerExecutableDir();
  if (!exeDir.empty()) {
    const std::filesystem::path bundled = std::filesystem::path(exeDir) / "OpenSans-Regular.ttf";
    if (std::filesystem::exists(bundled)) {
      paths.push_back(bundled.string());
    }
  }
  std::error_code ec;
  const std::filesystem::path buildBundled =
      std::filesystem::current_path(ec) / "artifacts" / "viewer" / "OpenSans-Regular.ttf";
  if (!ec && std::filesystem::exists(buildBundled)) {
    paths.push_back(buildBundled.string());
  }
#if defined(_WIN32)
  paths.push_back("C:\\Windows\\Fonts\\segoeui.ttf");
  paths.push_back("C:\\Windows\\Fonts\\arial.ttf");
#elif defined(__APPLE__)
  paths.push_back("/System/Library/Fonts/Supplemental/Helvetica.ttc");
  paths.push_back("/System/Library/Fonts/Supplemental/Arial.ttf");
  paths.push_back("/System/Library/Fonts/Apple Symbols.ttf");
#else
  paths.push_back("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
#endif
  return paths;
}

std::string defaultHudSymbolFontPath() {
#if defined(_WIN32)
  return "C:\\Windows\\Fonts\\seguisym.ttf";
#elif defined(__APPLE__)
  return "/System/Library/Fonts/Apple Symbols.ttf";
#else
  return "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
#endif
}

bool initializeTextRenderer(HudTextRenderer* renderer,
                            const std::string& fontPath,
                            int nominalPixelSize,
                            float windowContentScale,
                            const char* label) {
  if (!renderer) return false;
  *renderer = HudTextRenderer{};
  if (fontPath.empty()) {
    logViewerEvent(std::string(label ? label : "Text renderer") + " disabled: font path is empty.");
    return false;
  }
  const float cs = std::max(1.0f, windowContentScale);
  const int rasterPx = std::clamp(
      static_cast<int>(std::lround(static_cast<float>(nominalPixelSize) * cs)), 8, 128);
  std::string error;


  if (!WorkshopText::loadFontAtlas(fontPath, rasterPx, &renderer->atlas, &error)) {
    logViewerEvent(std::string(label ? label : "Text renderer") + " disabled: " +
                   (error.empty() ? "font atlas build failed" : error));
    return false;
  }
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glGenTextures(1, &renderer->texture);
  if (renderer->texture == 0) {
    logViewerEvent(std::string(label ? label : "Text renderer") + " disabled: failed to allocate GL texture.");
    renderer->atlas = WorkshopText::FontAtlas{};
    return false;
  }
  glBindTexture(GL_TEXTURE_2D, renderer->texture);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexImage2D(GL_TEXTURE_2D,
               0,
               GL_ALPHA,
               renderer->atlas.width,
               renderer->atlas.height,
               0,
               GL_ALPHA,
               GL_UNSIGNED_BYTE,
               renderer->atlas.pixels.data());
  glBindTexture(GL_TEXTURE_2D, 0);
  renderer->nominalPixelSize = static_cast<float>(nominalPixelSize);
  renderer->rasterPixelSize = static_cast<float>(rasterPx);
  renderer->available = true;
  logViewerEvent(std::string(label ? label : "Text renderer") + " enabled with font: " + fontPath);
  return true;
}

bool initializeHudTextRenderer(HudTextRenderer* renderer, GLFWwindow* window) {
  if (!renderer) return false;
  float xs = 1.0f;
  float ys = 1.0f;
  if (window) {
    glfwGetWindowContentScale(window, &xs, &ys);
  }
  const float contentScale = std::max(1.0f, std::max(xs, ys));
  for (const std::string& fontPath : defaultHudFontCandidates()) {
    if (fontPath.empty()) continue;
    if (initializeTextRenderer(renderer, fontPath, 18, contentScale, "HUD text")) {
      return true;
    }
  }
  *renderer = HudTextRenderer{};
  logViewerEvent("HUD text disabled: no usable font candidate loaded.");
  return false;
}

bool initializeHudSymbolRenderer(HudTextRenderer* renderer, GLFWwindow* window) {
  float xs = 1.0f;
  float ys = 1.0f;
  if (window) {
    glfwGetWindowContentScale(window, &xs, &ys);
  }
  const float contentScale = std::max(1.0f, std::max(xs, ys));
  return initializeTextRenderer(renderer, defaultHudSymbolFontPath(), 22, contentScale, "HUD symbol text");
}

void releaseHudTextRenderer(HudTextRenderer* renderer) {
  if (!renderer) return;
  if (renderer->texture != 0) {
    glDeleteTextures(1, &renderer->texture);
  }
  *renderer = HudTextRenderer{};
}

const HudTextRenderer* preferredHudRenderer(const HudTextRenderer* primary,
                                            const HudTextRenderer* fallback) {
  if (primary && primary->available) return primary;
  if (fallback && fallback->available) return fallback;
  return nullptr;
}
void drawWorldAtlasText(const HudTextRenderer& renderer,
                        const std::string& text,
                        float baselineX,
                        float baselineY,
                        float z,
                        float scale,
                        float alpha,
                        float r,
                        float g,
                        float b) {
  if (!renderer.available || text.empty()) return;
  std::vector<WorkshopText::TextQuadVertex> quads;
  WorkshopText::appendTextQuads(renderer.atlas, text, baselineX, baselineY, scale, &quads);
  if (quads.empty()) return;
  glEnable(GL_TEXTURE_2D);
  glBindTexture(GL_TEXTURE_2D, renderer.texture);
  glBegin(GL_TRIANGLES);
  glColor4f(r, g, b, alpha);
  for (const auto& v : quads) {
    glTexCoord2f(v.u, v.v);
    glVertex3f(v.x, v.y, z);
  }
  glEnd();
  glBindTexture(GL_TEXTURE_2D, 0);
  glDisable(GL_TEXTURE_2D);
}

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
                                float shadowOffset) {
  if (!renderer.available || text.empty()) return;
  const float offset = std::max(0.0008f, shadowOffset);
  drawWorldAtlasText(renderer, text, baselineX + offset, baselineY - offset, z - 0.0002f,
                     scale, alpha * 0.56f, 0.02f, 0.02f, 0.025f);
  drawWorldAtlasText(renderer, text, baselineX - offset * 0.45f, baselineY - offset * 0.45f, z - 0.0001f,
                     scale, alpha * 0.26f, 0.02f, 0.02f, 0.025f);
  drawWorldAtlasText(renderer, text, baselineX, baselineY, z, scale, alpha, r, g, b);
}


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
                                            float outlineWorld) {
  if (!renderer.available || text.empty()) return;
  const float o = std::max(0.0012f, outlineWorld);
  for (int ring = 1; ring <= 2; ++ring) {
    const float ro = o * static_cast<float>(ring);
    for (int di = -1; di <= 1; ++di) {
      for (int dj = -1; dj <= 1; ++dj) {
        if (di == 0 && dj == 0) continue;
        drawWorldAtlasText(renderer, text, baselineX + static_cast<float>(di) * ro,
                           baselineY + static_cast<float>(dj) * ro, z - 0.00018f * static_cast<float>(ring),
                           scale, 0.96f, 0.0f, 0.0f, 0.0f);
      }
    }
  }
  drawWorldAtlasTextShadowed(renderer, text, baselineX, baselineY, z, scale, alpha, r, g, b, shadowOffset);
}

float worldAtlasScaleForHeight(const HudTextRenderer& renderer, float targetHeight) {
  if (!renderer.available) return 0.0f;
  const float metricHeight = static_cast<float>(std::max(1, renderer.atlas.ascent + renderer.atlas.descent));
  return targetHeight / metricHeight;
}
void drawHudTextLineRaw(const HudTextRenderer& renderer,
                        const std::string& text,
                        float x,
                        float baselineY,
                        float scaleEffective,
                        float alpha,
                        float r,
                        float g,
                        float b) {
  if (!renderer.available || text.empty()) return;
  x = std::round(x);
  baselineY = std::round(baselineY);
  std::vector<WorkshopText::TextQuadVertex> quads;
  WorkshopText::appendTextQuads(renderer.atlas, text, x, baselineY, scaleEffective, &quads);
  glEnable(GL_TEXTURE_2D);
  glBindTexture(GL_TEXTURE_2D, renderer.texture);
  glBegin(GL_TRIANGLES);
  glColor4f(r, g, b, alpha);
  for (const auto& v : quads) {
    glTexCoord2f(v.u, v.v);
    glVertex2f(v.x, v.y);
  }
  glEnd();
  glBindTexture(GL_TEXTURE_2D, 0);
  glDisable(GL_TEXTURE_2D);
}

void drawHudTextLine(const HudTextRenderer& renderer,
                     const std::string& text,
                     float x,
                     float baselineY,
                     float scale,
                     float alpha,
                     float r,
                     float g,
                     float b) {
  drawHudTextLineRaw(renderer, text, x, baselineY, hudEffectiveTextScale(renderer, scale), alpha, r, g, b);
}



void drawHudBackdrop(float x0, float y0, float x1, float y1, float strength) {
  if (strength <= 0.0f || x1 <= x0 || y1 <= y0) return;
  const float aTop = kCieGlassWindowBgA * strength * 0.85f;
  const float aBot = kCieGlassWindowBgA * strength * 0.28f;
  glDisable(GL_TEXTURE_2D);
  glBegin(GL_QUADS);
  glColor4f(kCieGlassWindowBgR, kCieGlassWindowBgG, kCieGlassWindowBgB, aTop);
  glVertex2f(x0, y0);
  glVertex2f(x1, y0);
  glColor4f(kCieGlassWindowBgR, kCieGlassWindowBgG, kCieGlassWindowBgB, aBot);
  glVertex2f(x1, y1);
  glVertex2f(x0, y1);
  glEnd();
}

}

