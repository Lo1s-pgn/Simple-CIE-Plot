#include "cie_viewer_chromaticity_draw.h"
#include "cie_viewer_hud_text.h"
#include "cie_viewer_chromaticity_map.h"
#include "cie_viewer_payload.h"
#include "text/FontRenderer.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace cie_viewer {

void drawChromaticityTriangle(const PlotRemapSpec& spec,
                              WorkshopColor::ColorPrimariesId primariesId,
                              float r,
                              float g,
                              float b,
                              float alpha) {
  const WorkshopColor::PrimariesDefinition& primaries = WorkshopColor::primariesDefinition(primariesId);
  glColor4f(r, g, b, alpha);
  glBegin(GL_LINE_LOOP);
  const Vec3 red = mapChromaticityCoordsToViewer(spec, primaries.red, 0.0f);
  const Vec3 green = mapChromaticityCoordsToViewer(spec, primaries.green, 0.0f);
  const Vec3 blue = mapChromaticityCoordsToViewer(spec, primaries.blue, 0.0f);
  glVertex3f(red.x, red.y, red.z);
  glVertex3f(green.x, green.y, green.z);
  glVertex3f(blue.x, blue.y, blue.z);
  glEnd();
}


Vec3 wavelengthGuideColor(float wavelengthNm) {
  const float w = clampf(wavelengthNm, 380.0f, 700.0f);
  float r = 0.0f;
  float g = 0.0f;
  float b = 0.0f;
  if (w < 440.0f) {
    r = -(w - 440.0f) / 60.0f;
    b = 1.0f;
  } else if (w < 490.0f) {
    g = (w - 440.0f) / 50.0f;
    b = 1.0f;
  } else if (w < 510.0f) {
    g = 1.0f;
    b = -(w - 510.0f) / 20.0f;
  } else if (w < 580.0f) {
    r = (w - 510.0f) / 70.0f;
    g = 1.0f;
  } else if (w < 645.0f) {
    r = 1.0f;
    g = -(w - 645.0f) / 65.0f;
  } else {
    r = 1.0f;
  }
  float attenuation = 1.0f;
  if (w < 420.0f) {
    attenuation = 0.35f + 0.65f * (w - 380.0f) / 40.0f;
  } else if (w > 645.0f) {
    attenuation = 0.35f + 0.65f * (700.0f - w) / 55.0f;
  }
  auto adjust = [attenuation](float c) {
    return c <= 0.0f ? 0.0f : std::pow(c * attenuation, 0.80f);
  };
  return {adjust(r), adjust(g), adjust(b)};
}


float worldUnitsPerScreenPixel(const CameraState& cam, int viewportHeight, float fovyDegrees) {
  if (viewportHeight <= 0) return 0.0f;
  const float tanHalfFovy = tanHalfFovDegrees(fovyDegrees);
  if (cam.orthographic) {
    const float orthoHalfHeight = std::max(kMinOrthoHalfHeight, cam.distance * tanHalfFovy);
    return (orthoHalfHeight * 2.0f) / static_cast<float>(viewportHeight);
  }
  const float viewDepth = std::max(0.05f, cam.distance);
  return (2.0f * viewDepth * tanHalfFovy) / static_cast<float>(viewportHeight);
}

void drawChromaticityBlackBodyGuide(const PlotRemapSpec& spec,
                                    const CameraState& cam,
                                    int viewportHeight,
                                    float fovyDegrees,
                                    const HudTextRenderer* hudText) {
  (void)cam;
  (void)viewportHeight;
  (void)fovyDegrees;
  (void)hudText;
  constexpr float kBlackBodyMinKelvin = 1800.0f;
  constexpr float kBlackBodyMaxKelvin = 20000.0f;


  const auto curve =
      WorkshopColor::blackBodyChromaticityCurve(kBlackBodyMinKelvin, kBlackBodyMaxKelvin, 960);
  if (curve.size() < 2) return;

  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glEnable(GL_LINE_SMOOTH);
  glHint(GL_LINE_SMOOTH_HINT, GL_NICEST);
  glLineWidth(3.0f);
  glColor4f(1.0f, 1.0f, 1.0f, 0.92f);
  glBegin(GL_LINE_STRIP);
  for (std::size_t i = 0; i < curve.size(); ++i) {
    const Vec3 pos = mapChromaticityCoordsToViewer(spec, curve[i], 0.0f);
    glVertex3f(pos.x, pos.y, pos.z);
  }
  glEnd();
  glDisable(GL_LINE_SMOOTH);
}


constexpr float kCie1931CmfsBaseNm = 380.0f;
constexpr float kCie1931CmfsStepNm = 5.0f;
constexpr int kSpectralLocusSmoothSubdivisions = 12;

WorkshopColor::Vec2f catmullRomChromaticityXy(const WorkshopColor::Vec2f& p0,
                                              const WorkshopColor::Vec2f& p1,
                                              const WorkshopColor::Vec2f& p2,
                                              const WorkshopColor::Vec2f& p3,
                                              float t) {
  const float t2 = t * t;
  const float t3 = t2 * t;
  const float x = 0.5f * (2.0f * p1.x + (-p0.x + p2.x) * t +
                          (2.0f * p0.x - 5.0f * p1.x + 4.0f * p2.x - p3.x) * t2 +
                          (-p0.x + 3.0f * p1.x - 3.0f * p2.x + p3.x) * t3);
  const float y = 0.5f * (2.0f * p1.y + (-p0.y + p2.y) * t +
                          (2.0f * p0.y - 5.0f * p1.y + 4.0f * p2.y - p3.y) * t2 +
                          (-p0.y + 3.0f * p1.y - 3.0f * p2.y + p3.y) * t3);
  return {x, y};
}

template <typename Fn>
void forEachChromaticitySpectralSample(const std::vector<WorkshopColor::Vec2f>& xyLocus,
                                       size_t nXy,
                                       Fn&& fn) {
  if (nXy < 2u) {
    for (size_t i = 0; i < nXy; ++i) {
      const float wlNm = kCie1931CmfsBaseNm + static_cast<float>(i) * kCie1931CmfsStepNm;
      fn(xyLocus[i], wlNm);
    }
    return;
  }
  for (size_t seg = 0; seg + 1u < nXy; ++seg) {
    const WorkshopColor::Vec2f& p1ref = xyLocus[seg];
    const WorkshopColor::Vec2f& p2ref = xyLocus[seg + 1u];
    const WorkshopColor::Vec2f p0 =
        seg > 0u
            ? xyLocus[seg - 1u]
            : WorkshopColor::Vec2f{2.0f * xyLocus[0].x - xyLocus[1].x, 2.0f * xyLocus[0].y - xyLocus[1].y};
    const WorkshopColor::Vec2f p3 =
        seg + 2u < nXy
            ? xyLocus[seg + 2u]
            : WorkshopColor::Vec2f{2.0f * xyLocus[nXy - 1u].x - xyLocus[nXy - 2u].x,
                                   2.0f * xyLocus[nXy - 1u].y - xyLocus[nXy - 2u].y};
    const int maxJ =
        (seg + 2u < nXy) ? kSpectralLocusSmoothSubdivisions : (kSpectralLocusSmoothSubdivisions + 1);
    for (int j = 0; j < maxJ; ++j) {
      const float t = static_cast<float>(j) / static_cast<float>(kSpectralLocusSmoothSubdivisions);
      const WorkshopColor::Vec2f xy = catmullRomChromaticityXy(p0, p1ref, p2ref, p3, t);
      const float wlNm = kCie1931CmfsBaseNm + kCie1931CmfsStepNm * (static_cast<float>(seg) + t);
      fn(xy, wlNm);
    }
  }
}

template <typename Fn>
void forEachKirkSpectralRgSample(const std::vector<std::pair<WorkshopColor::Vec2f, float>>& rgSpectral,
                                 Fn&& fn) {
  const size_t n = rgSpectral.size();
  if (n < 2u) {
    for (size_t i = 0; i < n; ++i) {
      fn(rgSpectral[i].first, rgSpectral[i].second);
    }
    return;
  }
  for (size_t seg = 0; seg + 1u < n; ++seg) {
    const WorkshopColor::Vec2f& p1ref = rgSpectral[seg].first;
    const WorkshopColor::Vec2f& p2ref = rgSpectral[seg + 1u].first;
    const float wl1 = rgSpectral[seg].second;
    const float wl2 = rgSpectral[seg + 1u].second;
    const WorkshopColor::Vec2f p0 =
        seg > 0u
            ? rgSpectral[seg - 1u].first
            : WorkshopColor::Vec2f{2.0f * p1ref.x - p2ref.x, 2.0f * p1ref.y - p2ref.y};
    const WorkshopColor::Vec2f p3 =
        seg + 2u < n
            ? rgSpectral[seg + 2u].first
            : WorkshopColor::Vec2f{2.0f * p2ref.x - p1ref.x, 2.0f * p2ref.y - p1ref.y};
    const int maxJ =
        (seg + 2u < n) ? kSpectralLocusSmoothSubdivisions : (kSpectralLocusSmoothSubdivisions + 1);
    for (int j = 0; j < maxJ; ++j) {
      const float t = static_cast<float>(j) / static_cast<float>(kSpectralLocusSmoothSubdivisions);
      const WorkshopColor::Vec2f rg = catmullRomChromaticityXy(p0, p1ref, p2ref, p3, t);
      const float wlNm = wl1 + (wl2 - wl1) * t;
      fn(rg, wlNm);
    }
  }
}

constexpr int kSpectralWavelengthLabelCount = 12;
constexpr float kSpectralLabelRoundNm = 5.0f;

template <typename ViewerPosFn>
std::array<int, kSpectralWavelengthLabelCount> computeArcLengthEvenWavelengthLabelsNm(
    float wlMin,
    float wlMax,
    float wlStep,
    ViewerPosFn&& viewerPosAtWl,
    const std::array<int, kSpectralWavelengthLabelCount>& fallback) {
  std::vector<float> wlSamples;
  std::vector<WorkshopColor::Vec2f> viewerSamples;
  for (float wl = wlMin; wl <= wlMax + 0.01f; wl += wlStep) {
    WorkshopColor::Vec2f viewerPos{};
    if (!viewerPosAtWl(wl, &viewerPos)) continue;
    wlSamples.push_back(wl);
    viewerSamples.push_back(viewerPos);
  }
  if (viewerSamples.size() < 2u) return fallback;

  std::vector<float> cumLen(viewerSamples.size(), 0.0f);
  for (size_t i = 1; i < viewerSamples.size(); ++i) {
    cumLen[i] = cumLen[i - 1u] +
                std::hypot(viewerSamples[i].x - viewerSamples[i - 1u].x,
                           viewerSamples[i].y - viewerSamples[i - 1u].y);
  }
  const float totalLen = cumLen.back();
  if (totalLen <= 0.0f) return fallback;

  std::array<int, kSpectralWavelengthLabelCount> labels{};
  for (int i = 0; i < kSpectralWavelengthLabelCount; ++i) {
    const float target =
        totalLen * static_cast<float>(i) / static_cast<float>(kSpectralWavelengthLabelCount - 1);
    const auto it = std::lower_bound(cumLen.begin(), cumLen.end(), target);
    const size_t idx = static_cast<size_t>(std::clamp<std::ptrdiff_t>(
        std::distance(cumLen.begin(), it), 0, static_cast<std::ptrdiff_t>(wlSamples.size() - 1u)));
    int rounded = static_cast<int>(std::round(wlSamples[idx] / kSpectralLabelRoundNm)) *
                  static_cast<int>(kSpectralLabelRoundNm);
    rounded = std::clamp(rounded, static_cast<int>(wlMin), static_cast<int>(wlMax));
    labels[static_cast<size_t>(i)] = rounded;
  }
  for (int i = 1; i < kSpectralWavelengthLabelCount; ++i) {
    if (labels[static_cast<size_t>(i)] <= labels[static_cast<size_t>(i - 1)]) {
      labels[static_cast<size_t>(i)] =
          std::min(static_cast<int>(wlMax), labels[static_cast<size_t>(i - 1)] + static_cast<int>(kSpectralLabelRoundNm));
    }
  }
  return labels;
}

const std::array<int, kSpectralWavelengthLabelCount>& spectralLabelWavelengthsNm(
    WorkshopColor::ChromaticityDiagramSpace diagramSpace) {
  static const std::array<int, kSpectralWavelengthLabelCount> kCie1931Xy = computeArcLengthEvenWavelengthLabelsNm(
      380.0f, 780.0f, 1.0f,
      [](float wlNm, WorkshopColor::Vec2f* out) -> bool {
        const WorkshopColor::Vec3f xyz = WorkshopColor::cie1931CmfXyzInterpolated(wlNm);
        if (!WorkshopColor::isFinite(xyz)) return false;
        const WorkshopColor::Vec2f xy = WorkshopColor::xyzToXy(xyz, {0.3127f, 0.3290f});
        if (!WorkshopColor::isFinite(xy)) return false;
        out->x = (xy.x - (1.0f / 3.0f)) * 3.0f;
        out->y = (xy.y - (1.0f / 3.0f)) * 3.0f;
        return WorkshopColor::isFinite(*out);
      },
      {380, 420, 460, 500, 520, 540, 560, 580, 600, 620, 650, 700});

  static const std::array<int, kSpectralWavelengthLabelCount> kCie1976Uvp = computeArcLengthEvenWavelengthLabelsNm(
      380.0f, 780.0f, 1.0f,
      [](float wlNm, WorkshopColor::Vec2f* out) -> bool {
        const WorkshopColor::Vec3f xyz = WorkshopColor::cie1931CmfXyzInterpolated(wlNm);
        if (!WorkshopColor::isFinite(xyz)) return false;
        const WorkshopColor::Vec2f xy = WorkshopColor::xyzToXy(xyz, {0.3127f, 0.3290f});
        if (!WorkshopColor::isFinite(xy)) return false;
        const WorkshopColor::Vec2f uv = WorkshopColor::xyToUvp(xy);
        const WorkshopColor::Vec2f uv0 = WorkshopColor::xyToUvp({0.3127f, 0.3290f});
        if (!WorkshopColor::isFinite(uv) || !WorkshopColor::isFinite(uv0)) return false;
        out->x = (uv.x - uv0.x) * 3.0f;
        out->y = (uv.y - uv0.y) * 3.0f;
        return WorkshopColor::isFinite(*out);
      },
      {380, 420, 460, 500, 520, 540, 560, 580, 600, 620, 650, 700});

  static const std::array<int, kSpectralWavelengthLabelCount> kKirk2019Rg = computeArcLengthEvenWavelengthLabelsNm(
      400.0f, 700.0f, 1.0f,
      [](float wlNm, WorkshopColor::Vec2f* out) -> bool {
        const WorkshopColor::Vec2f rg =
            WorkshopColor::lmsToKirkRg(WorkshopColor::cie2006LmsCmfsInterpolated(wlNm));
        if (!WorkshopColor::isFinite(rg)) return false;
        out->x = (rg.x - 0.5f) * 3.0f;
        out->y = (rg.y - 0.5f) * 3.0f;
        return WorkshopColor::isFinite(*out);
      },
      {400, 430, 460, 490, 510, 535, 560, 585, 610, 630, 655, 700});

  switch (diagramSpace) {
    case WorkshopColor::ChromaticityDiagramSpace::Kirk2019Rg:
      return kKirk2019Rg;
    case WorkshopColor::ChromaticityDiagramSpace::Cie1976Uvp:
      return kCie1976Uvp;
    default:
      return kCie1931Xy;
  }
}

void drawChromaticityWhitePoint(const PlotRemapSpec& spec,
                                const CameraState& cam,
                                int viewportHeight,
                                float fovyDegrees) {
  const WorkshopColor::Vec2f& whiteXy = spec.chromaticityWhite;
  constexpr float kKMin = 1800.0f;
  constexpr float kKMax = 20000.0f;
  const float kelvinNear = WorkshopColor::nearestBlackBodyTemperature(whiteXy, kKMin, kKMax);
  if (kelvinNear <= 0.0f) return;

  const float dK = std::clamp(kelvinNear * 0.003f, 15.0f, 120.0f);
  WorkshopColor::Vec2f xyLo{};
  WorkshopColor::Vec2f xyHi{};
  if (!WorkshopColor::blackBodyChromaticity(std::max(kelvinNear - dK, kKMin), &xyLo) ||
      !WorkshopColor::blackBodyChromaticity(std::min(kelvinNear + dK, kKMax), &xyHi)) {
    return;
  }
  const Vec3 vLo = mapChromaticityCoordsToViewer(spec, xyLo, 0.0f);
  const Vec3 vHi = mapChromaticityCoordsToViewer(spec, xyHi, 0.0f);
  float tx = vHi.x - vLo.x;
  float ty = vHi.y - vLo.y;
  const float tLen = std::hypot(tx, ty);
  if (tLen < 1e-8f) return;
  tx /= tLen;
  ty /= tLen;

  float dx = -ty;
  float dy = tx;
  const float pLen = std::hypot(dx, dy);
  if (pLen < 1e-9f) return;
  dx /= pLen;
  dy /= pLen;

  const Vec3 center = mapChromaticityCoordsToViewer(spec, whiteXy, 0.0f);
  const float wpp = worldUnitsPerScreenPixel(cam, viewportHeight, fovyDegrees);
  const float halfLen = wpp * 14.0f;

  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glEnable(GL_LINE_SMOOTH);
  glHint(GL_LINE_SMOOTH_HINT, GL_NICEST);
  glLineWidth(2.3f);
  glColor4f(1.0f, 1.0f, 1.0f, 0.92f);
  constexpr float kZBias = 0.0058f;
  glBegin(GL_LINES);
  glVertex3f(center.x - dx * halfLen, center.y - dy * halfLen, center.z + kZBias);
  glVertex3f(center.x + dx * halfLen, center.y + dy * halfLen, center.z + kZBias);
  glEnd();
  glDisable(GL_LINE_SMOOTH);
}


static constexpr float kChromaticityRulerHudLabelScale = 0.85f * 1.5f;

struct SpectralWlLabelLayout {
  float wlNm = 0.0f;
  Vec3 locusPos{};
  float nx = 0.0f;
  float ny = 0.0f;
  float baselineX = 0.0f;
  float baselineY = 0.0f;
  bool valid = false;
};

static void normalize2f(float* x, float* y) {
  const float len = std::hypot(*x, *y);
  if (len < 1e-8f) return;
  *x /= len;
  *y /= len;
}

static bool spectralWlOutwardNormalAt(const std::function<Vec3(float)>& posAtWl,
                                      float wlRangeMin,
                                      float wlRangeMax,
                                      float wlF,
                                      const Vec3& pos,
                                      const Vec3& diagramCenter,
                                      float tangentDeltaNm,
                                      float* nx,
                                      float* ny) {
  float wlLo = std::max(wlRangeMin, wlF - tangentDeltaNm);
  float wlHi = std::min(wlRangeMax, wlF + tangentDeltaNm);
  if (wlHi - wlLo < 1.0f) return false;
  Vec3 pm = posAtWl(wlLo);
  Vec3 pp = posAtWl(wlHi);
  if (wlF <= wlRangeMin + tangentDeltaNm) {
    wlLo = wlF;
    wlHi = std::min(wlRangeMax, wlF + tangentDeltaNm * 3.0f);
    pm = pos;
    pp = posAtWl(wlHi);
  } else if (wlF >= wlRangeMax - tangentDeltaNm) {
    wlHi = wlF;
    wlLo = std::max(wlRangeMin, wlF - tangentDeltaNm * 3.0f);
    pp = pos;
    pm = posAtWl(wlLo);
  }
  float tx = pp.x - pm.x;
  float ty = pp.y - pm.y;
  const float tlen = std::hypot(tx, ty);
  if (tlen < 1e-7f) return false;
  tx /= tlen;
  ty /= tlen;
  float nnx = -ty;
  float nny = tx;
  if (nnx * (pos.x - diagramCenter.x) + nny * (pos.y - diagramCenter.y) < 0.0f) {
    nnx = -nnx;
    nny = -nny;
  }
  *nx = nnx;
  *ny = nny;
  return true;
}

static void harmonizeSpectralWlEndpointNormals(std::vector<SpectralWlLabelLayout>& layouts) {
  if (layouts.size() < 2u) return;
  if (layouts.front().valid && layouts[1].valid) {
    layouts.front().nx = layouts[1].nx;
    layouts.front().ny = layouts[1].ny;
  }
}

static float pointSegmentDistanceSq(float px,
                                    float py,
                                    float ax,
                                    float ay,
                                    float bx,
                                    float by) {
  const float abx = bx - ax;
  const float aby = by - ay;
  const float abLenSq = abx * abx + aby * aby;
  if (abLenSq < 1e-12f) {
    const float dx = px - ax;
    const float dy = py - ay;
    return dx * dx + dy * dy;
  }
  const float t = std::clamp(((px - ax) * abx + (py - ay) * aby) / abLenSq, 0.0f, 1.0f);
  const float cx = ax + abx * t;
  const float cy = ay + aby * t;
  const float dx = px - cx;
  const float dy = py - cy;
  return dx * dx + dy * dy;
}

static bool spectralWlLabelTextClear(const SpectralWlLabelLayout& layout,
                                     float textW,
                                     float textAscent,
                                     float textDescent,
                                     float textOutlineWorld,
                                     float tickWorld,
                                     float wpp,
                                     const Vec3& diagramCenter,
                                     float anchorX,
                                     float anchorY,
                                     float diagramClearanceScale) {
  const float halfW = textW * 0.5f;
  const float baselineShiftY = textAscent * 0.35f;
  const float baselineX = anchorX - halfW;
  const float baselineY = anchorY - baselineShiftY;
  const float pad = textOutlineWorld + wpp * 1.5f;
  const float top = baselineY - textAscent - pad;
  const float bottom = baselineY + textDescent + pad;
  const float left = baselineX - pad;
  const float right = baselineX + textW + pad;
  const float corners[4][2] = {
      {left, top},
      {right, top},
      {left, bottom},
      {right, bottom},
  };

  const float tickEndX = layout.locusPos.x + layout.nx * tickWorld;
  const float tickEndY = layout.locusPos.y + layout.ny * tickWorld;
  const float tickGap = wpp * 2.0f;
  const float tickGapSq = tickGap * tickGap;
  const float locusRadius = std::hypot(layout.locusPos.x - diagramCenter.x, layout.locusPos.y - diagramCenter.y);
  const float centerGap = wpp * 1.5f * diagramClearanceScale;

  for (int i = 0; i < 4; ++i) {
    const float cx = corners[i][0];
    const float cy = corners[i][1];
    const float alongN =
        (cx - layout.locusPos.x) * layout.nx + (cy - layout.locusPos.y) * layout.ny;
    if (alongN < tickWorld + tickGap) return false;
    const float cornerRadius = std::hypot(cx - diagramCenter.x, cy - diagramCenter.y);
    if (cornerRadius < locusRadius + centerGap) return false;
    if (pointSegmentDistanceSq(cx, cy, layout.locusPos.x, layout.locusPos.y, tickEndX, tickEndY) < tickGapSq) {
      return false;
    }
  }
  return true;
}

static bool placeSpectralWlLabelText(const SpectralWlLabelLayout& layout,
                                     float textW,
                                     float textAscent,
                                     float textDescent,
                                     float textOutlineWorld,
                                     float tickWorld,
                                     float wpp,
                                     const Vec3& diagramCenter,
                                     float distanceScale,
                                     float diagramClearanceScale,
                                     float* baselineX,
                                     float* baselineY) {
  const float textH = textAscent + textDescent + 2.0f * textOutlineWorld;
  const float extentAlongN =
      0.38f * (std::fabs(layout.nx) * textW + std::fabs(layout.ny) * textH);
  const float extentAlongT =
      0.5f * (std::fabs(-layout.ny) * textW + std::fabs(layout.nx) * textH);
  const float tangentX = -layout.ny;
  const float tangentY = layout.nx;
  const float labelGap = wpp * 3.0f * distanceScale;
  const float baselineShiftY = textAscent * 0.35f;

  const float minDist = tickWorld + labelGap + extentAlongN;
  float bestDist = minDist;
  float bestTang = 0.0f;
  bool found = false;
  for (int tangStep = 0; tangStep < 5; ++tangStep) {
    const float tangOff = static_cast<float>(tangStep - 2) * extentAlongT * 0.55f;
    float dist = minDist;
    for (int iter = 0; iter < 20; ++iter) {
      const float anchorX = layout.locusPos.x + layout.nx * dist + tangentX * tangOff;
      const float anchorY = layout.locusPos.y + layout.ny * dist + tangentY * tangOff;
      if (spectralWlLabelTextClear(layout, textW, textAscent, textDescent, textOutlineWorld, tickWorld, wpp,
                                   diagramCenter, anchorX, anchorY, diagramClearanceScale)) {
        bestDist = dist;
        bestTang = tangOff;
        found = true;
        break;
      }
      dist += wpp * 3.5f;
    }
    if (found) break;
  }
  if (!found) {
    bestDist = minDist + wpp * 3.0f;
  }
  const float anchorX = layout.locusPos.x + layout.nx * bestDist + tangentX * bestTang;
  const float anchorY = layout.locusPos.y + layout.ny * bestDist + tangentY * bestTang;
  *baselineX = anchorX - textW * 0.5f;
  *baselineY = anchorY - baselineShiftY;
  return found;
}

void drawChromaticityWavelengthLabels(const PlotRemapSpec& spec,
                                      const CameraState& cam,
                                      int viewportHeight,
                                      float fovyDegrees,
                                      const HudTextRenderer& hud) {
  if (!hud.available) return;
  const bool kirk2019 = spec.chromaticity.diagramSpace == WorkshopColor::ChromaticityDiagramSpace::Kirk2019Rg;
  const std::array<int, kSpectralWavelengthLabelCount>& wavelengthLabelsNm =
      spectralLabelWavelengthsNm(spec.chromaticity.diagramSpace);
  const float wlRangeMin = kirk2019 ? 400.0f : 380.0f;
  const float wlRangeMax = kirk2019 ? 700.0f : 780.0f;
  const Vec3 center =
      kirk2019
          ? mapKirkRgToViewer(spec, WorkshopColor::xyzToKirkRg(WorkshopColor::xyToXyz({0.3127f, 0.3290f}, 1.0f)))
          : mapChromaticityCoordsToViewer(spec, spec.chromaticityWhite, 0.0f);
  const float wpp = worldUnitsPerScreenPixel(cam, viewportHeight, fovyDegrees);
  if (wpp <= 0.0f || !std::isfinite(wpp)) return;


  const float effLabel = hudEffectiveTextScale(hud, kChromaticityRulerHudLabelScale);
  const float metricHeight = static_cast<float>(std::max(1, hud.atlas.ascent + hud.atlas.descent));
  const float textScale = worldAtlasScaleForHeight(hud, wpp * metricHeight * effLabel);
  if (textScale <= 0.0f) return;
  constexpr float kLabelZBias = 0.0145f;
  constexpr float kTickZBias = 0.012f;
  const float tickWorld = wpp * 30.0f;
  const float textOutlineWorld = std::max(wpp * 0.65f, textScale * 0.42f);
  const float textAscent = static_cast<float>(hud.atlas.ascent) * textScale;
  const float textDescent = static_cast<float>(hud.atlas.descent) * textScale;

  std::function<Vec3(float)> posAtWl = [&](float wlNm) -> Vec3 {
    if (kirk2019) {
      const WorkshopColor::Vec2f rg =
          WorkshopColor::lmsToKirkRg(WorkshopColor::cie2006LmsCmfsInterpolated(wlNm));
      if (!WorkshopColor::isFinite(rg)) return Vec3{};
      const Vec3 p = mapKirkRgToViewer(spec, rg);
      if (!std::isfinite(p.x) || !std::isfinite(p.y)) return Vec3{};
      return p;
    }
    const WorkshopColor::Vec3f xyz = WorkshopColor::cie1931CmfXyzInterpolated(wlNm);
    if (!WorkshopColor::isFinite(xyz)) return Vec3{};
    const WorkshopColor::Vec2f xy = WorkshopColor::xyzToXy(xyz, spec.chromaticityWhite);
    if (!WorkshopColor::isFinite(xy)) return Vec3{};
    const Vec3 p = mapChromaticityCoordsToViewer(spec, xy, 0.0f);
    if (!std::isfinite(p.x) || !std::isfinite(p.y)) return Vec3{};
    return p;
  };

  constexpr float kTangentDeltaNm = 5.0f;
  std::vector<SpectralWlLabelLayout> layouts;
  layouts.reserve(wavelengthLabelsNm.size());
  for (int wl : wavelengthLabelsNm) {
    SpectralWlLabelLayout layout{};
    layout.wlNm = static_cast<float>(wl);
    layout.locusPos = posAtWl(layout.wlNm);
    if (!std::isfinite(layout.locusPos.x) || !std::isfinite(layout.locusPos.y)) continue;
    if (!spectralWlOutwardNormalAt(posAtWl, wlRangeMin, wlRangeMax, layout.wlNm, layout.locusPos, center,
                                   kTangentDeltaNm, &layout.nx, &layout.ny)) {
      continue;
    }
    layout.valid = true;
    layouts.push_back(layout);
  }
  harmonizeSpectralWlEndpointNormals(layouts);

  for (std::size_t i = 0; i < layouts.size(); ++i) {
    auto& layout = layouts[i];
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d nm", static_cast<int>(layout.wlNm));
    const std::string text(buf);
    const float textW = WorkshopText::measureTextWidth(hud.atlas, text, textScale);
    const bool violetLabel = (i == 0u);
    float distanceScale = 0.82f;
    float diagramClearanceScale = 1.0f;
    if (violetLabel) {
      distanceScale = kirk2019 ? 0.52f : 0.72f;
      diagramClearanceScale = kirk2019 ? 0.15f : 0.55f;
    }
    placeSpectralWlLabelText(layout, textW, textAscent, textDescent, textOutlineWorld, tickWorld, wpp, center,
                             distanceScale, diagramClearanceScale, &layout.baselineX, &layout.baselineY);
  }

  // macos GL often wont go past 1px lines, draw a few paralell strokes instead
  auto drawTickStrokes = [&](const SpectralWlLabelLayout& layout) {
    const float zx = layout.locusPos.z + kTickZBias;
    const float px = -layout.ny;
    const float py = layout.nx;
    const float sep = wpp * 0.55f;
    for (int s = -1; s <= 1; ++s) {
      const float ox = px * sep * static_cast<float>(s);
      const float oy = py * sep * static_cast<float>(s);
      glVertex3f(layout.locusPos.x + ox, layout.locusPos.y + oy, zx);
      glVertex3f(layout.locusPos.x + ox + layout.nx * tickWorld, layout.locusPos.y + oy + layout.ny * tickWorld,
                 zx);
    }
  };
  glDisable(GL_LINE_SMOOTH);
  glLineWidth(1.0f);
  glBegin(GL_LINES);
  for (const auto& layout : layouts) {
    const Vec3 wc = wavelengthGuideColor(layout.wlNm);
    glColor4f(wc.x, wc.y, wc.z, 0.94f);
    drawTickStrokes(layout);
  }
  glEnd();

  for (const auto& layout : layouts) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d nm", static_cast<int>(layout.wlNm));
    const std::string text(buf);
    const Vec3 wc = wavelengthGuideColor(layout.wlNm);
    drawWorldAtlasTextShadowedBlackOutline(hud, text, layout.baselineX, layout.baselineY,
                                           layout.locusPos.z + kLabelZBias, textScale, 0.94f, wc.x, wc.y, wc.z,
                                           wpp * 0.32f, textOutlineWorld);
  }
}

#if defined(LSP_CIE_PLOT_VIEWER)
static void multiplyGlMat4Vec4(const GLdouble m[16], GLdouble x, GLdouble y, GLdouble z, GLdouble w,
                               GLdouble out[4]) {
  for (int r = 0; r < 4; ++r) {
    out[r] = m[r] * x + m[r + 4] * y + m[r + 8] * z + m[r + 12] * w;
  }
}

static bool projectWorldToFramebuffer(const GLdouble modelMatrix[16],
                                      const GLdouble projMatrix[16],
                                      const GLint viewport[4],
                                      GLdouble objX,
                                      GLdouble objY,
                                      GLdouble objZ,
                                      GLdouble* winX,
                                      GLdouble* winY) {
  GLdouble eye[4];
  multiplyGlMat4Vec4(modelMatrix, objX, objY, objZ, 1.0, eye);
  GLdouble clip[4];
  multiplyGlMat4Vec4(projMatrix, eye[0], eye[1], eye[2], eye[3], clip);
  const GLdouble cw = clip[3];
  if (std::fabs(cw) < 1e-20) return false;
  const GLdouble ndcx = clip[0] / cw;
  const GLdouble ndcy = clip[1] / cw;
  *winX = viewport[0] + (ndcx + 1.0) * 0.5 * static_cast<GLdouble>(viewport[2]);
  *winY = viewport[1] + (ndcy + 1.0) * 0.5 * static_cast<GLdouble>(viewport[3]);
  return std::isfinite(*winX) && std::isfinite(*winY);
}

static double chromaticityNiceTickStep(double span, double targetTicks) {
  if (!(span > 1e-15) || targetTicks <= 0.0) return 0.05;
  const double raw = span / targetTicks;
  const double exp = std::floor(std::log10(raw));
  const double f = raw / std::pow(10.0, exp);
  double nf = 10.0;
  if (f < 1.5) nf = 1.0;
  else if (f < 3.5) nf = 2.0;
  else if (f < 7.5) nf = 5.0;
  return nf * std::pow(10.0, exp);
}

static int decimalsForTickStep(double step) {
  if (step >= 0.0995) return 1;
  if (step >= 0.0195) return 2;
  if (step >= 0.00195) return 3;
  return 4;
}

static void formatChromaticityTickLabel(double v, int decimals, char* buf, size_t bufSize) {
  if (decimals <= 1) {
    std::snprintf(buf, bufSize, "%.1f", v);
  } else if (decimals == 2) {
    std::snprintf(buf, bufSize, "%.2f", v);
  } else if (decimals == 3) {
    std::snprintf(buf, bufSize, "%.3f", v);
  } else if (decimals == 4) {
    std::snprintf(buf, bufSize, "%.4f", v);
  }
}


static void drawHudTextLineRotated(const HudTextRenderer& hud,
                                   const std::string& text,
                                   float anchorX,
                                   float anchorY,
                                   float scale,
                                   float degreesCCW,
                                   float alpha,
                                   float r,
                                   float g,
                                   float b) {
  if (!hud.available || text.empty()) return;
  const float sc = hudEffectiveTextScale(hud, scale);
  const float textW = WorkshopText::measureTextWidth(hud.atlas, text, sc);
  const float ascent = static_cast<float>(std::max(1, hud.atlas.ascent)) * sc;
  const float descent = static_cast<float>(std::max(0, hud.atlas.descent)) * sc;
  const float baselineLocal = -0.5f * (ascent - descent);
  glPushMatrix();
  glTranslatef(anchorX, anchorY, 0.0f);
  glRotatef(degreesCCW, 0.0f, 0.0f, 1.0f);
  drawHudTextLineRaw(hud, text, std::round(-textW * 0.5f), std::round(baselineLocal), sc, alpha, r, g, b);
  glPopMatrix();
}





void drawChromaticityScreenAxisRulers(const PlotRemapSpec& spec,
                                      const GLdouble modelMatrix[16],
                                      const GLdouble projMatrix[16],
                                      const GLint viewport[4],
                                      int sidebarFbPixels,
                                      const HudTextRenderer& hud,
                                      ChromaticityRulerLayer layer) {
  const int vpX = viewport[0];
  const int vpY = viewport[1];
  const int vpW = viewport[2];
  const int vpH = viewport[3];
  if (!hud.available || vpW < 64 || vpH < 64) return;



  constexpr double kLeftMargin = 124.0;
  constexpr double kBottomMargin = 100.0;
  constexpr double kTopEdgeInset = 14.0;
  constexpr double kRightEdgeGutter = 12.0;

  constexpr float kAxisLegendBottomInset = 20.0f;
  constexpr float kAxisLegendGapBelowTickNumbers = 14.0f;
  constexpr float kAxisLegendRotatedAnchorX = 30.0f;
  constexpr float kAxisLegendXTitleSidePad = 14.0f;
  constexpr double kTickLenBottom = 12.0;
  constexpr double kTickLenLeft = 12.0;
  const double plotLeft = kLeftMargin;
  const double plotBottom = kBottomMargin;
  const int rightReserve = std::max(0, sidebarFbPixels);
  const double plotRight = std::max(
      plotLeft + 48.0, static_cast<double>(vpX + vpW) - static_cast<double>(rightReserve) - kRightEdgeGutter);
  const double plotTop = static_cast<double>(vpY + vpH) - kTopEdgeInset;
  if (plotRight <= plotLeft + 8.0 || plotTop <= plotBottom + 8.0) return;

  auto projectVec = [&](const Vec3& v, GLdouble* wx, GLdouble* wy) -> bool {
    return projectWorldToFramebuffer(modelMatrix, projMatrix, viewport, static_cast<GLdouble>(v.x),
                                   static_cast<GLdouble>(v.y), static_cast<GLdouble>(v.z), wx, wy);
  };

  const WorkshopColor::ChromaticityDiagramSpace cieDiagram = spec.chromaticity.diagramSpace;
  const bool uvp1976 = cieDiagram == WorkshopColor::ChromaticityDiagramSpace::Cie1976Uvp;
  const bool kirk2019 = cieDiagram == WorkshopColor::ChromaticityDiagramSpace::Kirk2019Rg;
  constexpr float kUvpRulerV = 0.26f;
  constexpr float kUvpRulerU = 0.20f;
  constexpr float kKirkRulerG = 0.02f;
  constexpr float kKirkRulerR = 0.02f;

  float xVisLo = 1e9f;
  float xVisHi = -1e9f;
  bool anyX = false;
  if (uvp1976) {
    for (float uc = -0.02f; uc <= 0.72f; uc += 0.0025f) {
      const WorkshopColor::Vec2f xy = WorkshopColor::uvpToXy({uc, kUvpRulerV});
      if (!WorkshopColor::isFinite(xy) || xy.x + xy.y > 1.05f) continue;
      const Vec3 v = mapChromaticityCoordsToViewer(spec, xy, 0.0f);
      GLdouble wx = 0.0;
      GLdouble wy = 0.0;
      if (!projectVec(v, &wx, &wy)) continue;
      if (wx >= plotLeft && wx <= plotRight && wy >= plotBottom && wy <= plotTop) {
        anyX = true;
        xVisLo = std::min(xVisLo, uc);
        xVisHi = std::max(xVisHi, uc);
      }
    }
  } else if (kirk2019) {
    for (float rc = -0.02f; rc <= 1.02f; rc += 0.0025f) {
      const Vec3 v = mapKirkRgToViewer(spec, {rc, kKirkRulerG});
      GLdouble wx = 0.0;
      GLdouble wy = 0.0;
      if (!projectVec(v, &wx, &wy)) continue;
      if (wx >= plotLeft && wx <= plotRight && wy >= plotBottom && wy <= plotTop) {
        anyX = true;
        xVisLo = std::min(xVisLo, rc);
        xVisHi = std::max(xVisHi, rc);
      }
    }
  } else {
    for (float xc = -0.06f; xc <= 0.96f; xc += 0.0025f) {
      const Vec3 v = mapChromaticityCoordsToViewer(spec, WorkshopColor::Vec2f{xc, 0.0f}, 0.0f);
      GLdouble wx = 0.0;
      GLdouble wy = 0.0;
      if (!projectVec(v, &wx, &wy)) continue;
      if (wx >= plotLeft && wx <= plotRight && wy >= plotBottom && wy <= plotTop) {
        anyX = true;
        xVisLo = std::min(xVisLo, xc);
        xVisHi = std::max(xVisHi, xc);
      }
    }
  }
  if (!anyX || !(xVisHi > xVisLo)) {
    xVisLo = 0.0f;
    if (uvp1976) {
      xVisHi = 0.66f;
    } else if (kirk2019) {
      xVisHi = 0.95f;
    } else {
      xVisHi = 0.78f;
    }
  } else {
    const float pad = static_cast<float>((xVisHi - xVisLo) * 0.04f);
    if (uvp1976) {
      xVisLo = std::max(-0.02f, xVisLo - pad);
      xVisHi = std::min(0.70f, xVisHi + pad);
    } else if (kirk2019) {
      xVisLo = std::max(-0.02f, xVisLo - pad);
      xVisHi = std::min(1.0f, xVisHi + pad);
    } else {
      xVisLo = std::max(-0.02f, xVisLo - pad);
      xVisHi = std::min(0.92f, xVisHi + pad);
    }
  }

  float yVisLo = 1e9f;
  float yVisHi = -1e9f;
  bool anyY = false;
  if (uvp1976) {
    for (float vc = -0.02f; vc <= 0.68f; vc += 0.0025f) {
      const WorkshopColor::Vec2f xy = WorkshopColor::uvpToXy({kUvpRulerU, vc});
      if (!WorkshopColor::isFinite(xy) || xy.x + xy.y > 1.05f) continue;
      const Vec3 v = mapChromaticityCoordsToViewer(spec, xy, 0.0f);
      GLdouble wx = 0.0;
      GLdouble wy = 0.0;
      if (!projectVec(v, &wx, &wy)) continue;
      if (wx >= plotLeft && wx <= plotRight && wy >= plotBottom && wy <= plotTop) {
        anyY = true;
        yVisLo = std::min(yVisLo, vc);
        yVisHi = std::max(yVisHi, vc);
      }
    }
  } else if (kirk2019) {
    for (float gc = -0.02f; gc <= 1.02f; gc += 0.0025f) {
      const Vec3 v = mapKirkRgToViewer(spec, {kKirkRulerR, gc});
      GLdouble wx = 0.0;
      GLdouble wy = 0.0;
      if (!projectVec(v, &wx, &wy)) continue;
      if (wx >= plotLeft && wx <= plotRight && wy >= plotBottom && wy <= plotTop) {
        anyY = true;
        yVisLo = std::min(yVisLo, gc);
        yVisHi = std::max(yVisHi, gc);
      }
    }
  } else {
    for (float yc = -0.06f; yc <= 0.96f; yc += 0.0025f) {
      const Vec3 v = mapChromaticityCoordsToViewer(spec, WorkshopColor::Vec2f{0.0f, yc}, 0.0f);
      GLdouble wx = 0.0;
      GLdouble wy = 0.0;
      if (!projectVec(v, &wx, &wy)) continue;
      if (wx >= plotLeft && wx <= plotRight && wy >= plotBottom && wy <= plotTop) {
        anyY = true;
        yVisLo = std::min(yVisLo, yc);
        yVisHi = std::max(yVisHi, yc);
      }
    }
  }
  if (!anyY || !(yVisHi > yVisLo)) {
    yVisLo = 0.0f;
    if (uvp1976) {
      yVisHi = 0.62f;
    } else if (kirk2019) {
      yVisHi = 0.90f;
    } else {
      yVisHi = 0.88f;
    }
  } else {
    const float pad = static_cast<float>((yVisHi - yVisLo) * 0.04f);
    if (uvp1976) {
      yVisLo = std::max(-0.02f, yVisLo - pad);
      yVisHi = std::min(0.66f, yVisHi + pad);
    } else if (kirk2019) {
      yVisLo = std::max(-0.02f, yVisLo - pad);
      yVisHi = std::min(1.0f, yVisHi + pad);
    } else {
      yVisLo = std::max(-0.02f, yVisLo - pad);
      yVisHi = std::min(0.95f, yVisHi + pad);
    }
  }

  const double xSpan = static_cast<double>(xVisHi - xVisLo);
  const double ySpan = static_cast<double>(yVisHi - yVisLo);
  const float plotWpx = static_cast<float>(plotRight - plotLeft);
  const float plotHpx = static_cast<float>(plotTop - plotBottom);



  GLdouble wxXLo = 0.0;
  GLdouble wyXLo = 0.0;
  GLdouble wxXHi = 0.0;
  GLdouble wyXHi = 0.0;
  GLdouble wxYLo = 0.0;
  GLdouble wyYLo = 0.0;
  GLdouble wxYHi = 0.0;
  GLdouble wyYHi = 0.0;
  WorkshopColor::Vec2f xyXLo = WorkshopColor::Vec2f{xVisLo, 0.0f};
  WorkshopColor::Vec2f xyXHi = WorkshopColor::Vec2f{xVisHi, 0.0f};
  WorkshopColor::Vec2f xyYLo = WorkshopColor::Vec2f{0.0f, yVisLo};
  WorkshopColor::Vec2f xyYHi = WorkshopColor::Vec2f{0.0f, yVisHi};
  if (uvp1976) {
    xyXLo = WorkshopColor::uvpToXy({xVisLo, kUvpRulerV});
    xyXHi = WorkshopColor::uvpToXy({xVisHi, kUvpRulerV});
    xyYLo = WorkshopColor::uvpToXy({kUvpRulerU, yVisLo});
    xyYHi = WorkshopColor::uvpToXy({kUvpRulerU, yVisHi});
  }
  const Vec3 vxLo = kirk2019 ? mapKirkRgToViewer(spec, {xVisLo, kKirkRulerG})
                             : mapChromaticityCoordsToViewer(spec, xyXLo, 0.0f);
  const Vec3 vxHi = kirk2019 ? mapKirkRgToViewer(spec, {xVisHi, kKirkRulerG})
                             : mapChromaticityCoordsToViewer(spec, xyXHi, 0.0f);
  const Vec3 vyLo = kirk2019 ? mapKirkRgToViewer(spec, {kKirkRulerR, yVisLo})
                             : mapChromaticityCoordsToViewer(spec, xyYLo, 0.0f);
  const Vec3 vyHi = kirk2019 ? mapKirkRgToViewer(spec, {kKirkRulerR, yVisHi})
                             : mapChromaticityCoordsToViewer(spec, xyYHi, 0.0f);
  const bool okXXLo = projectVec(vxLo, &wxXLo, &wyXLo);
  const bool okXXHi = projectVec(vxHi, &wxXHi, &wyXHi);
  const bool okYYLo = projectVec(vyLo, &wxYLo, &wyYLo);
  const bool okYYHi = projectVec(vyHi, &wxYHi, &wyYHi);
  const double pixelsAlongX =
      (okXXLo && okXXHi) ? std::max(1.0, std::fabs(wxXHi - wxXLo)) : static_cast<double>(plotWpx);
  const double pixelsAlongY =
      (okYYLo && okYYHi) ? std::max(1.0, std::fabs(wyYHi - wyYLo)) : static_cast<double>(plotHpx);

  constexpr double kMinPxBetweenLabels = 34.0;
  constexpr double kMaxPxBetweenLabels = 88.0;

  const double xPxBudget =
      kMinPxBetweenLabels +
      (kMaxPxBetweenLabels - kMinPxBetweenLabels) *
          std::clamp((xSpan - 0.045) / (0.52 - 0.045), 0.0, 1.0);
  const double yPxBudget =
      kMinPxBetweenLabels +
      (kMaxPxBetweenLabels - kMinPxBetweenLabels) *
          std::clamp((ySpan - 0.045) / (0.52 - 0.045), 0.0, 1.0);
  const double xTargetTicks = std::clamp(pixelsAlongX / xPxBudget, 5.0, 200.0);
  const double yTargetTicks = std::clamp(pixelsAlongY / yPxBudget, 5.0, 200.0);
  const double xStep = chromaticityNiceTickStep(xSpan, xTargetTicks);
  const double yStep = chromaticityNiceTickStep(ySpan, yTargetTicks);
  const int xDec = decimalsForTickStep(xStep);
  const int yDec = decimalsForTickStep(yStep);
  const float minWxGap = static_cast<float>(
      std::clamp(0.42 * pixelsAlongX / std::max(xTargetTicks, 1.0), 14.0, 48.0));
  const float minWyGap = static_cast<float>(
      std::clamp(0.42 * pixelsAlongY / std::max(yTargetTicks, 1.0), 12.0, 44.0));

  const float labelScale = kChromaticityRulerHudLabelScale;
  const float effLabel = hudEffectiveTextScale(hud, labelScale);

  glMatrixMode(GL_PROJECTION);
  glPushMatrix();
  glLoadIdentity();
  glOrtho(static_cast<GLdouble>(vpX), static_cast<GLdouble>(vpX + vpW), static_cast<GLdouble>(vpY),
          static_cast<GLdouble>(vpY + vpH), -1.0, 1.0);
  glMatrixMode(GL_MODELVIEW);
  glPushMatrix();
  glLoadIdentity();

  glDisable(GL_DEPTH_TEST);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

  if (layer == ChromaticityRulerLayer::Backdrop) {
    drawHudBackdrop(static_cast<float>(vpX), static_cast<float>(vpY), static_cast<float>(vpX + vpW),
                    static_cast<float>(kBottomMargin), 1.0f);
    drawHudBackdrop(static_cast<float>(vpX), static_cast<float>(kBottomMargin),
                    static_cast<float>(vpX + kLeftMargin), static_cast<float>(vpY + vpH), 1.0f);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glEnable(GL_DEPTH_TEST);
    return;
  }


  glDisable(GL_LINE_SMOOTH);
  glLineWidth(1.35f);
  glColor4f(0.72f, 0.76f, 0.84f, 0.55f);
  glBegin(GL_LINES);
  glVertex2d(plotLeft, plotBottom);
  glVertex2d(plotRight, plotBottom);
  glVertex2d(plotLeft, plotBottom);
  glVertex2d(plotLeft, plotTop);
  glEnd();


  const float glyphAscent = static_cast<float>(std::max(1, hud.atlas.ascent)) * effLabel;
  constexpr float kCieAxisLegendScaleMul = 1.5f;
  const float axisLegendScale = labelScale * 0.85f * kCieAxisLegendScaleMul;
  const float effAxisLegend = hudEffectiveTextScale(hud, axisLegendScale);
  const float axisLegendAscent = static_cast<float>(std::max(1, hud.atlas.ascent)) * effAxisLegend;
  const float bottomNumberBaseline =
      static_cast<float>(plotBottom - kTickLenBottom) - 6.0f - glyphAscent;
  const float bottomTitleBaseline = std::max(
      kAxisLegendBottomInset,
      bottomNumberBaseline - axisLegendAscent - kAxisLegendGapBelowTickNumbers);

  glColor4f(0.78f, 0.82f, 0.90f, 0.72f);
  glLineWidth(1.15f);
  GLdouble prevWx = -1e9;
  for (double xv = std::floor(static_cast<double>(xVisLo) / xStep) * xStep; xv <= static_cast<double>(xVisHi) + xStep * 0.5;
       xv += xStep) {
    if (xv < static_cast<double>(xVisLo) - 1e-9 || xv > static_cast<double>(xVisHi) + 1e-9) continue;
    Vec3 v{};
    if (kirk2019) {
      v = mapKirkRgToViewer(spec, {static_cast<float>(xv), kKirkRulerG});
    } else {
      WorkshopColor::Vec2f xyTick = WorkshopColor::Vec2f{static_cast<float>(xv), 0.0f};
      if (uvp1976) {
        xyTick = WorkshopColor::uvpToXy({static_cast<float>(xv), kUvpRulerV});
      }
      if (!WorkshopColor::isFinite(xyTick)) continue;
      v = mapChromaticityCoordsToViewer(spec, xyTick, 0.0f);
    }
    GLdouble wx = 0.0;
    GLdouble wy = 0.0;
    if (!projectVec(v, &wx, &wy)) continue;
    if (wx < plotLeft - 2.0 || wx > plotRight + 2.0) continue;
    if (std::fabs(wx - prevWx) < static_cast<double>(minWxGap)) continue;
    prevWx = wx;
    glBegin(GL_LINES);
    glVertex2d(wx, plotBottom);
    glVertex2d(wx, plotBottom - kTickLenBottom);
    glEnd();
    char buf[32];
    formatChromaticityTickLabel(xv, xDec, buf, sizeof(buf));
    const float textW = WorkshopText::measureTextWidth(hud.atlas, buf, effLabel);
    drawHudTextLine(hud, buf, static_cast<float>(wx - textW * 0.5f), bottomNumberBaseline, labelScale, 0.92f,
                    0.88f, 0.92f, 0.98f);
  }



  constexpr double kYTickToNumberGap = 5.0;
  const double yLabelRightX = plotLeft - kTickLenLeft - kYTickToNumberGap;

  glColor4f(0.78f, 0.82f, 0.90f, 0.72f);
  GLdouble prevWy = -1e9;
  for (double yv = std::floor(static_cast<double>(yVisLo) / yStep) * yStep; yv <= static_cast<double>(yVisHi) + yStep * 0.5;
       yv += yStep) {
    if (yv < static_cast<double>(yVisLo) - 1e-9 || yv > static_cast<double>(yVisHi) + 1e-9) continue;
    Vec3 v{};
    if (kirk2019) {
      v = mapKirkRgToViewer(spec, {kKirkRulerR, static_cast<float>(yv)});
    } else {
      WorkshopColor::Vec2f xyTick = WorkshopColor::Vec2f{0.0f, static_cast<float>(yv)};
      if (uvp1976) {
        xyTick = WorkshopColor::uvpToXy({kUvpRulerU, static_cast<float>(yv)});
      }
      if (!WorkshopColor::isFinite(xyTick)) continue;
      v = mapChromaticityCoordsToViewer(spec, xyTick, 0.0f);
    }
    GLdouble wx = 0.0;
    GLdouble wy = 0.0;
    if (!projectVec(v, &wx, &wy)) continue;
    if (wy < plotBottom - 2.0 || wy > plotTop + 2.0) continue;
    if (std::fabs(wy - prevWy) < static_cast<double>(minWyGap)) continue;
    prevWy = wy;
    glBegin(GL_LINES);
    glVertex2d(plotLeft, wy);
    glVertex2d(plotLeft - kTickLenLeft, wy);
    glEnd();
    char buf[32];
    formatChromaticityTickLabel(yv, yDec, buf, sizeof(buf));
    const float textW = WorkshopText::measureTextWidth(hud.atlas, buf, effLabel);
    const float ty = static_cast<float>(wy) - static_cast<float>(hud.atlas.ascent) * effLabel * 0.38f;
    const float labelX = std::max(10.0f, static_cast<float>(yLabelRightX - static_cast<double>(textW)));
    drawHudTextLine(hud, buf, labelX, ty, labelScale, 0.92f, 0.88f, 0.92f, 0.98f);
  }

  {
    const std::string xLegend =
        uvp1976 ? "u' (CIE 1976)" : (kirk2019 ? "r (Kirk 2019)" : "x (CIE 1931)");
    const float xLegendW = WorkshopText::measureTextWidth(hud.atlas, xLegend, effAxisLegend);
    const float xTitleX = static_cast<float>((plotLeft + plotRight) * 0.5 - static_cast<double>(xLegendW) * 0.5);
    const float xTitleClamped =
        clampf(xTitleX, static_cast<float>(vpX) + kAxisLegendXTitleSidePad,
               static_cast<float>(plotRight) - xLegendW - kAxisLegendXTitleSidePad);
    drawHudTextLine(hud, xLegend, std::round(xTitleClamped), bottomTitleBaseline, axisLegendScale, 0.78f, 0.78f,
                    0.84f, 0.92f);
  }
  {
    const float yLegScale = axisLegendScale;
    const float yAnchorX = kAxisLegendRotatedAnchorX;
    const float yAnchorY = static_cast<float>((plotBottom + plotTop) * 0.5);
    const std::string yLegend =
        uvp1976 ? "v' (CIE 1976)" : (kirk2019 ? "g (Kirk 2019)" : "y (CIE 1931)");
    drawHudTextLineRotated(hud, yLegend, yAnchorX, yAnchorY, yLegScale, 90.0f, 0.92f, 0.78f, 0.78f, 0.84f);
  }

  glPopMatrix();
  glMatrixMode(GL_PROJECTION);
  glPopMatrix();
  glMatrixMode(GL_MODELVIEW);

  glEnable(GL_DEPTH_TEST);
}
#endif


void drawChromaticityDiagramGridAndAxes(const PlotRemapSpec& spec, bool showGrid) {
  if (!showGrid) return;

  constexpr float kGridZBias = -0.0075f;
  auto cornerXy = [&](float cx, float cy) {
    const Vec3 p = mapChromaticityCoordsToViewer(spec, WorkshopColor::Vec2f{cx, cy}, 0.0f);
    return Vec3{p.x, p.y, p.z + kGridZBias};
  };
  const auto finite3 = [](const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
  };

  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

  if (spec.chromaticity.diagramSpace == WorkshopColor::ChromaticityDiagramSpace::Cie1976Uvp) {
    constexpr float kUMin = 0.0f;
    constexpr float kUMax = 0.66f;
    constexpr float kVMin = 0.02f;
    constexpr float kVMax = 0.60f;
    constexpr float kStepMinor = 0.05f;
    constexpr float kStepMajor = 0.10f;


    auto drawUvpSegment = [&](float lineWidth, float cr, float cg, float cb, float a,
                              const WorkshopColor::Vec2f& uvA, const WorkshopColor::Vec2f& uvB) {
      const WorkshopColor::Vec2f xyA = WorkshopColor::uvpToXy(uvA);
      const WorkshopColor::Vec2f xyB = WorkshopColor::uvpToXy(uvB);
      const Vec3 pa = mapChromaticityCoordsToViewer(spec, xyA, 0.0f);
      const Vec3 pb = mapChromaticityCoordsToViewer(spec, xyB, 0.0f);
      if (!finite3(pa) || !finite3(pb)) return;
      glLineWidth(lineWidth);
      glColor4f(cr, cg, cb, a);
      glBegin(GL_LINES);
      glVertex3f(pa.x, pa.y, pa.z + kGridZBias);
      glVertex3f(pb.x, pb.y, pb.z + kGridZBias);
      glEnd();
    };
    glDisable(GL_LINE_SMOOTH);
    for (float u = kUMin; u <= kUMax + 1e-6f; u += kStepMinor) {
      drawUvpSegment(1.0f, 0.58f, 0.62f, 0.68f, 0.13f, {u, kVMin}, {u, kVMax});
    }
    for (float v = kVMin; v <= kVMax + 1e-6f; v += kStepMinor) {
      drawUvpSegment(1.0f, 0.58f, 0.62f, 0.68f, 0.13f, {kUMin, v}, {kUMax, v});
    }
    for (float u = 0.0f; u <= kUMax + 1e-6f; u += kStepMajor) {
      drawUvpSegment(1.35f, 0.66f, 0.71f, 0.78f, 0.24f, {u, kVMin}, {u, kVMax});
    }
    for (float v = kVMin; v <= kVMax + 1e-6f; v += kStepMajor) {
      drawUvpSegment(1.35f, 0.66f, 0.71f, 0.78f, 0.24f, {kUMin, v}, {kUMax, v});
    }
    return;
  }

  if (spec.chromaticity.diagramSpace == WorkshopColor::ChromaticityDiagramSpace::Kirk2019Rg) {
    constexpr float kRMin = 0.0f;
    constexpr float kRMax = 1.0f;
    constexpr float kGMin = 0.0f;
    constexpr float kGMax = 1.0f;
    constexpr float kStepMinor = 0.05f;
    constexpr float kStepMajor = 0.10f;
    auto posKirk = [&](const WorkshopColor::Vec2f& rg) -> Vec3 {
      const Vec3 p = mapKirkRgToViewer(spec, rg);
      return Vec3{p.x, p.y, p.z + kGridZBias};
    };
    auto drawKirkSegment = [&](const WorkshopColor::Vec2f& a, const WorkshopColor::Vec2f& b, float lineWidth,
                               float cr, float cg, float cb, float aAlpha) {
      const Vec3 pa = posKirk(a);
      const Vec3 pb = posKirk(b);
      if (!finite3(pa) || !finite3(pb)) return;
      glLineWidth(lineWidth);
      glColor4f(cr, cg, cb, aAlpha);
      glBegin(GL_LINES);
      glVertex3f(pa.x, pa.y, pa.z);
      glVertex3f(pb.x, pb.y, pb.z);
      glEnd();
    };
    glDisable(GL_LINE_SMOOTH);
    for (float r = kRMin; r <= kRMax + 1e-6f; r += kStepMinor) {
      drawKirkSegment({r, kGMin}, {r, kGMax}, 1.0f, 0.58f, 0.62f, 0.68f, 0.13f);
    }
    for (float g = kGMin; g <= kGMax + 1e-6f; g += kStepMinor) {
      drawKirkSegment({kRMin, g}, {kRMax, g}, 1.0f, 0.58f, 0.62f, 0.68f, 0.13f);
    }
    for (float r = 0.0f; r <= kRMax + 1e-6f; r += kStepMajor) {
      drawKirkSegment({r, kGMin}, {r, kGMax}, 1.35f, 0.66f, 0.71f, 0.78f, 0.24f);
    }
    for (float g = kGMin; g <= kGMax + 1e-6f; g += kStepMajor) {
      drawKirkSegment({kRMin, g}, {kRMax, g}, 1.35f, 0.66f, 0.71f, 0.78f, 0.24f);
    }
    drawKirkSegment({kRMin, kGMin}, {kRMin, kGMax}, 1.0f, 0.52f, 0.56f, 0.62f, 0.10f);
    drawKirkSegment({kRMin, kGMin}, {kRMax, kGMin}, 1.0f, 0.52f, 0.56f, 0.62f, 0.10f);
    glEnable(GL_LINE_STIPPLE);
    glLineStipple(1, 0x00FF);
    drawKirkSegment({kRMax, kGMin}, {kRMin, kGMax}, 1.35f, 0.66f, 0.71f, 0.78f, 0.30f);
    glDisable(GL_LINE_STIPPLE);
    return;
  }

  constexpr float kXMin = 0.0f;
  constexpr float kXMax = 0.78f;
  constexpr float kYMin = 0.0f;
  constexpr float kYMax = 0.88f;
  constexpr float kStepMinor = 0.05f;
  constexpr float kStepMajor = 0.10f;

  glDisable(GL_LINE_SMOOTH);
  glLineWidth(1.0f);
  glColor4f(0.58f, 0.62f, 0.68f, 0.13f);
  glBegin(GL_LINES);
  for (float x = kXMin; x <= kXMax + 1e-6f; x += kStepMinor) {
    const Vec3 a = cornerXy(x, kYMin);
    const Vec3 b = cornerXy(x, kYMax);
    if (finite3(a) && finite3(b)) {
      glVertex3f(a.x, a.y, a.z);
      glVertex3f(b.x, b.y, b.z);
    }
  }
  for (float y = kYMin; y <= kYMax + 1e-6f; y += kStepMinor) {
    const Vec3 a = cornerXy(kXMin, y);
    const Vec3 b = cornerXy(kXMax, y);
    if (finite3(a) && finite3(b)) {
      glVertex3f(a.x, a.y, a.z);
      glVertex3f(b.x, b.y, b.z);
    }
  }
  glEnd();

  glLineWidth(1.35f);
  glColor4f(0.66f, 0.71f, 0.78f, 0.24f);
  glBegin(GL_LINES);
  for (float x = 0.0f; x <= kXMax + 1e-6f; x += kStepMajor) {
    const Vec3 a = cornerXy(x, kYMin);
    const Vec3 b = cornerXy(x, kYMax);
    if (finite3(a) && finite3(b)) {
      glVertex3f(a.x, a.y, a.z);
      glVertex3f(b.x, b.y, b.z);
    }
  }
  for (float y = 0.0f; y <= kYMax + 1e-6f; y += kStepMajor) {
    const Vec3 a = cornerXy(kXMin, y);
    const Vec3 b = cornerXy(kXMax, y);
    if (finite3(a) && finite3(b)) {
      glVertex3f(a.x, a.y, a.z);
      glVertex3f(b.x, b.y, b.z);
    }
  }
  glEnd();
}

void drawChromaticityGuide(const PlotRemapSpec& spec,
                           const ChromaticityGuideVisibility& vis,
                           const CameraState& cam,
                           int viewportHeight,
                           float fovyDegrees,
                           const HudTextRenderer* hudText) {
  drawChromaticityDiagramGridAndAxes(spec, vis.showDiagramGrid);
  const bool kirk2019 = spec.chromaticity.diagramSpace == WorkshopColor::ChromaticityDiagramSpace::Kirk2019Rg;

  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

  constexpr int kChromaticityPurpleFillSegments = 24;
  constexpr float kChromaticitySpectrumFillAlpha = 0.40f;
  constexpr float kChromaticitySpectrumFillRgbGain = 0.68f;
  constexpr float kChromaticityFillZBias = -0.004f;

  if (kirk2019) {
    const auto& lmsTab = WorkshopColor::cie2006LmsCmfs5nm();
    std::vector<std::pair<WorkshopColor::Vec2f, float>> rgSpectral;
    rgSpectral.reserve(lmsTab.size());
    for (std::size_t i = 0; i < lmsTab.size(); ++i) {
      const float wlNm = WorkshopColor::kCie2006LmsBaseNm + static_cast<float>(i) * WorkshopColor::kCie2006LmsStepNm;
      const WorkshopColor::Vec2f rg = WorkshopColor::lmsToKirkRg(lmsTab[i]);
      if (WorkshopColor::isFinite(rg)) rgSpectral.push_back({rg, wlNm});
    }
    if (rgSpectral.size() >= 2u) {
      const WorkshopColor::Vec2f rg400 = rgSpectral.front().first;
      const WorkshopColor::Vec2f rg700 = rgSpectral.back().first;
      const WorkshopColor::Vec2f rgD65 =
          WorkshopColor::xyzToKirkRg(WorkshopColor::xyToXyz({0.3127f, 0.3290f}, 1.0f));
      const Vec3 centerPos = mapKirkRgToViewer(spec, rgD65);
      const WorkshopColor::Vec3f centerRgb = WorkshopColor::okLabDctlDisplayFromXy({0.3127f, 0.3290f}, 1.0f);

      std::vector<std::pair<WorkshopColor::Vec2f, float>> spectralFill;
      forEachKirkSpectralRgSample(rgSpectral, [&](const WorkshopColor::Vec2f& rg, float wlNm) {
        spectralFill.push_back({rg, wlNm});
      });
      std::reverse(spectralFill.begin(), spectralFill.end());

      glEnable(GL_POLYGON_OFFSET_FILL);
      glPolygonOffset(1.0f, 2.0f);
      glBegin(GL_TRIANGLE_FAN);
      glColor4f(centerRgb.x * kChromaticitySpectrumFillRgbGain, centerRgb.y * kChromaticitySpectrumFillRgbGain,
                centerRgb.z * kChromaticitySpectrumFillRgbGain, kChromaticitySpectrumFillAlpha);
      glVertex3f(centerPos.x, centerPos.y, centerPos.z + kChromaticityFillZBias);
      for (const auto& sample : spectralFill) {
        const WorkshopColor::Vec3f cmf = WorkshopColor::cie1931CmfXyzInterpolated(sample.second);
        const WorkshopColor::Vec3f rgb = WorkshopColor::okLabDctlDisplayFromCmfXyz(cmf);
        const Vec3 pos = mapKirkRgToViewer(spec, sample.first);
        glColor4f(rgb.x * kChromaticitySpectrumFillRgbGain, rgb.y * kChromaticitySpectrumFillRgbGain,
                  rgb.z * kChromaticitySpectrumFillRgbGain, kChromaticitySpectrumFillAlpha);
        glVertex3f(pos.x, pos.y, pos.z + kChromaticityFillZBias);
      }
      for (int p = 1; p < kChromaticityPurpleFillSegments; ++p) {
        const float t = static_cast<float>(p) / static_cast<float>(kChromaticityPurpleFillSegments);
        const WorkshopColor::Vec2f rg{rg400.x + (rg700.x - rg400.x) * t, rg400.y + (rg700.y - rg400.y) * t};
        const WorkshopColor::Vec3f cmf380 = WorkshopColor::cie1931CmfXyzInterpolated(400.0f);
        const WorkshopColor::Vec3f cmf700 = WorkshopColor::cie1931CmfXyzInterpolated(700.0f);
        const WorkshopColor::Vec3f rgb = WorkshopColor::okLabDctlDisplayPurpleMixFromCmf(cmf380, cmf700, t);
        const Vec3 pos = mapKirkRgToViewer(spec, rg);
        glColor4f(rgb.x * kChromaticitySpectrumFillRgbGain, rgb.y * kChromaticitySpectrumFillRgbGain,
                  rgb.z * kChromaticitySpectrumFillRgbGain, kChromaticitySpectrumFillAlpha);
        glVertex3f(pos.x, pos.y, pos.z + kChromaticityFillZBias);
      }
      {
        const WorkshopColor::Vec3f cmfRed = WorkshopColor::cie1931CmfXyzInterpolated(700.0f);
        const WorkshopColor::Vec3f rgb = WorkshopColor::okLabDctlDisplayFromCmfXyz(cmfRed);
        const Vec3 pos = mapKirkRgToViewer(spec, rg700);
        glColor4f(rgb.x * kChromaticitySpectrumFillRgbGain, rgb.y * kChromaticitySpectrumFillRgbGain,
                  rgb.z * kChromaticitySpectrumFillRgbGain, kChromaticitySpectrumFillAlpha);
        glVertex3f(pos.x, pos.y, pos.z + kChromaticityFillZBias);
      }
      glEnd();
      glDisable(GL_POLYGON_OFFSET_FILL);

      constexpr float kChromaticitySpectrumLineRgbGain = 0.72f;
      constexpr float kChromaticitySpectrumLineAlpha = 0.68f;
      glEnable(GL_LINE_SMOOTH);
      glHint(GL_LINE_SMOOTH_HINT, GL_NICEST);
      glLineWidth(2.4f);
      glBegin(GL_LINE_STRIP);
      forEachKirkSpectralRgSample(rgSpectral, [&](const WorkshopColor::Vec2f& rg, float wlNm) {
        const Vec3 pos = mapKirkRgToViewer(spec, rg);
        const Vec3 color = wavelengthGuideColor(wlNm);
        glColor4f(color.x * kChromaticitySpectrumLineRgbGain, color.y * kChromaticitySpectrumLineRgbGain,
                  color.z * kChromaticitySpectrumLineRgbGain, kChromaticitySpectrumLineAlpha);
        glVertex3f(pos.x, pos.y, pos.z);
      });
      glEnd();
      glDisable(GL_LINE_SMOOTH);

      glLineWidth(2.4f);
      glColor4f(0.90f, 0.68f, 0.96f, 0.52f);
      glBegin(GL_LINE_STRIP);
      for (int p = 0; p <= kChromaticityPurpleFillSegments; ++p) {
        const float t = static_cast<float>(p) / static_cast<float>(kChromaticityPurpleFillSegments);
        const WorkshopColor::Vec2f rg{rg400.x + (rg700.x - rg400.x) * t, rg400.y + (rg700.y - rg400.y) * t};
        const Vec3 pos = mapKirkRgToViewer(spec, rg);
        glVertex3f(pos.x, pos.y, pos.z);
      }
      glEnd();
    }

    if (vis.showInputTriangle) {
      glLineWidth(2.3f);
      drawChromaticityTriangle(spec, spec.chromaticity.inputPrimaries, 0.96f, 0.96f, 0.98f, 0.56f);
    }
    return;
  }

  const auto& locus = WorkshopColor::cie1931XyzCmfs5nm();
  size_t locusLast = locus.size() - 1;
  if (locusLast > 0) {
    const WorkshopColor::Vec3f& first = locus.front();
    const WorkshopColor::Vec3f& last = locus.back();
    const bool wrapped = std::fabs(first.x - last.x) < 1e-6f &&
                         std::fabs(first.y - last.y) < 1e-6f &&
                         std::fabs(first.z - last.z) < 1e-6f;
    if (wrapped) locusLast -= 1;
  }

  std::vector<WorkshopColor::Vec2f> xyLocus;
  xyLocus.reserve(locusLast + 1u);
  for (size_t i = 0; i <= locusLast; ++i) {
    xyLocus.push_back(WorkshopColor::xyzToXy(locus[i], spec.chromaticityWhite));
  }
  const size_t nXy = xyLocus.size();

  if (nXy >= 2u) {
    const WorkshopColor::Vec3f cmf380 = WorkshopColor::cie1931CmfXyzInterpolated(kCie1931CmfsBaseNm);
    const WorkshopColor::Vec3f cmf780 = WorkshopColor::cie1931CmfXyzInterpolated(
        kCie1931CmfsBaseNm + static_cast<float>(locusLast) * kCie1931CmfsStepNm);
    const Vec3 centerPos = mapChromaticityCoordsToViewer(spec, spec.chromaticityWhite, 0.0f);
    const WorkshopColor::Vec3f centerRgb =
        WorkshopColor::okLabDctlDisplayFromXy(spec.chromaticityWhite, 1.0f);

    // fan winding order is picky, reverse locus or you get a gap at violet
    std::vector<std::pair<WorkshopColor::Vec2f, float>> spectralFill;
    forEachChromaticitySpectralSample(xyLocus, nXy, [&](const WorkshopColor::Vec2f& xy, float wlNm) {
      spectralFill.push_back({xy, wlNm});
    });
    std::reverse(spectralFill.begin(), spectralFill.end());

    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.0f, 2.0f);
    glBegin(GL_TRIANGLE_FAN);
    glColor4f(centerRgb.x * kChromaticitySpectrumFillRgbGain, centerRgb.y * kChromaticitySpectrumFillRgbGain,
              centerRgb.z * kChromaticitySpectrumFillRgbGain, kChromaticitySpectrumFillAlpha);
    glVertex3f(centerPos.x, centerPos.y, centerPos.z + kChromaticityFillZBias);
    for (const auto& sample : spectralFill) {
      const WorkshopColor::Vec3f cmf = WorkshopColor::cie1931CmfXyzInterpolated(sample.second);
      const WorkshopColor::Vec3f rgb = WorkshopColor::okLabDctlDisplayFromCmfXyz(cmf);
      const Vec3 pos = mapChromaticityCoordsToViewer(spec, sample.first, 0.0f);
      glColor4f(rgb.x * kChromaticitySpectrumFillRgbGain, rgb.y * kChromaticitySpectrumFillRgbGain,
                rgb.z * kChromaticitySpectrumFillRgbGain, kChromaticitySpectrumFillAlpha);
      glVertex3f(pos.x, pos.y, pos.z + kChromaticityFillZBias);
    }
    for (int p = 1; p < kChromaticityPurpleFillSegments; ++p) {
      const float t = static_cast<float>(p) / static_cast<float>(kChromaticityPurpleFillSegments);
      const WorkshopColor::Vec2f xy{xyLocus.front().x + (xyLocus.back().x - xyLocus.front().x) * t,
                                    xyLocus.front().y + (xyLocus.back().y - xyLocus.front().y) * t};
      const WorkshopColor::Vec3f rgb =
          WorkshopColor::okLabDctlDisplayPurpleMixFromCmf(cmf380, cmf780, t);
      const Vec3 pos = mapChromaticityCoordsToViewer(spec, xy, 0.0f);
      glColor4f(rgb.x * kChromaticitySpectrumFillRgbGain, rgb.y * kChromaticitySpectrumFillRgbGain,
                rgb.z * kChromaticitySpectrumFillRgbGain, kChromaticitySpectrumFillAlpha);
      glVertex3f(pos.x, pos.y, pos.z + kChromaticityFillZBias);
    }



    {
      const WorkshopColor::Vec2f xyRed = xyLocus.back();
      const float wlRedNm =
          kCie1931CmfsBaseNm + static_cast<float>(locusLast) * kCie1931CmfsStepNm;
      const WorkshopColor::Vec3f cmfRed = WorkshopColor::cie1931CmfXyzInterpolated(wlRedNm);
      const WorkshopColor::Vec3f rgb = WorkshopColor::okLabDctlDisplayFromCmfXyz(cmfRed);
      const Vec3 pos = mapChromaticityCoordsToViewer(spec, xyRed, 0.0f);
      glColor4f(rgb.x * kChromaticitySpectrumFillRgbGain, rgb.y * kChromaticitySpectrumFillRgbGain,
                rgb.z * kChromaticitySpectrumFillRgbGain, kChromaticitySpectrumFillAlpha);
      glVertex3f(pos.x, pos.y, pos.z + kChromaticityFillZBias);
    }
    glEnd();
    glDisable(GL_POLYGON_OFFSET_FILL);
  }

  if (nXy >= 2u) {
    constexpr float kChromaticitySpectrumLineRgbGain = 0.72f;
    constexpr float kChromaticitySpectrumLineAlpha = 0.68f;
    glEnable(GL_LINE_SMOOTH);
    glHint(GL_LINE_SMOOTH_HINT, GL_NICEST);
    glLineWidth(2.4f);
    glBegin(GL_LINE_STRIP);
    forEachChromaticitySpectralSample(xyLocus, nXy, [&](const WorkshopColor::Vec2f& xy, float wlNm) {
      const Vec3 pos = mapChromaticityCoordsToViewer(spec, xy, 0.0f);
      const Vec3 color = wavelengthGuideColor(wlNm);
      glColor4f(color.x * kChromaticitySpectrumLineRgbGain, color.y * kChromaticitySpectrumLineRgbGain,
                color.z * kChromaticitySpectrumLineRgbGain, kChromaticitySpectrumLineAlpha);
      glVertex3f(pos.x, pos.y, pos.z);
    });
    glEnd();
    glDisable(GL_LINE_SMOOTH);


    glLineWidth(2.4f);
    glColor4f(0.90f, 0.68f, 0.96f, 0.52f);
    glBegin(GL_LINE_STRIP);
    for (int p = 0; p <= kChromaticityPurpleFillSegments; ++p) {
      const float t = static_cast<float>(p) / static_cast<float>(kChromaticityPurpleFillSegments);
      const WorkshopColor::Vec2f xy{xyLocus.front().x + (xyLocus.back().x - xyLocus.front().x) * t,
                                    xyLocus.front().y + (xyLocus.back().y - xyLocus.front().y) * t};
      const Vec3 pos = mapChromaticityCoordsToViewer(spec, xy, 0.0f);
      glVertex3f(pos.x, pos.y, pos.z);
    }
    glEnd();
  }

  if (vis.showInputTriangle) {
    glLineWidth(2.3f);
    drawChromaticityTriangle(spec, spec.chromaticity.inputPrimaries, 0.96f, 0.96f, 0.98f, 0.56f);
  }
}


void drawChromaticityGuideOverPointCloud(const PlotRemapSpec& spec,
                                         const ChromaticityGuideVisibility& vis,
                                         const CameraState& cam,
                                         int viewportHeight,
                                         float fovyDegrees,
                                         const HudTextRenderer* hudText) {
  const bool wantPlanckian = vis.planckianLocus;
  const bool wantRefTri = vis.showReferenceTriangle && spec.chromaticity.overlayEnabled;
  const bool wantWavelengthLabels = vis.showWavelengthLabels;
  if (!wantPlanckian && !wantRefTri && !wantWavelengthLabels) return;

  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glDisable(GL_DEPTH_TEST);
  glDepthMask(GL_FALSE);
  if (wantPlanckian) {
    drawChromaticityBlackBodyGuide(spec, cam, viewportHeight, fovyDegrees, hudText);
    drawChromaticityWhitePoint(spec, cam, viewportHeight, fovyDegrees);
  }
  if (wantRefTri) {
    glLineWidth(2.3f);
    drawChromaticityTriangle(spec, spec.chromaticity.overlayPrimaries, 1.0f, 0.78f, 0.42f, 0.78f);
  }
  if (wantWavelengthLabels && hudText && hudText->available) {
    drawChromaticityWavelengthLabels(spec, cam, viewportHeight, fovyDegrees, *hudText);
  }
  glDepthMask(GL_TRUE);
  glEnable(GL_DEPTH_TEST);
}

void drawOrientationLockIndicator(int width, int height, int axisLock, float pulse, float yOffset) {
  if (axisLock == 0 || width <= 0 || height <= 0) return;
  const float cx = static_cast<float>(width) - 34.0f;
  const float cy = yOffset;
  const float arm = 12.0f + 1.8f * pulse;
  const float faintAlpha = 0.18f;
  const float activeAlpha = 0.82f + 0.18f * pulse;
  const float activeWidth = 1.75f + 0.95f * pulse;

  glMatrixMode(GL_PROJECTION);
  glPushMatrix();
  glLoadIdentity();
  glOrtho(0.0, static_cast<double>(width), 0.0, static_cast<double>(height), -1.0, 1.0);
  glMatrixMode(GL_MODELVIEW);
  glPushMatrix();
  glLoadIdentity();

  glDisable(GL_DEPTH_TEST);
  glDisable(GL_BLEND);

  glLineWidth(1.0f);
  glBegin(GL_LINES);
  glColor4f(1.0f, 1.0f, 1.0f, axisLock == 1 ? faintAlpha : activeAlpha);
  glVertex2f(cx, cy - arm);
  glVertex2f(cx, cy + arm);
  glColor4f(1.0f, 1.0f, 1.0f, axisLock == 2 ? faintAlpha : activeAlpha);
  glVertex2f(cx - arm, cy);
  glVertex2f(cx + arm, cy);
  glEnd();

  glLineWidth(activeWidth);
  glBegin(GL_LINES);
  glColor4f(0.92f, 0.96f, 1.0f, activeAlpha);
  if (axisLock == 1) {
    glVertex2f(cx - arm, cy);
    glVertex2f(cx + arm, cy);
  } else {
    glVertex2f(cx, cy - arm);
    glVertex2f(cx, cy + arm);
  }
  glEnd();

  glEnable(GL_BLEND);
  glEnable(GL_DEPTH_TEST);

  glPopMatrix();
  glMatrixMode(GL_PROJECTION);
  glPopMatrix();
  glMatrixMode(GL_MODELVIEW);
}

void drawModifierSymbolIndicator(int width, int height, char symbol, float xOffset, float yOffset, float alpha) {
  if (width <= 0 || height <= 0 || alpha <= 0.0f) return;
  const float cx = static_cast<float>(width) - xOffset;
  const float cy = yOffset;

  glMatrixMode(GL_PROJECTION);
  glPushMatrix();
  glLoadIdentity();
  glOrtho(0.0, static_cast<double>(width), 0.0, static_cast<double>(height), -1.0, 1.0);
  glMatrixMode(GL_MODELVIEW);
  glPushMatrix();
  glLoadIdentity();

  glDisable(GL_DEPTH_TEST);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

  if (symbol == 'P') {
    const int segments = 28;
    const float radius = 7.2f;
    glLineWidth(1.4f);
    glColor4f(0.96f, 0.98f, 1.0f, 0.82f * alpha);
    glBegin(GL_LINE_LOOP);
    for (int i = 0; i < segments; ++i) {
      const float t = static_cast<float>(i) / static_cast<float>(segments);
      const float a = t * 6.28318530717958647692f;
      glVertex2f(cx + std::cos(a) * radius, cy + std::sin(a) * radius);
    }
    glEnd();
    glPointSize(4.0f);
    glBegin(GL_POINTS);
    glColor4f(0.96f, 0.98f, 1.0f, 0.95f * alpha);
    glVertex2f(cx, cy);
    glEnd();
  } else if (symbol == 'S') {
    const float halfWidth = 8.5f;
    const float amp = 1.7f;
    const int steps = 18;
    glLineWidth(1.6f);
    for (int row = 0; row < 2; ++row) {
      const float baseline = cy + (row == 0 ? 2.6f : -2.6f);
      glBegin(GL_LINE_STRIP);
      glColor4f(0.96f, 0.98f, 1.0f, (row == 0 ? 0.88f : 0.72f) * alpha);
      for (int i = 0; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        const float x = -halfWidth + t * (halfWidth * 2.0f);
        const float y = baseline + std::sin(t * 6.28318530717958647692f) * amp;
        glVertex2f(cx + x, y);
      }
      glEnd();
    }
  }

  glEnable(GL_DEPTH_TEST);
  glPopMatrix();
  glMatrixMode(GL_PROJECTION);
  glPopMatrix();
  glMatrixMode(GL_MODELVIEW);
}

void drawSlowModifierIndicator(int width,
                               int height,
                               float xOffset,
                               float yOffset,
                               float alpha,
                               const HudTextRenderer* textRenderer) {
  if (width <= 0 || height <= 0 || alpha <= 0.0f) return;
  const float cx = static_cast<float>(width) - xOffset;
  const float cy = yOffset;

  glMatrixMode(GL_PROJECTION);
  glPushMatrix();
  glLoadIdentity();
  glOrtho(0.0, static_cast<double>(width), 0.0, static_cast<double>(height), -1.0, 1.0);
  glMatrixMode(GL_MODELVIEW);
  glPushMatrix();
  glLoadIdentity();

  glDisable(GL_DEPTH_TEST);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

  if (textRenderer && textRenderer->available) {
    const std::string symbol = u8"\u2026";
    const float scale = 0.95f;
    const float sc = hudEffectiveTextScale(*textRenderer, scale);
    const float textWidth = WorkshopText::measureTextWidth(textRenderer->atlas, symbol, sc);
    if (textWidth > 0.5f) {
      const float ascent = static_cast<float>(std::max(1, textRenderer->atlas.ascent));
      const float descent = static_cast<float>(std::max(0, textRenderer->atlas.descent));
      const float baselineY = std::round(cy - ((ascent - descent) * sc * 0.5f));
      std::vector<WorkshopText::TextQuadVertex> quads;
      WorkshopText::appendTextQuads(textRenderer->atlas,
                                    symbol,
                                    std::round(cx - textWidth * 0.5f),
                                    baselineY,
                                    sc,
                                    &quads);
      if (!quads.empty()) {
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, textRenderer->texture);
        glBegin(GL_TRIANGLES);
        glColor4f(0.96f, 0.98f, 1.0f, alpha);
        for (const auto& v : quads) {
          glTexCoord2f(v.u, v.v);
          glVertex2f(v.x, v.y);
        }
        glEnd();
        glBindTexture(GL_TEXTURE_2D, 0);
        glDisable(GL_TEXTURE_2D);
        glEnable(GL_DEPTH_TEST);
        glPopMatrix();
        glMatrixMode(GL_PROJECTION);
        glPopMatrix();
        glMatrixMode(GL_MODELVIEW);
        return;
      }
    }
  }

  glPointSize(3.0f);
  glBegin(GL_POINTS);
  glColor4f(0.96f, 0.98f, 1.0f, 0.92f * alpha);
  glVertex2f(cx - 4.6f, cy);
  glVertex2f(cx, cy);
  glVertex2f(cx + 4.6f, cy);
  glEnd();

  glEnable(GL_DEPTH_TEST);
  glPopMatrix();
  glMatrixMode(GL_PROJECTION);
  glPopMatrix();
  glMatrixMode(GL_MODELVIEW);
}

void drawRollDirectionIndicator(int width,
                                int height,
                                int direction,
                                float pulse,
                                float yOffset,
                                const HudTextRenderer* symbolText,
                                const HudTextRenderer* hudText) {
  if (width <= 0 || height <= 0 || direction == 0) return;
  const float cx = static_cast<float>(width) - 34.0f;
  const float cy = yOffset;
  const float radius = 7.6f + 1.0f * pulse;
  const float alpha = 0.60f + 0.34f * pulse;
  const int steps = 34;



  const float tailAngle = 1.57079632679f;
  const float startAngle = direction > 0 ? tailAngle + 0.78f : tailAngle - 0.78f;
  const float endAngle = direction > 0 ? tailAngle - 5.05f : tailAngle + 5.05f;
  const float headAngle = endAngle;
  const float headLen = 4.4f + 0.6f * pulse;
  const float tailLen = 3.8f + 0.4f * pulse;

  glMatrixMode(GL_PROJECTION);
  glPushMatrix();
  glLoadIdentity();
  glOrtho(0.0, static_cast<double>(width), 0.0, static_cast<double>(height), -1.0, 1.0);
  glMatrixMode(GL_MODELVIEW);
  glPushMatrix();
  glLoadIdentity();

  glDisable(GL_DEPTH_TEST);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

  const HudTextRenderer* textRenderer =
      (symbolText && symbolText->available) ? symbolText : ((hudText && hudText->available) ? hudText : nullptr);
  if (textRenderer && textRenderer->available) {
    const std::string symbol = direction > 0 ? u8"\u21BB" : u8"\u21BA";
    const float scale = 1.0f;
    const float sc = hudEffectiveTextScale(*textRenderer, scale);
    const float textWidth = WorkshopText::measureTextWidth(textRenderer->atlas, symbol, sc);
    if (textWidth > 0.5f) {
      const float baselineY = std::round(cy - 8.0f);
      std::vector<WorkshopText::TextQuadVertex> quads;
      WorkshopText::appendTextQuads(textRenderer->atlas, symbol, std::round(cx - textWidth * 0.5f), baselineY, sc, &quads);
      if (!quads.empty()) {
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, textRenderer->texture);
        glBegin(GL_TRIANGLES);
        glColor4f(0.96f, 0.98f, 1.0f, alpha);
        for (const auto& v : quads) {
          glTexCoord2f(v.u, v.v);
          glVertex2f(v.x, v.y);
        }
        glEnd();
        glBindTexture(GL_TEXTURE_2D, 0);
        glDisable(GL_TEXTURE_2D);
        glEnable(GL_DEPTH_TEST);
        glPopMatrix();
        glMatrixMode(GL_PROJECTION);
        glPopMatrix();
        glMatrixMode(GL_MODELVIEW);
        return;
      }
    }
  }

  glLineWidth(1.7f + 0.4f * pulse);
  glColor4f(0.96f, 0.98f, 1.0f, alpha);
  glBegin(GL_LINE_STRIP);
  for (int i = 0; i <= steps; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(steps);
    const float a = startAngle + (endAngle - startAngle) * t;
    glVertex2f(cx + std::cos(a) * radius, cy + std::sin(a) * radius);
  }
  glEnd();


  glBegin(GL_LINES);
  glVertex2f(cx, cy + radius + tailLen);
  glVertex2f(cx, cy + radius - 1.6f);
  glEnd();

  const float hx = cx + std::cos(headAngle) * radius;
  const float hy = cy + std::sin(headAngle) * radius;
  const float tangentX = direction > 0 ? -std::sin(headAngle) : std::sin(headAngle);
  const float tangentY = direction > 0 ?  std::cos(headAngle) : -std::cos(headAngle);
  glBegin(GL_LINES);
  glVertex2f(hx, hy);
  glVertex2f(hx - tangentX * headLen - std::cos(headAngle) * 2.2f,
             hy - tangentY * headLen - std::sin(headAngle) * 2.2f);
  glVertex2f(hx, hy);
  glVertex2f(hx + tangentX * headLen - std::cos(headAngle) * 2.2f,
             hy + tangentY * headLen - std::sin(headAngle) * 2.2f);
  glEnd();

  glEnable(GL_DEPTH_TEST);
  glPopMatrix();
  glMatrixMode(GL_PROJECTION);
  glPopMatrix();
  glMatrixMode(GL_MODELVIEW);
}

void drawGuideForPlotMode(const ResolvedPayload& payload,
                          const CameraState& cam,
                          int viewportHeight,
                          float fovyDegrees,
                          const HudTextRenderer* hudText,
                          const ChromaticityGuideVisibility* chromaticityVisibility,
                          int viewerChromaticityDiagram) {
  ChromaticityGuideVisibility vis{};
  if (chromaticityVisibility) {
    vis = *chromaticityVisibility;
  }
  const PlotRemapSpec spec = makePlotRemapSpecWithChromaticityDiagram(payload, viewerChromaticityDiagram);
  drawChromaticityGuide(spec, vis, cam, viewportHeight, fovyDegrees, hudText);
}

}

