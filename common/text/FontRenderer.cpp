#include "FontRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <freetype/freetype.h>

namespace WorkshopText {
struct FontRuntime {
  FT_Library library = nullptr;
  FT_Face face = nullptr;
  int loadFlags = FT_LOAD_DEFAULT;

  ~FontRuntime() {
    if (face) FT_Done_Face(face);
    if (library) FT_Done_FreeType(library);
  }
};

namespace {

constexpr unsigned char kFirstGlyph = 32;
constexpr unsigned char kLastGlyph = 126;
constexpr int kAtlasWidth = 1024;
constexpr int kPadding = 8;
constexpr std::array<uint32_t, 3> kExtraCodepoints = {0x2026u, 0x21BAu, 0x21BBu};

struct GlyphBitmapInfo {
  unsigned int glyphIndex = 0;
  int width = 0;
  int height = 0;
  float bitmapLeft = 0.0f;
  float bitmapTop = 0.0f;
  float advanceX = 0.0f;
  float lsbDelta = 0.0f;
  float rsbDelta = 0.0f;
  std::vector<unsigned char> pixels;
};

bool nextUtf8Codepoint(const char*& p, const char* end, uint32_t* outCp) {
  if (!p || !outCp || p >= end) return false;
  const unsigned char c0 = static_cast<unsigned char>(*p++);
  if (c0 < 0x80u) {
    *outCp = c0;
    return true;
  }
  if ((c0 & 0xE0u) == 0xC0u && p < end) {
    const unsigned char c1 = static_cast<unsigned char>(*p++);
    *outCp = (static_cast<uint32_t>(c0 & 0x1Fu) << 6) | static_cast<uint32_t>(c1 & 0x3Fu);
    return true;
  }
  if ((c0 & 0xF0u) == 0xE0u && p + 1 < end) {
    const unsigned char c1 = static_cast<unsigned char>(*p++);
    const unsigned char c2 = static_cast<unsigned char>(*p++);
    *outCp = (static_cast<uint32_t>(c0 & 0x0Fu) << 12) | (static_cast<uint32_t>(c1 & 0x3Fu) << 6) |
             static_cast<uint32_t>(c2 & 0x3Fu);
    return true;
  }
  if ((c0 & 0xF8u) == 0xF0u && p + 2 < end) {
    const unsigned char c1 = static_cast<unsigned char>(*p++);
    const unsigned char c2 = static_cast<unsigned char>(*p++);
    const unsigned char c3 = static_cast<unsigned char>(*p++);
    *outCp = (static_cast<uint32_t>(c0 & 0x07u) << 18) | (static_cast<uint32_t>(c1 & 0x3Fu) << 12) |
             (static_cast<uint32_t>(c2 & 0x3Fu) << 6) | static_cast<uint32_t>(c3 & 0x3Fu);
    return true;
  }
  *outCp = 0xFFFDu;
  return true;
}

const GlyphMetrics* metricsForCodepoint(const FontAtlas& atlas, uint32_t cp) {
  if (cp < atlas.glyphs.size()) {
    const GlyphMetrics& g = atlas.glyphs[cp];
    if (cp >= kFirstGlyph && cp <= kLastGlyph) return &g;
    if (g.advance26_6 != 0 || g.width > 0.0f) return &g;
  }
  const auto it = atlas.glyphsByCodepoint.find(cp);
  if (it != atlas.glyphsByCodepoint.end()) return &it->second;
  return nullptr;
}

void applyKerning26_6(const FontAtlas& atlas, uint32_t prevCp, uint32_t cp, int prevRsbDelta26_6,
                      const GlyphMetrics& glyph, int* penX26_6) {
  if (!penX26_6 || prevCp == 0 || prevCp > 127u || cp > 127u) return;
  *penX26_6 += atlas.kerningX26_6[static_cast<std::size_t>(prevCp) * 128u + static_cast<std::size_t>(cp)];
  const int delta = prevRsbDelta26_6 - glyph.lsbDelta26_6;
  if (delta > 32) *penX26_6 -= 64;
  else if (delta < -31) *penX26_6 += 64;
}

void applyKerningFloat(const FontAtlas& atlas, uint32_t prevCp, uint32_t cp, float prevRsbDelta,
                       const GlyphMetrics& glyph, float scale, float* penX) {
  if (!penX || prevCp == 0 || prevCp > 127u || cp > 127u) return;
  *penX += atlas.kerningX[static_cast<std::size_t>(prevCp) * 128u + static_cast<std::size_t>(cp)] * scale;
  if (scale > 0.0f) {
    const float delta = (prevRsbDelta - glyph.lsbDelta) * scale;
    if (delta > 0.49f) *penX -= scale;
    else if (delta < -0.49f) *penX += scale;
  }
}

GlyphMetrics makeMetricsFromBitmap(const GlyphBitmapInfo& info, int atlasWidth, int atlasHeight, int penX,
                                   int penY) {
  GlyphMetrics metrics{};
  metrics.advanceX = info.advanceX;
  metrics.bitmapLeft = info.bitmapLeft;
  metrics.bitmapTop = info.bitmapTop;
  metrics.width = static_cast<float>(info.width);
  metrics.height = static_cast<float>(info.height);
  metrics.lsbDelta = info.lsbDelta;
  metrics.rsbDelta = info.rsbDelta;
  metrics.advance26_6 = static_cast<int>(std::lround(info.advanceX * 64.0f));
  metrics.lsbDelta26_6 = static_cast<int>(std::lround(info.lsbDelta * 64.0f));
  metrics.rsbDelta26_6 = static_cast<int>(std::lround(info.rsbDelta * 64.0f));
  if (info.width > 0 && info.height > 0) {
    const int texY = atlasHeight - penY - info.height;
    metrics.u0 = (static_cast<float>(penX) + 0.5f) / static_cast<float>(atlasWidth);
    metrics.u1 = (static_cast<float>(penX + info.width) - 0.5f) / static_cast<float>(atlasWidth);
    metrics.v0 = (static_cast<float>(texY + info.height) - 0.5f) / static_cast<float>(atlasHeight);
    metrics.v1 = (static_cast<float>(texY) + 0.5f) / static_cast<float>(atlasHeight);
  }
  return metrics;
}

void blitGlyphBitmap(FontAtlas* atlas, const GlyphBitmapInfo& info, int penX, int penY) {
  if (!atlas || info.width <= 0 || info.height <= 0) return;
  const int texY = atlas->height - penY - info.height;
  for (int row = 0; row < info.height; ++row) {
    unsigned char* dst = atlas->pixels.data() + (texY + (info.height - 1 - row)) * atlas->width + penX;
    const unsigned char* src = info.pixels.data() + row * info.width;
    std::memcpy(dst, src, static_cast<std::size_t>(info.width));
  }
}

}

bool loadFontAtlas(const std::string& fontPath, int pixelSize, FontAtlas* out, std::string* error) {
  if (!out) return false;
  *out = FontAtlas{};
  if (fontPath.empty()) {
    if (error) *error = "Font path is empty.";
    return false;
  }
  if (pixelSize <= 0) {
    if (error) *error = "Font pixel size must be positive.";
    return false;
  }

  std::shared_ptr<FontRuntime> runtime = std::make_shared<FontRuntime>();
  if (FT_Init_FreeType(&runtime->library) != 0) {
    if (error) *error = "FT_Init_FreeType failed.";
    return false;
  }

  if (FT_New_Face(runtime->library, fontPath.c_str(), 0, &runtime->face) != 0) {
    if (error) *error = std::string("Failed to load font face: ") + fontPath;
    return false;
  }

  FT_Select_Charmap(runtime->face, FT_ENCODING_UNICODE);

  if (FT_Set_Pixel_Sizes(runtime->face, 0, static_cast<FT_UInt>(pixelSize)) != 0) {
    if (error) *error = "FT_Set_Pixel_Sizes failed.";
    return false;
  }
  // rendu proche
  runtime->loadFlags = FT_LOAD_DEFAULT | FT_LOAD_TARGET_LIGHT;

  std::array<GlyphBitmapInfo, 128> glyphBitmaps{};
  std::unordered_map<uint32_t, GlyphBitmapInfo> extraGlyphBitmaps;
  int penX = kPadding;
  int penY = kPadding;
  int rowHeight = 0;
  int atlasHeight = kPadding;

  auto registerGlyphBitmap = [&](uint32_t codepoint, GlyphBitmapInfo* target) {
    if (!target) return;
    const unsigned int glyphIndex = FT_Get_Char_Index(runtime->face, codepoint);
    if (glyphIndex == 0) return;
    if (FT_Load_Glyph(runtime->face, glyphIndex, runtime->loadFlags) != 0) return;
    if (FT_Render_Glyph(runtime->face->glyph, FT_RENDER_MODE_NORMAL) != 0) return;
    const FT_GlyphSlot glyph = runtime->face->glyph;
    GlyphBitmapInfo info{};
    info.glyphIndex = glyphIndex;
    info.width = static_cast<int>(glyph->bitmap.width);
    info.height = static_cast<int>(glyph->bitmap.rows);
    info.bitmapLeft = static_cast<float>(glyph->bitmap_left);
    info.bitmapTop = static_cast<float>(glyph->bitmap_top);
    info.advanceX = static_cast<float>(glyph->advance.x) / 64.0f;
    info.lsbDelta = static_cast<float>(glyph->lsb_delta) / 64.0f;
    info.rsbDelta = static_cast<float>(glyph->rsb_delta) / 64.0f;
    const int bitmapSize = info.width * info.height;
    info.pixels.resize(static_cast<std::size_t>(std::max(bitmapSize, 0)));
    if (bitmapSize > 0) {
      for (int row = 0; row < info.height; ++row) {
        std::memcpy(info.pixels.data() + row * info.width,
                    glyph->bitmap.buffer + row * glyph->bitmap.pitch,
                    static_cast<std::size_t>(info.width));
      }
    }

    if (penX + info.width + kPadding > kAtlasWidth) {
      penX = kPadding;
      penY += rowHeight + kPadding;
      rowHeight = 0;
    }
    penX += info.width + kPadding;
    rowHeight = std::max(rowHeight, info.height);
    atlasHeight = std::max(atlasHeight, penY + rowHeight + kPadding);
    *target = std::move(info);
  };

  for (unsigned char c = kFirstGlyph; c <= kLastGlyph; ++c) {
    registerGlyphBitmap(c, &glyphBitmaps[c]);
  }
  for (uint32_t codepoint : kExtraCodepoints) {
    GlyphBitmapInfo info{};
    registerGlyphBitmap(codepoint, &info);
    if (info.glyphIndex != 0) {
      extraGlyphBitmaps[codepoint] = std::move(info);
    }
  }

  FontAtlas atlas{};
  atlas.width = kAtlasWidth;
  atlas.height = std::max(atlasHeight, pixelSize + 2 * kPadding);
  atlas.ascent = static_cast<int>(runtime->face->size->metrics.ascender >> 6);
  atlas.descent = static_cast<int>(-(runtime->face->size->metrics.descender >> 6));
  atlas.pixels.assign(static_cast<std::size_t>(atlas.width * atlas.height), 0u);
  atlas.runtime = runtime;

  penX = kPadding;
  penY = kPadding;
  rowHeight = 0;
  for (unsigned char c = kFirstGlyph; c <= kLastGlyph; ++c) {
    const GlyphBitmapInfo& info = glyphBitmaps[c];
    if (penX + info.width + kPadding > atlas.width) {
      penX = kPadding;
      penY += rowHeight + kPadding;
      rowHeight = 0;
    }
    blitGlyphBitmap(&atlas, info, penX, penY);
    GlyphMetrics metrics = makeMetricsFromBitmap(info, atlas.width, atlas.height, penX, penY);
    atlas.glyphs[c] = metrics;
    if (info.glyphIndex != 0) atlas.glyphsByIndex[info.glyphIndex] = metrics;
    atlas.glyphsByCodepoint[c] = metrics;
    penX += info.width + kPadding;
    rowHeight = std::max(rowHeight, info.height);
  }
  for (const auto& entry : extraGlyphBitmaps) {
    const GlyphBitmapInfo& info = entry.second;
    if (penX + info.width + kPadding > atlas.width) {
      penX = kPadding;
      penY += rowHeight + kPadding;
      rowHeight = 0;
    }
    blitGlyphBitmap(&atlas, info, penX, penY);
    GlyphMetrics metrics = makeMetricsFromBitmap(info, atlas.width, atlas.height, penX, penY);
    atlas.glyphsByIndex[info.glyphIndex] = metrics;
    atlas.glyphsByCodepoint[entry.first] = metrics;
    penX += info.width + kPadding;
    rowHeight = std::max(rowHeight, info.height);
  }

  if (FT_HAS_KERNING(runtime->face)) {
    for (unsigned char left = kFirstGlyph; left <= kLastGlyph; ++left) {
      const FT_UInt leftIndex = FT_Get_Char_Index(runtime->face, left);
      if (leftIndex == 0) continue;
      for (unsigned char right = kFirstGlyph; right <= kLastGlyph; ++right) {
        const FT_UInt rightIndex = FT_Get_Char_Index(runtime->face, right);
        if (rightIndex == 0) continue;
        FT_Vector delta{};
        if (FT_Get_Kerning(runtime->face, leftIndex, rightIndex, FT_KERNING_DEFAULT, &delta) == 0) {
          atlas.kerningX[static_cast<std::size_t>(left) * 128u + static_cast<std::size_t>(right)] =
              static_cast<float>(delta.x) / 64.0f;
          atlas.kerningX26_6[static_cast<std::size_t>(left) * 128u + static_cast<std::size_t>(right)] =
              static_cast<int>(delta.x);
        }
      }
    }
  }

  atlas.valid = true;
  *out = std::move(atlas);
  return true;
}

float measureTextWidth(const FontAtlas& atlas, std::string_view text, float scale) {
  if (!atlas.valid || text.empty()) return 0.0f;
  const char* p = text.data();
  const char* end = text.data() + text.size();

  if (std::fabs(scale - 1.0f) < 1e-4f) {
    int penX26_6 = 0;
    int minX = 0;
    int maxX = 0;
    uint32_t prev = 0;
    int prevRsbDelta26_6 = 0;
    while (p < end) {
      uint32_t cp = 0;
      if (!nextUtf8Codepoint(p, end, &cp)) break;
      const GlyphMetrics* glyph = metricsForCodepoint(atlas, cp);
      if (!glyph) continue;
      applyKerning26_6(atlas, prev, cp, prevRsbDelta26_6, *glyph, &penX26_6);
      const int x0 = (penX26_6 >> 6) + static_cast<int>(glyph->bitmapLeft);
      const int x1 = x0 + static_cast<int>(glyph->width);
      minX = std::min(minX, x0);
      maxX = std::max(maxX, x1);
      penX26_6 += glyph->advance26_6;
      prev = cp;
      prevRsbDelta26_6 = glyph->rsbDelta26_6;
    }
    maxX = std::max(maxX, penX26_6 >> 6);
    return static_cast<float>(maxX - minX);
  }

  float width = 0.0f;
  uint32_t prev = 0;
  float prevRsbDelta = 0.0f;
  while (p < end) {
    uint32_t cp = 0;
    if (!nextUtf8Codepoint(p, end, &cp)) break;
    const GlyphMetrics* glyph = metricsForCodepoint(atlas, cp);
    if (!glyph) continue;
    applyKerningFloat(atlas, prev, cp, prevRsbDelta, *glyph, scale, &width);
    width += glyph->advanceX * scale;
    prev = cp;
    prevRsbDelta = glyph->rsbDelta;
  }
  return width;
}

void appendTextQuads(const FontAtlas& atlas,
                     std::string_view text,
                     float baselineX,
                     float baselineY,
                     float scale,
                     std::vector<TextQuadVertex>* out) {
  if (!out || !atlas.valid || text.empty()) return;
  const char* p = text.data();
  const char* end = text.data() + text.size();

  auto emitGlyph = [&](const GlyphMetrics& glyph, float x0, float top) {
    if (glyph.width <= 0.0f || glyph.height <= 0.0f) return;
    const float bottom = top - glyph.height * (std::fabs(scale - 1.0f) < 1e-4f ? 1.0f : scale);
    const float x1 = x0 + glyph.width * (std::fabs(scale - 1.0f) < 1e-4f ? 1.0f : scale);
    out->push_back({x0, bottom, glyph.u0, glyph.v1});
    out->push_back({x1, bottom, glyph.u1, glyph.v1});
    out->push_back({x1, top, glyph.u1, glyph.v0});
    out->push_back({x0, bottom, glyph.u0, glyph.v1});
    out->push_back({x1, top, glyph.u1, glyph.v0});
    out->push_back({x0, top, glyph.u0, glyph.v0});
  };

  if (std::fabs(scale - 1.0f) < 1e-4f) {
    int penX26_6 = static_cast<int>(std::lround(baselineX * 64.0f));
    const int baselineYPx = static_cast<int>(std::lround(baselineY));
    uint32_t prev = 0;
    int prevRsbDelta26_6 = 0;
    while (p < end) {
      uint32_t cp = 0;
      if (!nextUtf8Codepoint(p, end, &cp)) break;
      const GlyphMetrics* glyph = metricsForCodepoint(atlas, cp);
      if (!glyph) continue;
      applyKerning26_6(atlas, prev, cp, prevRsbDelta26_6, *glyph, &penX26_6);
      const float x0 = static_cast<float>((penX26_6 >> 6) + static_cast<int>(glyph->bitmapLeft));
      const float top = static_cast<float>(baselineYPx + static_cast<int>(glyph->bitmapTop));
      emitGlyph(*glyph, x0, top);
      penX26_6 += glyph->advance26_6;
      prev = cp;
      prevRsbDelta26_6 = glyph->rsbDelta26_6;
    }
    return;
  }

  float penX = baselineX;
  uint32_t prev = 0;
  float prevRsbDelta = 0.0f;
  while (p < end) {
    uint32_t cp = 0;
    if (!nextUtf8Codepoint(p, end, &cp)) break;
    const GlyphMetrics* glyph = metricsForCodepoint(atlas, cp);
    if (!glyph) continue;
    applyKerningFloat(atlas, prev, cp, prevRsbDelta, *glyph, scale, &penX);
    const float x0 = penX + glyph->bitmapLeft * scale;
    const float top = baselineY + glyph->bitmapTop * scale;
    emitGlyph(*glyph, x0, top);
    penX += glyph->advanceX * scale;
    prev = cp;
    prevRsbDelta = glyph->rsbDelta;
  }
}

}
