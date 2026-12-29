#pragma once

#if defined(LSP_CIE_PLOT_VIEWER)

#include <GLFW/glfw3.h>

#include "cie_viewer_app_state.h"

namespace cie_viewer {

void applyCieImGuiStyle(GLFWwindow* window);
void buildCieImGuiPanel(GLFWwindow* window, AppState& app);

}

#endif

