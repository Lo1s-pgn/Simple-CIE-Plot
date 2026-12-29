# LSP - Simple CIE Plot (OFX)

This work started as a fork of [Chromaspace](https://github.com/MoazElgabry/Chromaspace).

Simple CIE Plot is an OFX plug-in for DaVinci Resolve. It samples the current frame and opens a dedicated chromaticity viewer so you can see where your pixels land on CIE 1931 xy, CIE 1976 u′v′, or Kirk (2019) diagrams.

![Chromaticity viewer — CIE 1931 xy with RGB point cloud, gamut triangles, and Planckian locus](docs/cie-plot-viewer-overview.png)

The plug-in runs on the Color page in Resolve; the viewer opens beside it and updates from the frame you are grading.

macOS only for now. CUDA thinning is optional on Windows/Linux builds.

## What it does

1. **Sample** — Reads the current frame through the plug-in’s input colour pipeline.
2. **Plot** — Sends a thinned RGB point cloud to the external viewer over IPC.
3. **Inspect** — Pan/zoom the diagram, compare against reference gamut, various visibility options.

## Platform

| OS | Notes |
|----|-------|
| **macOS** | Primary target; Homebrew **FreeType** required |

Build on macOS. Each build writes a versioned release bundle:

| Artifact | Path |
|----------|------|
| OFX bundle | `release/LSP_Simple_CIE_Plot_<version>.ofx.bundle` |
| Viewer binary | inside bundle at `Contents/MacOS/CIE_plot_ChromaticityViewer` |

## Build

**CMake** is the only build system. `make` and `./build.sh` are thin wrappers around it.

### Prerequisites

- **CMake** 3.20+
- **macOS:** Xcode Command Line Tools, Homebrew **FreeType**

### macOS

```bash
make
```

Or equivalently:

```bash
./build.sh
```

Both run a full clean, configure **Release** CMake in `build/`, sign the bundle (ad-hoc `-` by default), and stage `release/LSP_Simple_CIE_Plot_<version>.ofx.bundle`.

Or manually:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

For fast iteration after a successful configure: `cmake --build build` (skips the clean step).

Override parallelism: `CIE_PARALLEL_LEVEL=8 make`

## Installation

Copy the bundle from `release/` into the host OFX plug-ins directory, then restart DaVinci Resolve.

| Platform | OFX folder |
|----------|------------|
| macOS (all users) | `/Library/OFX/Plugins/` |

Or install directly from a local build:

```bash
sudo make install
```

`make install` copies to `/Library/OFX/Plugins/` and purges the Resolve OFX cache. Skip cache purge: `sudo make install SKIP_RESOLVE_OFX_CACHE_PURGE=1`

**Resolve OFX cache** (delete if the plug-in does not appear after upgrade):

- macOS: `~/Library/Application Support/Blackmagic Design/DaVinci Resolve/OFXPluginCacheV2.xml`

## Log file

| Platform | Path |
|----------|------|
| macOS | `~/Library/Application Support/LSP/CiePlot.log` |

Use **Open Log** in the plug-in SUPPORT section.

## macOS Gatekeeper (unsigned builds)

```bash
BUNDLE="/Library/OFX/Plugins/LSP_Simple_CIE_Plot_<version>.ofx.bundle"

sudo chmod -R 755 "$BUNDLE"
sudo chown -R root:wheel "$BUNDLE"   # skip for ~/Library/OFX/Plugins/
sudo xattr -dr com.apple.quarantine "$BUNDLE"
sudo codesign --force --deep --sign - "$BUNDLE"
```

Quit and relaunch Resolve.

## SDK

Vendored minimal OpenFX SDK in `openfx-sdk/`.

## References

Kirk (2019) r,g diagram — see [docs/README.md](docs/README.md).
