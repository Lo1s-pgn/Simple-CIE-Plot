# CIE_plot chromaticity viewer (`CIE_plot_ChromaticityViewer`)

Standalone chromaticity viewer: **GLFW + legacy OpenGL** (point cloud), optional **CUDA** (Windows/Linux) for input thinning; **Metal** resident path on macOS, and **Dear ImGui** for the LSP sidebar. The OFX plugin talks to this process over a pipe/socket (same layout goal as **LSP_RUBICON-OFX** `scope_viewer`: **main / renderer / camera / IPC** — `viewerPaintOneFrame` and `g_viewerPaintBundle` live in **`cie_viewer_renderer.cpp`**; chromaticity draw, payload/remap, IPC JSON handling, and the ImGui sidebar live in other dedicated TUs below).

**Build:** CMake target `CIE_plot_ChromaticityViewer` (see project `CMakeLists.txt` and `build.sh`).

---

## Layout (RUBICON-style split)

| File | Role |
|------|------|
| `main.cpp` | Entry point, GLFW window, IPC thread bootstrap, mesh/compute glue, callbacks, main loop (`namespace cie_viewer`, like RUBICON’s `main.mm` + glue) |
| `cie_viewer_gl_api.h` / `cie_viewer_gl_api.cpp` | Dynamic GL buffer/compute entry points (`glfwGetProcAddress`), `ViewerGpuCapabilities`, `detectViewerGpuCapabilities`, `readShaderLog`, `sessionWantsCuda` |
| `cie_viewer_mesh.h` / `cie_viewer_mesh.cpp` | `MeshData`, GL buffer caches, CUDA cache PODs, `nextMeshSerial`, `release*`, `ensurePointBufferCacheUploaded`, parity / draw-source helpers |
| `cie_viewer_hud_text.h` / `cie_viewer_hud_text.cpp` | `HudTextRenderer`, HUD/symbol font atlas upload, bitmap glyph labels, FreeType atlas world/HUD text, `drawHudBackdrop` (glass-matched colors) |
| `cie_viewer_payload.h` / `cie_viewer_payload.cpp` | `PlotRemapSpec`, `ResolvedPayload`, input cloud / lasso / compute-session structs, `classifyPlotMode`, `makePlotRemapSpec*`, `plotModeSlot`, overlay/input compute reason strings |
| `cie_viewer_lasso.h` / `cie_viewer_lasso.cpp` | `parseViewerLassoRegionState`, `viewerLassoContainsPoint` (IPC lasso wire format for input-cloud filtering) |
| `cie_viewer_chromaticity_map.h` / `cie_viewer_chromaticity_map.cpp` | `mapChromaticityBasis`, `mapChromaticityCoordsToViewer`, `mapChromaticityPlot`, `mapPointToPlotMode` |
| `cie_viewer_chromaticity_draw.h` / `cie_viewer_chromaticity_draw.cpp` | Chromaticity horseshoe/guides/grid, on-screen axis rulers, `drawGuideForPlotMode`, roll/orientation/modifier HUD indicators |
| `cie_viewer_renderer.h` / `cie_viewer_renderer.cpp` | `ViewerPaintBundle`, `g_viewerPaintBundle`, `viewerPaintOneFrame` (full-frame GL + point draw + chromaticity chrome + ImGui frame); input thinning helpers used only by the paint path (`derivedDensityScaleForViewerPointSize`, `makePointSelectionSpec`, `buildInputPointDrawBuffers`, …) |
| `cie_viewer_log.h` / `cie_viewer_log.cpp` | Debug log path, env toggles (`viewerCudaDisabled`, parity/diagnostics), `logViewerEvent` |
| `cie_viewer_glass.h` / `cie_viewer_glass.cpp` | Sidebar width / min window limits, frosted-glass Van Vliet blur behind the ImGui strip |
| `cie_viewer_ipc.h` / `cie_viewer_ipc.cpp` | `cieViewerPipePath()` (inline in header, RUBICON `ipc_common.h` style), IPC server thread + shutdown poke |
| `cie_viewer_ipc_messages.h` / `cie_viewer_ipc_messages.cpp` | `PendingMessage` queue, JSON extract/parse, `parseParamsMessage`, `parseInputCloudMessage`, `heartbeatAckJson`, `cieViewerHandleIncomingLine` |
| `cie_viewer_app_state.h` | `AppState` (input/modifiers, viewer chrome, GPU session snapshot for the render loop) |
| `cie_viewer_imgui_sidebar.h` / `cie_viewer_imgui_sidebar.cpp` | LSP-only: `applyCieImGuiStyle`, `buildCieImGuiPanel` |
| `cie_viewer_math.h` | `CameraState`, `Vec3`, `Quat`, orbit helpers, projection tuning (`kViewerFovYDegrees`, `clampf`, arcball, `quatToMatrix`) |
| `cie_viewer_camera.h` / `cie_viewer_camera.cpp` | Chromaticity default camera + orthographic inspection presets |
| `metal/CIE_plotMetal.mm` / `CIE_plotResident.mm` | Metal resident IOSurface path (macOS); input thinning is CPU |
| `cuda/CIE_plotCuda.cu` | CUDA path for sampled input thinning (optional build) |
| `imgui/` | Vendored Dear ImGui (LSP sidebar) |

---

## IPC

Pipe name from `CIE_PLOT_PIPE`, default `/tmp/cie_plot.sock` (see `cieViewerPipePath()` in `cie_viewer_ipc.h`). Newline-delimited JSON messages: params, input clouds, bring-to-front, etc. The transport thread lives in `cie_viewer_ipc.cpp`; `cieViewerHandleIncomingLine` in `cie_viewer_ipc_messages.cpp` enqueues params/clouds for the render thread (under `gMsgMutex`).
