#include "cie_viewer_imgui_sidebar.h"

#include "cie_viewer_glass.h"
#include "cie_viewer_math.h"
#include "color/ColorManagement.h"

#include <GLFW/glfw3.h>
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace cie_viewer {

static std::vector<std::string> g_cieOverlayPrimaryLabelStorage;
static std::vector<const char*> g_cieOverlayPrimaryLabelPtrs;

static void ensureCieOverlayPrimaryLabelTable() {
  if (!g_cieOverlayPrimaryLabelPtrs.empty()) return;
  for (std::size_t i = 0; i < WorkshopColor::primariesCount(); ++i) {
    g_cieOverlayPrimaryLabelStorage.emplace_back(WorkshopColor::primariesDefinition(i).label);
  }
  g_cieOverlayPrimaryLabelPtrs.reserve(g_cieOverlayPrimaryLabelStorage.size());
  for (const auto& s : g_cieOverlayPrimaryLabelStorage) {
    g_cieOverlayPrimaryLabelPtrs.push_back(s.c_str());
  }
}

void applyCieImGuiStyle(GLFWwindow* w) {
  ImGui::StyleColorsDark();
  ImGuiStyle& style = ImGui::GetStyle();
  style.WindowRounding = 0.0f;
  style.FrameRounding = 3.0f;
  style.WindowBorderSize = 0.0f;
  style.WindowPadding = ImVec2(14.0f, 14.0f);
  style.ItemSpacing = ImVec2(8.0f, 6.0f);
  style.ScrollbarSize = 10.0f;
  style.GrabMinSize = 8.0f;


  const ImVec4 bgCol =
      ImVec4(kCieGlassWindowBgR, kCieGlassWindowBgG, kCieGlassWindowBgB, kCieGlassWindowBgA);
  const ImVec4 textCol = ImVec4(0.82f, 0.82f, 0.82f, 1.0f);
  const ImVec4 frameBg = ImVec4(0.14f, 0.14f, 0.15f, 0.88f);
  const ImVec4 frameHover = ImVec4(0.20f, 0.20f, 0.21f, 0.92f);
  const ImVec4 frameActive = ImVec4(0.26f, 0.26f, 0.27f, 0.95f);
  const ImVec4 checkMark = ImVec4(1.0f, 0.85f, 0.4f, 1.0f);
  const ImVec4 sliderGrab = ImVec4(0.6f, 0.6f, 0.6f, 1.0f);

  style.Colors[ImGuiCol_WindowBg] = bgCol;
  style.Colors[ImGuiCol_PopupBg] = ImVec4(0.11f, 0.11f, 0.12f, 0.96f);
  style.Colors[ImGuiCol_Text] = textCol;
  style.Colors[ImGuiCol_FrameBg] = frameBg;
  style.Colors[ImGuiCol_FrameBgHovered] = frameHover;
  style.Colors[ImGuiCol_FrameBgActive] = frameActive;
  style.Colors[ImGuiCol_CheckMark] = checkMark;
  style.Colors[ImGuiCol_SliderGrab] = sliderGrab;
  style.Colors[ImGuiCol_SliderGrabActive] = ImVec4(0.8f, 0.8f, 0.8f, 1.0f);
  style.Colors[ImGuiCol_Header] = frameBg;
  style.Colors[ImGuiCol_HeaderHovered] = frameHover;
  style.Colors[ImGuiCol_HeaderActive] = frameActive;
  style.Colors[ImGuiCol_Separator] = ImVec4(0.3f, 0.3f, 0.3f, 1.0f);
  style.Colors[ImGuiCol_Border] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
  style.Colors[ImGuiCol_ScrollbarBg] = ImVec4(0.05f, 0.05f, 0.05f, 0.5f);
  style.Colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.3f, 0.3f, 0.3f, 0.5f);

  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  float xscale = 1.0f;
  float yscale = 1.0f;
  glfwGetWindowContentScale(w, &xscale, &yscale);
  const float contentScale = std::max(1.0f, yscale);
  const float fontSize = 13.0f * contentScale;
  io.FontGlobalScale = 1.0f / contentScale;
  bool fontLoaded = false;
  const char* fontPaths[] = {
#if defined(__APPLE__)
      "/System/Library/Fonts/SFMono-Regular.otf",
      "/System/Library/Fonts/Supplemental/SF-Mono-Regular.otf",
      "/System/Library/Fonts/Menlo.ttc",
#endif
      nullptr};
  for (int i = 0; fontPaths[i] != nullptr && !fontLoaded; ++i) {
    if (FILE* f = std::fopen(fontPaths[i], "r")) {
      std::fclose(f);
      io.Fonts->AddFontFromFileTTF(fontPaths[i], fontSize);
      fontLoaded = true;
    }
  }
  if (!fontLoaded) {
    io.Fonts->AddFontDefault();
  }
}

void buildCieImGuiPanel(GLFWwindow*, AppState& app) {
  ensureCieOverlayPrimaryLabelTable();
  ImGuiIO& io = ImGui::GetIO();
  const float sx = std::max(io.DisplayFramebufferScale.x, 1e-6f);
  const float logicalBase =
      static_cast<float>(cieViewerSidebarCollapsed() ? kCieSidebarCollapsedWidth : kCieSidebarWidth);
  const int sidePix = std::max(1, static_cast<int>(std::lround(logicalBase * sx)));
  const float sidebarW = static_cast<float>(sidePix) / sx;
  const float sidebarX = io.DisplaySize.x - sidebarW;
  ImGui::SetNextWindowPos(ImVec2(sidebarX, 0.0f), ImGuiCond_Always);
  ImGui::SetNextWindowSize(ImVec2(sidebarW, io.DisplaySize.y), ImGuiCond_Always);

  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar |
                                 ImGuiWindowFlags_NoCollapse;

  const ImVec4 goldCol = ImVec4(1.0f, 0.85f, 0.4f, 1.0f);
  const ImVec4 dimCol = ImVec4(0.55f, 0.55f, 0.55f, 1.0f);

  if (ImGui::Begin("##cie_sidebar", nullptr, flags)) {
    if (cieViewerSidebarCollapsed()) {
      ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 8.0f));
      if (ImGui::Button("\xc2\xab", ImVec2(-1.0f, 0.0f))) {
        cieViewerSetSidebarCollapsed(false);
      }
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        ImGui::SetTooltip("Show controls");
      }
      ImGui::PopStyleVar();
    } else {
      if (ImGui::SmallButton("\xc2\xbb##cie_collapse_sidebar")) {
        cieViewerSetSidebarCollapsed(true);
      }
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        ImGui::SetTooltip("Collapse panel");
      }
      ImGui::SameLine();
      ImGui::SetWindowFontScale(1.2f);
      ImGui::TextColored(goldCol, "SETTINGS");
      ImGui::SetWindowFontScale(1.0f);

      ImGui::Spacing();
      ImGui::TextColored(goldCol, "Display");
      ImGui::Spacing();
      ImGui::PushItemWidth(-1);
      ImGui::Text("Point size");
      ImGui::SliderFloat("##cie_vps", &app.viewerPointSize, 0.35f, 3.0f, "%.2f");
      app.viewerPointSize = clampf(app.viewerPointSize, 0.35f, 3.0f);
      ImGui::Text("Gain");
      ImGui::SliderFloat("##cie_vdb", &app.viewerDotBrightness, 1.0f, 4.0f, "%.2f");
      app.viewerDotBrightness = clampf(app.viewerDotBrightness, 1.0f, 4.0f);
      ImGui::PopItemWidth();
      ImGui::Spacing();
      ImGui::Text("Chromaticity diagram");
      ImGui::PushItemWidth(-1);
      const char* kCieDiagramLabels[] = {"CIE 1931 x,y", "CIE 1976 u',v'", "Kirk (2019) r,g"};
      ImGui::Combo("##cie_diagram", &app.cieChromaticityDiagram, kCieDiagramLabels, 3);
      ImGui::PopItemWidth();
      app.cieChromaticityDiagram = std::clamp(app.cieChromaticityDiagram, 0, 2);
      ImGui::Spacing();
      ImGui::Checkbox("Diagram grid & rulers", &app.cieShowDiagramGrid);
      ImGui::Checkbox("Input triangle", &app.cieShowInputTriangle);
      ImGui::Checkbox("Reference triangle", &app.cieShowReferenceTriangle);
      ImGui::Checkbox("Planckian locus", &app.cieShowPlanckianLocus);
      ImGui::Checkbox("Spectral wavelength labels (nm)", &app.cieShowWavelengthLabels);
      ImGui::Checkbox("Flag negatives", &app.cieHighlightNegativeValues);

      ImGui::Spacing();
      ImGui::Separator();
      ImGui::Spacing();
      ImGui::TextColored(goldCol, "Parameters");
      ImGui::Spacing();
      ImGui::PushItemWidth(-1);
      ImGui::Text("Reference primaries");
      const int nChoices = static_cast<int>(g_cieOverlayPrimaryLabelPtrs.size());
      if (nChoices > 0) {
        ImGui::Combo("##cie_overlay_primaries", &app.cieOverlayPrimaries,
                     g_cieOverlayPrimaryLabelPtrs.data(), nChoices);
        app.cieOverlayPrimaries = std::clamp(app.cieOverlayPrimaries, 0, nChoices - 1);
      }
      ImGui::PopItemWidth();

      ImGui::Spacing();
      ImGui::Separator();
      ImGui::Spacing();
      ImGui::TextColored(goldCol, "Mouse");
      ImGui::Spacing();
      ImGui::TextColored(dimCol, "Left drag");
      ImGui::SameLine(100);
      ImGui::Text("Pan");
      ImGui::TextColored(dimCol, "Right drag");
      ImGui::SameLine(100);
      ImGui::Text("Zoom");
      ImGui::TextColored(dimCol, "Scroll");
      ImGui::SameLine(100);
      ImGui::Text("Zoom");

      ImGui::Spacing();
      ImGui::Separator();
      ImGui::Spacing();
      ImGui::TextColored(goldCol, "Keyboard");
      ImGui::Spacing();
      ImGui::TextColored(dimCol, "R");
      ImGui::SameLine(100);
      ImGui::Text("Reset pan & zoom");
      ImGui::TextColored(dimCol, "Esc");
      ImGui::SameLine(100);
      ImGui::Text("Close viewer");
    }
  }
  ImGui::End();
}

}

