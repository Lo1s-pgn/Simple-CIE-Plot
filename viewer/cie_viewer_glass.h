#pragma once


constexpr float kCieGlassWindowBgR = 0.07f;
constexpr float kCieGlassWindowBgG = 0.07f;
constexpr float kCieGlassWindowBgB = 0.08f;
constexpr float kCieGlassWindowBgA = 0.78f;

#if defined(LSP_CIE_PLOT_VIEWER)

#include <GLFW/glfw3.h>

constexpr int kCieSidebarWidth = 260;
constexpr int kCieSidebarCollapsedWidth = 36;
constexpr int kCieViewerMinWindowWidth = 520;
constexpr int kCieViewerMinWindowHeight = 360;

bool cieViewerSidebarCollapsed();
void cieViewerSetSidebarCollapsed(bool collapsed);
int cieSidebarWidthInFramebufferPixels(GLFWwindow* window, int framebufferWidth);
void cieGlassBlurSidebarBehindPanel(int plotGlW, int sidebarW, int fullFbW, int fullFbH,
                                    bool diagramRulersEnabled);
void cieGlassReleaseGl();

#endif

