# LSP - Simple CIE Plot — OFX plugin sources

| Path | Role |
| ---- | ---- |
| `core/LSPCiePlotEffect.cpp` | `CIE_plotEffect` implementation, plugin factory registration |
| `core/LSPCiePlotDescribe.cpp` | Parameter and clip descriptors (`describeCiePlotInContext`) |
| `core/LSPCiePlotUtil.cpp` | Paths, JSON helpers, viewer launch utilities, IPC helpers |
| `core/LSPCiePlotSampling.cpp` | Cloud sampling, lasso, slice / plot-mode math |
| `../common/color/ColorManagement.*` | Shared gamut / transfer tables and linearization (plugin + viewer) |
| `core/LSPCiePlotConstants.h` | URLs, clip names, version label macro |
| `core/LSPCiePlotTypes.h` | Shared structs and enums for cloud / UI state |
| `macos/LSPCiePlotMetal.*` | Metal blit path for Resolve Metal OFX buffers |

Build the installable **`.ofx.bundle`** from the **repository root** with **`./build.sh`** (see root **README.md**). Generated **`version_gen.h`** lives under **`build/`**.
