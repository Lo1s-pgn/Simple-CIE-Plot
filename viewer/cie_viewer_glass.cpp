#include "cie_viewer_glass.h"

#include <algorithm>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <vector>

#if defined(__APPLE__)
#include <OpenGL/gl.h>
#else
#include <GL/gl.h>
#endif

static bool s_sidebarCollapsed = false;

int cieSidebarWidthInFramebufferPixels(GLFWwindow* window, int framebufferWidth) {
  int winW = 1;
  glfwGetWindowSize(window, &winW, nullptr);
  const float scaleX = (winW > 0) ? (static_cast<float>(framebufferWidth) / static_cast<float>(winW)) : 1.0f;
  const float logical =
      static_cast<float>(s_sidebarCollapsed ? kCieSidebarCollapsedWidth : kCieSidebarWidth);
  return std::max(1, static_cast<int>(std::lround(logical * scaleX)));
}



static GLuint g_cieGlassTex = 0;
static std::vector<uint8_t> g_cieGlassRead;
static std::vector<uint8_t> g_cieGlassSmall;
static std::vector<float> g_cieGlassFloatA;
static std::vector<float> g_cieGlassFloatB;

static void cieVanVlietCoeffsFromSigma(float sigma, float filter[4]) {
  const double m0 = 1.16680, m1 = 1.10783, m2 = 1.40586;
  const double m1sq = m1 * m1, m2sq = m2 * m2;
  double nnsigma = static_cast<double>(sigma < 0.1f ? 0.1f : sigma);
  double q =
      (nnsigma < 3.556) ? (-0.2568 + 0.5784 * nnsigma + 0.0561 * nnsigma * nnsigma)
                        : (2.5091 + 0.9804 * (nnsigma - 3.556));
  double qsq = q * q;
  double scale = (m0 + q) * (m1sq + m2sq + 2 * m1 * q + qsq);
  double b1 = -q * (2 * m0 * m1 + m1sq + m2sq + (2 * m0 + 4 * m1) * q + 3 * qsq) / scale;
  double b2 = qsq * (m0 + 2 * m1 + 3 * q) / scale;
  double b3 = -qsq * q / scale;
  double B = (m0 * (m1sq + m2sq)) / scale;
  filter[0] = static_cast<float>(B);
  filter[1] = static_cast<float>(-b1);
  filter[2] = static_cast<float>(-b2);
  filter[3] = static_cast<float>(-b3);
}

static void cieFillVanVlietCoeffsFromRadius(int radius, float coeffs[4]) {
  const float sigma = (radius < 1 ? 1.0f : static_cast<float>(radius)) / 2.4f;
  cieVanVlietCoeffsFromSigma(sigma, coeffs);
}

static void cieVanVlietHorizontal(int W, int H, const float* p_Input, float* p_Output, float B, float f1, float f2,
                                  float f3) {
  const int WARM = 128;
  for (int y = 0; y < H; ++y) {
    const int base = y * W * 4;
    float er = std::max(0.0f, p_Input[base + 0]);
    float eg = std::max(0.0f, p_Input[base + 1]);
    float eb = std::max(0.0f, p_Input[base + 2]);
    float s0r = er, s0g = eg, s0b = eb;
    float s1r = er, s1g = eg, s1b = eb;
    float s2r = er, s2g = eg, s2b = eb;
    const int fwW = (W > 1) ? std::min(WARM, W - 1) : 0;
    for (int k = fwW; k >= 1; --k) {
      const int mi = base + std::min(k, W - 1) * 4;
      const float wvr = p_Input[mi + 0], wvg = p_Input[mi + 1], wvb = p_Input[mi + 2];
      float wor = B * wvr + f1 * s0r + f2 * s1r + f3 * s2r;
      float wog = B * wvg + f1 * s0g + f2 * s1g + f3 * s2g;
      float wob = B * wvb + f1 * s0b + f2 * s1b + f3 * s2b;
      wor = std::max(wor, 0.0f);
      wog = std::max(wog, 0.0f);
      wob = std::max(wob, 0.0f);
      s2r = s1r;
      s2g = s1g;
      s2b = s1b;
      s1r = s0r;
      s1g = s0g;
      s1b = s0b;
      s0r = wor;
      s0g = wog;
      s0b = wob;
    }
    for (int x = 0; x < W; ++x) {
      const int idx = base + x * 4;
      const float inr = p_Input[idx + 0], ing = p_Input[idx + 1], inb = p_Input[idx + 2];
      float outr = B * inr + f1 * s0r + f2 * s1r + f3 * s2r;
      float outg = B * ing + f1 * s0g + f2 * s1g + f3 * s2g;
      float outb = B * inb + f1 * s0b + f2 * s1b + f3 * s2b;
      outr = std::max(outr, 0.0f);
      outg = std::max(outg, 0.0f);
      outb = std::max(outb, 0.0f);
      p_Output[idx + 0] = outr;
      p_Output[idx + 1] = outg;
      p_Output[idx + 2] = outb;
      p_Output[idx + 3] = 1.0f;
      s2r = s1r;
      s2g = s1g;
      s2b = s1b;
      s1r = s0r;
      s1g = s0g;
      s1b = s0b;
      s0r = outr;
      s0g = outg;
      s0b = outb;
    }
    const int br = base + (W - 1) * 4;
    float edger = std::max(0.0f, p_Output[br + 0]);
    float edgeg = std::max(0.0f, p_Output[br + 1]);
    float edgeb = std::max(0.0f, p_Output[br + 2]);
    s0r = edger;
    s0g = edgeg;
    s0b = edgeb;
    s1r = edger;
    s1g = edgeg;
    s1b = edgeb;
    s2r = edger;
    s2g = edgeg;
    s2b = edgeb;
    const int bwW = (W > 1) ? std::min(WARM, W - 1) : 0;
    for (int k = bwW; k >= 1; --k) {
      const int mi = base + std::max(0, W - k) * 4;
      const float wvr = p_Output[mi + 0], wvg = p_Output[mi + 1], wvb = p_Output[mi + 2];
      float wor = B * wvr + f1 * s0r + f2 * s1r + f3 * s2r;
      float wog = B * wvg + f1 * s0g + f2 * s1g + f3 * s2g;
      float wob = B * wvb + f1 * s0b + f2 * s1b + f3 * s2b;
      wor = std::max(wor, 0.0f);
      wog = std::max(wog, 0.0f);
      wob = std::max(wob, 0.0f);
      s2r = s1r;
      s2g = s1g;
      s2b = s1b;
      s1r = s0r;
      s1g = s0g;
      s1b = s0b;
      s0r = wor;
      s0g = wog;
      s0b = wob;
    }
    for (int x = W - 1; x >= 0; --x) {
      const int idx = base + x * 4;
      const float cur = p_Output[idx + 0], cug = p_Output[idx + 1], cub = p_Output[idx + 2];
      float outr = B * cur + f1 * s0r + f2 * s1r + f3 * s2r;
      float outg = B * cug + f1 * s0g + f2 * s1g + f3 * s2g;
      float outb = B * cub + f1 * s0b + f2 * s1b + f3 * s2b;
      outr = std::max(outr, 0.0f);
      outg = std::max(outg, 0.0f);
      outb = std::max(outb, 0.0f);
      p_Output[idx + 0] = outr;
      p_Output[idx + 1] = outg;
      p_Output[idx + 2] = outb;
      s2r = s1r;
      s2g = s1g;
      s2b = s1b;
      s1r = s0r;
      s1g = s0g;
      s1b = s0b;
      s0r = outr;
      s0g = outg;
      s0b = outb;
    }
  }
}

static void cieVanVlietVertical(int W, int H, const float* p_Input, float* p_Output, float B, float f1, float f2,
                                float f3) {
  const int WARM = 128;
  for (int x = 0; x < W; ++x) {
    float er = std::max(0.0f, p_Input[x * 4 + 0]);
    float eg = std::max(0.0f, p_Input[x * 4 + 1]);
    float eb = std::max(0.0f, p_Input[x * 4 + 2]);
    float s0r = er, s0g = eg, s0b = eb;
    float s1r = er, s1g = eg, s1b = eb;
    float s2r = er, s2g = eg, s2b = eb;
    const int fwW = (H > 1) ? std::min(WARM, H - 1) : 0;
    for (int k = fwW; k >= 1; --k) {
      const int mi = (std::min(k, H - 1) * W + x) * 4;
      const float wvr = p_Input[mi + 0], wvg = p_Input[mi + 1], wvb = p_Input[mi + 2];
      float wor = B * wvr + f1 * s0r + f2 * s1r + f3 * s2r;
      float wog = B * wvg + f1 * s0g + f2 * s1g + f3 * s2g;
      float wob = B * wvb + f1 * s0b + f2 * s1b + f3 * s2b;
      wor = std::max(wor, 0.0f);
      wog = std::max(wog, 0.0f);
      wob = std::max(wob, 0.0f);
      s2r = s1r;
      s2g = s1g;
      s2b = s1b;
      s1r = s0r;
      s1g = s0g;
      s1b = s0b;
      s0r = wor;
      s0g = wog;
      s0b = wob;
    }
    for (int y = 0; y < H; ++y) {
      const int idx = (y * W + x) * 4;
      const float inr = p_Input[idx + 0], ing = p_Input[idx + 1], inb = p_Input[idx + 2];
      float outr = B * inr + f1 * s0r + f2 * s1r + f3 * s2r;
      float outg = B * ing + f1 * s0g + f2 * s1g + f3 * s2g;
      float outb = B * inb + f1 * s0b + f2 * s1b + f3 * s2b;
      outr = std::max(outr, 0.0f);
      outg = std::max(outg, 0.0f);
      outb = std::max(outb, 0.0f);
      p_Output[idx + 0] = outr;
      p_Output[idx + 1] = outg;
      p_Output[idx + 2] = outb;
      p_Output[idx + 3] = 1.0f;
      s2r = s1r;
      s2g = s1g;
      s2b = s1b;
      s1r = s0r;
      s1g = s0g;
      s1b = s0b;
      s0r = outr;
      s0g = outg;
      s0b = outb;
    }
    const int lastIdx = ((H - 1) * W + x) * 4;
    float edger = std::max(0.0f, p_Output[lastIdx + 0]);
    float edgeg = std::max(0.0f, p_Output[lastIdx + 1]);
    float edgeb = std::max(0.0f, p_Output[lastIdx + 2]);
    s0r = edger;
    s0g = edgeg;
    s0b = edgeb;
    s1r = edger;
    s1g = edgeg;
    s1b = edgeb;
    s2r = edger;
    s2g = edgeg;
    s2b = edgeb;
    const int bwW = (H > 1) ? std::min(WARM, H - 1) : 0;
    for (int k = bwW; k >= 1; --k) {
      const int mi = (std::max(0, H - k) * W + x) * 4;
      const float wvr = p_Output[mi + 0], wvg = p_Output[mi + 1], wvb = p_Output[mi + 2];
      float wor = B * wvr + f1 * s0r + f2 * s1r + f3 * s2r;
      float wog = B * wvg + f1 * s0g + f2 * s1g + f3 * s2g;
      float wob = B * wvb + f1 * s0b + f2 * s1b + f3 * s2b;
      wor = std::max(wor, 0.0f);
      wog = std::max(wog, 0.0f);
      wob = std::max(wob, 0.0f);
      s2r = s1r;
      s2g = s1g;
      s2b = s1b;
      s1r = s0r;
      s1g = s0g;
      s1b = s0b;
      s0r = wor;
      s0g = wog;
      s0b = wob;
    }
    for (int y = H - 1; y >= 0; --y) {
      const int idx = (y * W + x) * 4;
      const float cur = p_Output[idx + 0], cug = p_Output[idx + 1], cub = p_Output[idx + 2];
      float outr = B * cur + f1 * s0r + f2 * s1r + f3 * s2r;
      float outg = B * cug + f1 * s0g + f2 * s1g + f3 * s2g;
      float outb = B * cub + f1 * s0b + f2 * s1b + f3 * s2b;
      outr = std::max(outr, 0.0f);
      outg = std::max(outg, 0.0f);
      outb = std::max(outb, 0.0f);
      p_Output[idx + 0] = outr;
      p_Output[idx + 1] = outg;
      p_Output[idx + 2] = outb;
      s2r = s1r;
      s2g = s1g;
      s2b = s1b;
      s1r = s0r;
      s1g = s0g;
      s1b = s0b;
      s0r = outr;
      s0g = outg;
      s0b = outb;
    }
  }
}

void cieGlassReleaseGl() {
  if (g_cieGlassTex != 0) {
    glDeleteTextures(1, &g_cieGlassTex);
    g_cieGlassTex = 0;
  }
  g_cieGlassRead.clear();
  g_cieGlassSmall.clear();
  g_cieGlassFloatA.clear();
  g_cieGlassFloatB.clear();
}

static void cieDownsampleRgbaBox(const uint8_t* src, int sw, int sh, int dw, int dh, uint8_t* dst) {
  for (int y = 0; y < dh; ++y) {
    const int sy0 = y * sh / dh;
    const int sy1 = (y + 1) * sh / dh;
    for (int x = 0; x < dw; ++x) {
      const int sx0 = x * sw / dw;
      const int sx1 = (x + 1) * sw / dw;
      int acc[4] = {0, 0, 0, 0};
      int cnt = 0;
      for (int sy = sy0; sy < sy1; ++sy) {
        for (int sx = sx0; sx < sx1; ++sx) {
          const int si = (sy * sw + sx) * 4;
          acc[0] += static_cast<int>(src[si + 0]);
          acc[1] += static_cast<int>(src[si + 1]);
          acc[2] += static_cast<int>(src[si + 2]);
          acc[3] += static_cast<int>(src[si + 3]);
          ++cnt;
        }
      }
      if (cnt < 1) cnt = 1;
      const int di = (y * dw + x) * 4;
      dst[di + 0] = static_cast<uint8_t>(acc[0] / cnt);
      dst[di + 1] = static_cast<uint8_t>(acc[1] / cnt);
      dst[di + 2] = static_cast<uint8_t>(acc[2] / cnt);
      dst[di + 3] = static_cast<uint8_t>(acc[3] / cnt);
    }
  }
}


static constexpr int kCieGlassRulerLeftMarginPx = 124;
static constexpr int kCieGlassRulerBottomMarginPx = 100;

struct CieGlassBlurPending {
  std::vector<uint8_t> rgba;
  int texW = 0;
  int texH = 0;
  int dstX0 = 0;
  int dstY0 = 0;
  int dstW = 0;
  int dstH = 0;
  float texU0 = 0.0f;
  float texV0 = 0.0f;
  float texU1 = 1.0f;
  float texV1 = 1.0f;
  bool hasSecondQuad = false;
  int dstX1 = 0;
  int dstY1 = 0;
  int dstW1 = 0;
  int dstH1 = 0;
  float texU0b = 0.0f;
  float texV0b = 0.0f;
  float texU1b = 1.0f;
  float texV1b = 1.0f;
  bool verticalEdgeHighlight = false;
};

static CieGlassBlurPending g_cieGlassBlurPending[3];
static int g_cieGlassBlurPendingCount = 0;


static void cieGlassDownsampleAndBlurCpu(int rw, int rh, int* outBw, int* outBh) {
  constexpr int kMaxBlurDim = 420;
  int bw = rw;
  int bh = rh;
  while (bw > kMaxBlurDim || bh > kMaxBlurDim) {
    bw = std::max(4, bw / 2);
    bh = std::max(4, bh / 2);
  }
  bw = std::max(4, bw);
  bh = std::max(4, bh);
  *outBw = bw;
  *outBh = bh;
  if (bw != rw || bh != rh) {
    g_cieGlassSmall.resize(static_cast<size_t>(bw) * static_cast<size_t>(bh) * 4u);
    cieDownsampleRgbaBox(g_cieGlassRead.data(), rw, rh, bw, bh, g_cieGlassSmall.data());
  } else {
    g_cieGlassSmall = g_cieGlassRead;
  }

  const size_t fcount = static_cast<size_t>(bw) * static_cast<size_t>(bh) * 4u;
  g_cieGlassFloatA.resize(fcount);
  g_cieGlassFloatB.resize(fcount);
  for (size_t i = 0; i < fcount; i += 4u) {
    g_cieGlassFloatA[i + 0] = static_cast<float>(g_cieGlassSmall[i + 0]) * (1.0f / 255.0f);
    g_cieGlassFloatA[i + 1] = static_cast<float>(g_cieGlassSmall[i + 1]) * (1.0f / 255.0f);
    g_cieGlassFloatA[i + 2] = static_cast<float>(g_cieGlassSmall[i + 2]) * (1.0f / 255.0f);
    g_cieGlassFloatA[i + 3] = 1.0f;
  }

  float coeffs[4];
  const int minSide = std::min(rw, rh);
  const int wantR = std::clamp(minSide / 6, 4, 36);
  const int effR =
      std::min(220, std::max(1, (wantR * 4 * static_cast<int>(std::max(bw, bh))) / std::max(rw, rh)));
  cieFillVanVlietCoeffsFromRadius(effR, coeffs);
  const float B = coeffs[0], f1 = coeffs[1], f2 = coeffs[2], f3 = coeffs[3];

  cieVanVlietHorizontal(bw, bh, g_cieGlassFloatA.data(), g_cieGlassFloatB.data(), B, f1, f2, f3);
  cieVanVlietVertical(bw, bh, g_cieGlassFloatB.data(), g_cieGlassFloatA.data(), B, f1, f2, f3);

  for (size_t i = 0; i < fcount; i += 4u) {
    const float r = g_cieGlassFloatA[i + 0];
    const float g = g_cieGlassFloatA[i + 1];
    const float b = g_cieGlassFloatA[i + 2];
    g_cieGlassSmall[i + 0] = static_cast<uint8_t>(std::lround(std::clamp(r, 0.0f, 1.0f) * 255.0f));
    g_cieGlassSmall[i + 1] = static_cast<uint8_t>(std::lround(std::clamp(g, 0.0f, 1.0f) * 255.0f));
    g_cieGlassSmall[i + 2] = static_cast<uint8_t>(std::lround(std::clamp(b, 0.0f, 1.0f) * 255.0f));
    g_cieGlassSmall[i + 3] = 255;
  }
}

static bool cieGlassEnqueueBlurRegion(int x0, int y0, int rw, int rh, int fullFbW, int fullFbH,
                                      bool verticalEdgeHighlight) {
  if (rw < 4 || rh < 4 || x0 < 0 || y0 < 0 || x0 + rw > fullFbW || y0 + rh > fullFbH) return false;
  if (g_cieGlassBlurPendingCount >= 3) return false;

  const size_t readBytes = static_cast<size_t>(rw) * static_cast<size_t>(rh) * 4u;
  g_cieGlassRead.resize(readBytes);
  glPixelStorei(GL_PACK_ALIGNMENT, 4);
  glReadPixels(x0, y0, rw, rh, GL_RGBA, GL_UNSIGNED_BYTE, g_cieGlassRead.data());

  int bw = 0;
  int bh = 0;
  cieGlassDownsampleAndBlurCpu(rw, rh, &bw, &bh);
  const size_t fcount = static_cast<size_t>(bw) * static_cast<size_t>(bh) * 4u;

  CieGlassBlurPending& p = g_cieGlassBlurPending[g_cieGlassBlurPendingCount++];
  p.texW = bw;
  p.texH = bh;
  p.dstX0 = x0;
  p.dstY0 = y0;
  p.dstW = rw;
  p.dstH = rh;
  p.texU0 = 0.0f;
  p.texV0 = 0.0f;
  p.texU1 = 1.0f;
  p.texV1 = 1.0f;
  p.hasSecondQuad = false;
  p.verticalEdgeHighlight = verticalEdgeHighlight;
  p.rgba.resize(fcount);
  std::memcpy(p.rgba.data(), g_cieGlassSmall.data(), fcount);
  return true;
}

static bool cieGlassEnqueueChromaticityRulerUnifiedBlur(int fullFbW, int fullFbH) {
  if (fullFbW < 4 || fullFbH < 4 || g_cieGlassBlurPendingCount >= 3) return false;
  const int kb = kCieGlassRulerBottomMarginPx;
  const int kl = kCieGlassRulerLeftMarginPx;
  if (kb < 4 || kb > fullFbH) return false;

  const size_t readBytes = static_cast<size_t>(fullFbW) * static_cast<size_t>(fullFbH) * 4u;
  g_cieGlassRead.resize(readBytes);
  glPixelStorei(GL_PACK_ALIGNMENT, 4);
  glReadPixels(0, 0, fullFbW, fullFbH, GL_RGBA, GL_UNSIGNED_BYTE, g_cieGlassRead.data());

  int bw = 0;
  int bh = 0;
  cieGlassDownsampleAndBlurCpu(fullFbW, fullFbH, &bw, &bh);
  const size_t fcount = static_cast<size_t>(bw) * static_cast<size_t>(bh) * 4u;

  const float invW = 1.0f / static_cast<float>(fullFbW);
  const float invH = 1.0f / static_cast<float>(fullFbH);

  CieGlassBlurPending& p = g_cieGlassBlurPending[g_cieGlassBlurPendingCount++];
  p.texW = bw;
  p.texH = bh;
  p.dstX0 = 0;
  p.dstY0 = 0;
  p.dstW = fullFbW;
  p.dstH = kb;
  p.texU0 = 0.0f;
  p.texV0 = 0.0f;
  p.texU1 = 1.0f;
  p.texV1 = static_cast<float>(kb) * invH;
  const int leftH = fullFbH - kb;
  if (leftH >= 4 && kl >= 4) {
    p.hasSecondQuad = true;
    p.dstX1 = 0;
    p.dstY1 = kb;
    p.dstW1 = kl;
    p.dstH1 = leftH;
    p.texU0b = 0.0f;
    p.texV0b = static_cast<float>(kb) * invH;
    p.texU1b = static_cast<float>(kl) * invW;
    p.texV1b = 1.0f;
  } else {
    p.hasSecondQuad = false;
  }
  p.verticalEdgeHighlight = false;
  p.rgba.resize(fcount);
  std::memcpy(p.rgba.data(), g_cieGlassSmall.data(), fcount);
  return true;
}

static void cieGlassFlushBlurRegions(int fullFbW, int fullFbH) {
  if (g_cieGlassBlurPendingCount <= 0) return;
  if (g_cieGlassTex == 0) glGenTextures(1, &g_cieGlassTex);
  if (g_cieGlassTex == 0) {
    g_cieGlassBlurPendingCount = 0;
    return;
  }

  glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT | GL_TEXTURE_BIT);

  glDisable(GL_DEPTH_TEST);
  glDisable(GL_LIGHTING);
  glDisable(GL_SCISSOR_TEST);
  glDisable(GL_BLEND);

  glMatrixMode(GL_PROJECTION);
  glPushMatrix();
  glLoadIdentity();
  glOrtho(0.0, static_cast<double>(fullFbW), 0.0, static_cast<double>(fullFbH), -1.0, 1.0);
  glMatrixMode(GL_MODELVIEW);
  glPushMatrix();
  glLoadIdentity();

  glEnable(GL_TEXTURE_2D);
  glBindTexture(GL_TEXTURE_2D, g_cieGlassTex);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
  glColor4f(0.93f, 0.95f, 0.99f, 1.0f);

  for (int i = 0; i < g_cieGlassBlurPendingCount; ++i) {
    const CieGlassBlurPending& p = g_cieGlassBlurPending[i];
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, p.texW, p.texH, 0, GL_RGBA, GL_UNSIGNED_BYTE, p.rgba.data());
    const auto drawGlassQuad = [](float dstX0, float dstY0, float dstX1, float dstY1, float u0, float v0,
                                  float u1, float v1) {
      glBegin(GL_QUADS);
      glTexCoord2f(u0, v0);
      glVertex2f(dstX0, dstY0);
      glTexCoord2f(u1, v0);
      glVertex2f(dstX1, dstY0);
      glTexCoord2f(u1, v1);
      glVertex2f(dstX1, dstY1);
      glTexCoord2f(u0, v1);
      glVertex2f(dstX0, dstY1);
      glEnd();
    };
    drawGlassQuad(static_cast<float>(p.dstX0), static_cast<float>(p.dstY0),
                  static_cast<float>(p.dstX0 + p.dstW), static_cast<float>(p.dstY0 + p.dstH), p.texU0, p.texV0,
                  p.texU1, p.texV1);
    if (p.hasSecondQuad) {
      drawGlassQuad(static_cast<float>(p.dstX1), static_cast<float>(p.dstY1),
                    static_cast<float>(p.dstX1 + p.dstW1), static_cast<float>(p.dstY1 + p.dstH1), p.texU0b,
                    p.texV0b, p.texU1b, p.texV1b);
    }
  }

  glBindTexture(GL_TEXTURE_2D, 0);
  glDisable(GL_TEXTURE_2D);
  glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glColor4f(1.0f, 1.0f, 1.0f, 0.12f);
  glLineWidth(1.0f);
  glBegin(GL_LINES);
  for (int i = 0; i < g_cieGlassBlurPendingCount; ++i) {
    const CieGlassBlurPending& p = g_cieGlassBlurPending[i];
    if (!p.verticalEdgeHighlight) continue;
    const float lx = static_cast<float>(p.dstX0) + 0.5f;
    const float y0 = static_cast<float>(p.dstY0);
    const float y1 = static_cast<float>(p.dstY0 + p.dstH);
    glVertex2f(lx, y0);
    glVertex2f(lx, y1);
  }
  glEnd();

  glPopMatrix();
  glMatrixMode(GL_PROJECTION);
  glPopMatrix();
  glMatrixMode(GL_MODELVIEW);

  glPopAttrib();
  g_cieGlassBlurPendingCount = 0;
}

void cieGlassBlurSidebarBehindPanel(int plotGlW, int sidebarW, int fullFbW, int fullFbH,
                                           bool diagramRulersEnabled) {
  g_cieGlassBlurPendingCount = 0;
  const int sw = std::min(sidebarW, fullFbW - plotGlW);
  if (sidebarW >= 4 && fullFbH >= 4 && plotGlW >= 0 && sw >= 4) {

    if (diagramRulersEnabled) {
      cieGlassEnqueueChromaticityRulerUnifiedBlur(fullFbW, fullFbH);
    }
    cieGlassEnqueueBlurRegion(plotGlW, 0, sw, fullFbH, fullFbW, fullFbH, true);
  }
  cieGlassFlushBlurRegions(fullFbW, fullFbH);
}

bool cieViewerSidebarCollapsed() {
  return s_sidebarCollapsed;
}

void cieViewerSetSidebarCollapsed(bool collapsed) {
  s_sidebarCollapsed = collapsed;
}

