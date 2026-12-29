#!/usr/bin/env bash
# Canonical build: configures CMake in ./build and stages the signed bundle under ./release/
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
BUILD_DIR="${ROOT}/build"
RELEASE_DIR="${ROOT}/release"

# Full clean every run: fresh CMake configure and no stale objects or signed bundles.
if [[ -d "${BUILD_DIR}" ]]; then
  chmod -R u+w "${BUILD_DIR}" 2>/dev/null || true
  rm -rf "${BUILD_DIR}"
fi
if [[ -d "${RELEASE_DIR}" ]]; then
  chmod -R u+w "${RELEASE_DIR}" 2>/dev/null || true
  rm -rf "${RELEASE_DIR}"/LSP_Simple_CIE_Plot_*.ofx.bundle 2>/dev/null || true
  rm -rf "${RELEASE_DIR}"/LSP_CiePlot_*.ofx.bundle 2>/dev/null || true
fi

JOBS="${CIE_PARALLEL_LEVEL:-}"
if [[ -z "${JOBS}" ]]; then
  if command -v nproc >/dev/null 2>&1; then
    JOBS="$(nproc)"
  elif [[ "$(uname -s)" == "Darwin" ]]; then
    JOBS="$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"
  else
    JOBS=4
  fi
fi

CMAKE_FLAGS=(-DCMAKE_BUILD_TYPE=Release)
if [[ "$(uname -s)" == "Darwin" ]]; then
  CMAKE_FLAGS+=(-DCIE_PLOT_USE_BUNDLED_TEXT_DEPS=OFF -DCIE_PLOT_TEXT_DEPS_ALLOW_SYSTEM=ON)
fi

cmake -S "${ROOT}" -B "${BUILD_DIR}" "${CMAKE_FLAGS[@]}"
cmake --build "${BUILD_DIR}" -j"${JOBS}"

_triplet="$(head -n1 "${ROOT}/VERSION" | tr -d '\r' | awk '{print $1}')"
echo "Release bundle: ${ROOT}/release/LSP_Simple_CIE_Plot_${_triplet}.ofx.bundle"
