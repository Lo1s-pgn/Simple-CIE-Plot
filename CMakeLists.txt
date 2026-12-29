cmake_minimum_required(VERSION 3.20)

set(LSP_VERSION_FILE "${CMAKE_SOURCE_DIR}/VERSION")
if(NOT EXISTS "${LSP_VERSION_FILE}")
  message(FATAL_ERROR "VERSION file not found: ${LSP_VERSION_FILE}")
endif()
file(STRINGS "${LSP_VERSION_FILE}" _lsp_version_lines LIMIT_COUNT 1 ENCODING UTF-8)
list(GET _lsp_version_lines 0 _lsp_version_line)
string(STRIP "${_lsp_version_line}" _lsp_version_line)
string(REGEX MATCH "^([0-9]+)\\.([0-9]+)\\.([0-9]+)[ \t]*(.*)$" _lsp_ver_m "${_lsp_version_line}")
if(NOT _lsp_ver_m)
  message(FATAL_ERROR "Bad VERSION first line (expected MAJ.MIN.PATCH [optional suffix]): ${_lsp_version_line}")
endif()
set(_LSP_VER_TRIPLET "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.${CMAKE_MATCH_3}")
set(_LSP_VER_SUFFIX "${CMAKE_MATCH_4}")
string(STRIP "${_LSP_VER_SUFFIX}" _LSP_VER_SUFFIX)
if(_LSP_VER_SUFFIX STREQUAL "")
  set(CUBE_DISPLAY_VERSION "${_LSP_VER_TRIPLET}")
else()
  set(CUBE_DISPLAY_VERSION "${_LSP_VER_TRIPLET} ${_LSP_VER_SUFFIX}")
endif()

project(CIE_plot VERSION ${_LSP_VER_TRIPLET} LANGUAGES CXX)
set(PLUGIN_BASENAME "CIE_plot")
set(PLUGIN_IDENTIFIER "com.LSP.CiePlot")
set(LOCAL_OFX_SDK_DIR "${CMAKE_SOURCE_DIR}/openfx-sdk")
set(PLUGIN_CORE_DIR "${CMAKE_SOURCE_DIR}/plugin/core")
set(PLUGIN_MACOS_DIR "${CMAKE_SOURCE_DIR}/plugin/macos")
set(VIEWER_DIR "${CMAKE_SOURCE_DIR}/viewer")

set(_CIE_PLOT_COMMON_CANDIDATES
  "${CMAKE_SOURCE_DIR}/common"
  "${CMAKE_SOURCE_DIR}/../common"
)
set(WORKSHOP_COMMON_DIR "")
foreach(_candidate IN LISTS _CIE_PLOT_COMMON_CANDIDATES)
  if(EXISTS "${_candidate}/color/ColorManagement.cpp")
    set(WORKSHOP_COMMON_DIR "${_candidate}")
    break()
  endif()
endforeach()
if(WORKSHOP_COMMON_DIR STREQUAL "")
  message(FATAL_ERROR "Could not locate shared common/ (color/ColorManagement.cpp) beside repo root.")
endif()

set(_CIE_PLOT_ICON_CANDIDATES
  "${CMAKE_SOURCE_DIR}/icons"
  "${CMAKE_SOURCE_DIR}/../icons"
)
set(SHARED_ICON_DIR "")
foreach(_candidate IN LISTS _CIE_PLOT_ICON_CANDIDATES)
  if(EXISTS "${_candidate}/Icon_Candidate.png")
    set(SHARED_ICON_DIR "${_candidate}")
    break()
  endif()
endforeach()
if(SHARED_ICON_DIR STREQUAL "")
  set(_CIE_PLOT_ICON_FALLBACK "${CMAKE_SOURCE_DIR}/cmake/fallback-icons")
  if(EXISTS "${_CIE_PLOT_ICON_FALLBACK}/Icon_Candidate.png")
    set(SHARED_ICON_DIR "${_CIE_PLOT_ICON_FALLBACK}")
  endif()
endif()
if(SHARED_ICON_DIR STREQUAL "")
  message(FATAL_ERROR "Could not locate icon assets (icons/ or cmake/fallback-icons/).")
endif()

set(WORKSHOP_COLOR_SOURCES
  "${WORKSHOP_COMMON_DIR}/color/ColorManagement.cpp"
)
set(WORKSHOP_TEXT_SOURCES
  "${WORKSHOP_COMMON_DIR}/text/FontRenderer.cpp"
)
set(WORKSHOP_TEXT_ASSETS
  "${WORKSHOP_COMMON_DIR}/text/assets/OpenSans-Regular.ttf"
)
set(VIEWER_ICON_PNG "${SHARED_ICON_DIR}/Icon_Candidate.png")
set(GENERATED_ASSET_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")

list(PREPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")
include(LSP_generate_version_gen)

if(NOT EXISTS "${LOCAL_OFX_SDK_DIR}/include/ofxImageEffect.h")
  message(FATAL_ERROR "Missing OpenFX SDK at ${LOCAL_OFX_SDK_DIR} (expected repo-root openfx-sdk/).")
endif()

lsp_cie_plot_write_version_gen("${CMAKE_CURRENT_BINARY_DIR}/version_gen.h" "${LSP_VERSION_FILE}")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(WIN32)
  set(CMAKE_DISABLE_FIND_PACKAGE_PkgConfig ON CACHE BOOL
      "pkg-config is not required for CIE_plot Windows builds" FORCE)
endif()

find_package(Threads REQUIRED)
find_package(CUDAToolkit QUIET)
include(CheckLanguage)

set(CIE_PLOT_CUDA_RUNTIME_TARGET CUDA::cudart)
if(UNIX AND NOT APPLE AND CUDAToolkit_FOUND)
  set(CIE_PLOT_CUDA_RUNTIME_TARGET CUDA::cudart_static)
endif()

option(CIE_PLOT_USE_BUNDLED_TEXT_DEPS "Use pinned bundled FreeType for viewer text rendering" ON)
option(CIE_PLOT_TEXT_DEPS_ALLOW_SYSTEM "Allow resolving system FreeType when bundled text deps are disabled" OFF)
option(CIE_PLOT_FORCE_BUNDLED_FREETYPE "Deprecated compatibility alias for bundled text deps" OFF)
mark_as_advanced(CIE_PLOT_FORCE_BUNDLED_FREETYPE)
if(CIE_PLOT_FORCE_BUNDLED_FREETYPE)
  set(CIE_PLOT_USE_BUNDLED_TEXT_DEPS ON CACHE BOOL
      "Use pinned bundled FreeType for viewer text rendering" FORCE)
endif()

if(APPLE)
  enable_language(OBJCXX)
endif()
set(CIE_PLOT_VIEWER_HAS_CUDA OFF)
if(CUDAToolkit_FOUND AND NOT APPLE)
  if((NOT CMAKE_CUDA_COMPILER OR CMAKE_CUDA_COMPILER MATCHES "-NOTFOUND$")
     AND DEFINED CUDAToolkit_NVCC_EXECUTABLE
     AND EXISTS "${CUDAToolkit_NVCC_EXECUTABLE}")
    set(CMAKE_CUDA_COMPILER "${CUDAToolkit_NVCC_EXECUTABLE}" CACHE FILEPATH "CUDA compiler" FORCE)
  endif()
  check_language(CUDA)
endif()
if(CUDAToolkit_FOUND AND NOT APPLE AND CMAKE_CUDA_COMPILER)
  enable_language(CUDA)
  set(CMAKE_CUDA_STANDARD 17)
  set(CMAKE_CUDA_STANDARD_REQUIRED ON)
  if(NOT DEFINED CMAKE_CUDA_ARCHITECTURES)
    set(CMAKE_CUDA_ARCHITECTURES 75 86 89)
  endif()
  if(WIN32 AND CMAKE_CUDA_FLAGS MATCHES "(^| )--allow-unsupported-compiler( |$)")
  elseif(WIN32)
    set(CMAKE_CUDA_FLAGS "${CMAKE_CUDA_FLAGS} --allow-unsupported-compiler")
  endif()
  set(CIE_PLOT_VIEWER_HAS_CUDA ON)
endif()

set(OFX_SUPPORT_SOURCES
  ${LOCAL_OFX_SDK_DIR}/Support/Library/ofxsCore.cpp
  ${LOCAL_OFX_SDK_DIR}/Support/Library/ofxsImageEffect.cpp
  ${LOCAL_OFX_SDK_DIR}/Support/Library/ofxsInteract.cpp
  ${LOCAL_OFX_SDK_DIR}/Support/Library/ofxsLog.cpp
  ${LOCAL_OFX_SDK_DIR}/Support/Library/ofxsMultiThread.cpp
  ${LOCAL_OFX_SDK_DIR}/Support/Library/ofxsParams.cpp
  ${LOCAL_OFX_SDK_DIR}/Support/Library/ofxsProperty.cpp
  ${LOCAL_OFX_SDK_DIR}/Support/Library/ofxsPropertyValidation.cpp
)

set(PLUGIN_CORE_SOURCES
  "${PLUGIN_CORE_DIR}/LSPCiePlotEffect.cpp"
  "${PLUGIN_CORE_DIR}/LSPCiePlotUtil.cpp"
  "${PLUGIN_CORE_DIR}/LSPCiePlotSampling.cpp"
  "${PLUGIN_CORE_DIR}/LSPCiePlotDescribe.cpp"
)

add_library(${PLUGIN_BASENAME} SHARED
  ${PLUGIN_CORE_SOURCES}
  ${WORKSHOP_COLOR_SOURCES}
  $<$<PLATFORM_ID:Darwin>:${PLUGIN_MACOS_DIR}/LSPCiePlotMetal.mm>
  $<$<PLATFORM_ID:Darwin>:${CMAKE_SOURCE_DIR}/common/cie_plot_iosurface_share.mm>
  ${OFX_SUPPORT_SOURCES}
)

target_include_directories(${PLUGIN_BASENAME} PRIVATE
  ${LOCAL_OFX_SDK_DIR}/include
  ${LOCAL_OFX_SDK_DIR}/Support/include
  ${PLUGIN_CORE_DIR}
  ${PLUGIN_MACOS_DIR}
  ${WORKSHOP_COMMON_DIR}
  ${CMAKE_SOURCE_DIR}/common
  ${CMAKE_CURRENT_BINARY_DIR}
)

if(CUDAToolkit_FOUND)
  target_compile_definitions(${PLUGIN_BASENAME} PRIVATE CIE_PLOT_HAS_CUDA)
  target_link_libraries(${PLUGIN_BASENAME} PRIVATE ${CIE_PLOT_CUDA_RUNTIME_TARGET})
endif()

if(MSVC)
  target_compile_definitions(${PLUGIN_BASENAME} PRIVATE _CRT_SECURE_NO_WARNINGS)
  target_compile_options(${PLUGIN_BASENAME} PRIVATE /W3 /bigobj /MP /EHsc)
endif()

if(APPLE)
  target_compile_features(${PLUGIN_BASENAME} PRIVATE cxx_std_17)
  target_link_libraries(${PLUGIN_BASENAME} PRIVATE "-framework Foundation" "-framework Metal" "-framework OpenGL" "-framework IOSurface" "-framework QuartzCore")
endif()

if(WIN32)
  target_link_libraries(${PLUGIN_BASENAME} PRIVATE opengl32)
endif()

set(OFX_BUNDLE_EXECUTABLE_STEM "LSP_Simple_CIE_Plot_${PROJECT_VERSION}")
set(OFX_BUNDLE_EXECUTABLE_NAME "${OFX_BUNDLE_EXECUTABLE_STEM}.ofx")
set(LSP_CIE_PLOT_RELEASE_ROOT "${CMAKE_SOURCE_DIR}/release" CACHE PATH
    "Folder where the signed OFX bundle is staged (installable artifact).")
file(MAKE_DIRECTORY "${LSP_CIE_PLOT_RELEASE_ROOT}")
message(STATUS "CIE_plot: fresh Release bundle under release/ -> ./build.sh or `make` (full clean every time); plain `cmake --build build` does not wipe build/")

set_target_properties(${PLUGIN_BASENAME} PROPERTIES
  PREFIX ""
  SUFFIX ".ofx"
  OUTPUT_NAME "${OFX_BUNDLE_EXECUTABLE_STEM}"
)

if(WIN32)
  set(OFX_STAGE_ROOT "${LSP_CIE_PLOT_RELEASE_ROOT}/${OFX_BUNDLE_EXECUTABLE_STEM}.ofx.bundle")
  set(OFX_RESOURCES_DIR "${OFX_STAGE_ROOT}/Contents/Resources")
  set(OFX_OUTPUT_DIR "${OFX_STAGE_ROOT}/Contents/Win64")
elseif(APPLE)
  set(OFX_STAGE_ROOT "${LSP_CIE_PLOT_RELEASE_ROOT}/${OFX_BUNDLE_EXECUTABLE_STEM}.ofx.bundle")
  set(OFX_BUNDLE_CONTENTS_DIR "${OFX_STAGE_ROOT}/Contents")
  set(OFX_OUTPUT_DIR "${OFX_BUNDLE_CONTENTS_DIR}/MacOS")
  set(OFX_RESOURCES_DIR "${OFX_BUNDLE_CONTENTS_DIR}/Resources")
elseif(UNIX)
  set(OFX_STAGE_ROOT "${LSP_CIE_PLOT_RELEASE_ROOT}/${OFX_BUNDLE_EXECUTABLE_STEM}.ofx.bundle")
  set(OFX_RESOURCES_DIR "${OFX_STAGE_ROOT}/Contents/Resources")
  set(OFX_OUTPUT_DIR "${OFX_STAGE_ROOT}/Contents/Linux-x86-64")
endif()
file(MAKE_DIRECTORY "${OFX_OUTPUT_DIR}")
file(MAKE_DIRECTORY "${OFX_RESOURCES_DIR}")
file(MAKE_DIRECTORY "${GENERATED_ASSET_DIR}")

if(APPLE)
  file(MAKE_DIRECTORY "${OFX_BUNDLE_CONTENTS_DIR}")
  file(MAKE_DIRECTORY "${OFX_RESOURCES_DIR}")
  configure_file("${CMAKE_SOURCE_DIR}/cmake/Info.plist.in" "${CMAKE_CURRENT_BINARY_DIR}/Info.plist" @ONLY)
  add_custom_command(TARGET ${PLUGIN_BASENAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_BINARY_DIR}/Info.plist" "${OFX_BUNDLE_CONTENTS_DIR}/Info.plist")
endif()

set(BUILD_ARTIFACT_DIR "${CMAKE_CURRENT_BINARY_DIR}/artifacts")
set(BUILD_PLUGIN_DIR "${BUILD_ARTIFACT_DIR}/plugin")
set(BUILD_VIEWER_DIR "${BUILD_ARTIFACT_DIR}/viewer")
file(MAKE_DIRECTORY "${BUILD_PLUGIN_DIR}")
file(MAKE_DIRECTORY "${BUILD_VIEWER_DIR}")

set_target_properties(${PLUGIN_BASENAME} PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${BUILD_PLUGIN_DIR}"
  RUNTIME_OUTPUT_DIRECTORY_DEBUG "${BUILD_PLUGIN_DIR}"
  RUNTIME_OUTPUT_DIRECTORY_RELEASE "${BUILD_PLUGIN_DIR}"
  LIBRARY_OUTPUT_DIRECTORY "${BUILD_PLUGIN_DIR}"
  LIBRARY_OUTPUT_DIRECTORY_DEBUG "${BUILD_PLUGIN_DIR}"
  LIBRARY_OUTPUT_DIRECTORY_RELEASE "${BUILD_PLUGIN_DIR}"
  PDB_OUTPUT_DIRECTORY "${BUILD_PLUGIN_DIR}"
  PDB_OUTPUT_DIRECTORY_DEBUG "${BUILD_PLUGIN_DIR}"
  PDB_OUTPUT_DIRECTORY_RELEASE "${BUILD_PLUGIN_DIR}"
  COMPILE_PDB_OUTPUT_DIRECTORY "${BUILD_PLUGIN_DIR}"
  COMPILE_PDB_OUTPUT_DIRECTORY_DEBUG "${BUILD_PLUGIN_DIR}"
  COMPILE_PDB_OUTPUT_DIRECTORY_RELEASE "${BUILD_PLUGIN_DIR}"
)

find_package(OpenGL REQUIRED)
include(CIE_plotTextDeps)
cie_plot_configure_text_deps(
  OUT_TARGET CIE_PLOT_TEXT_DEPS_TARGET
  OUT_EXTERNAL_TARGET CIE_PLOT_TEXT_DEPS_EXTERNAL_TARGET)
option(CIE_PLOT_FORCE_BUNDLED_GLFW "Use bundled GLFW for Cube Viewer builds" ${APPLE})
if(NOT CIE_PLOT_FORCE_BUNDLED_GLFW)
  find_package(glfw3 QUIET)
  if(NOT glfw3_FOUND AND NOT WIN32)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
      pkg_check_modules(GLFW3 QUIET IMPORTED_TARGET glfw3)
    endif()
  endif()
endif()
if(CIE_PLOT_FORCE_BUNDLED_GLFW OR (NOT glfw3_FOUND AND NOT TARGET PkgConfig::GLFW3))
  include(FetchContent)
  set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
  if(APPLE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  endif()
  FetchContent_Declare(
    glfw
    URL https://github.com/glfw/glfw/archive/refs/tags/3.4.tar.gz
    URL_HASH SHA256=c038d34200234d071fae9345bc455e4a8f2f544ab60150765d7704e08f3dac01
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
  )
  FetchContent_MakeAvailable(glfw)
endif()

set(CIE_PLOT_IMGUI_DIR "${VIEWER_DIR}/imgui")
set(CIE_PLOT_IMGUI_SOURCES
  "${CIE_PLOT_IMGUI_DIR}/imgui.cpp"
  "${CIE_PLOT_IMGUI_DIR}/imgui_draw.cpp"
  "${CIE_PLOT_IMGUI_DIR}/imgui_tables.cpp"
  "${CIE_PLOT_IMGUI_DIR}/imgui_widgets.cpp"
  "${CIE_PLOT_IMGUI_DIR}/imgui_impl_glfw.cpp"
  "${CIE_PLOT_IMGUI_DIR}/imgui_impl_opengl2.cpp"
)
set(CIE_PLOT_VIEWER_SOURCES
  "${VIEWER_DIR}/main.cpp"
  "${VIEWER_DIR}/cie_viewer_renderer.cpp"
  "${VIEWER_DIR}/cie_viewer_imgui_sidebar.cpp"
  "${VIEWER_DIR}/cie_viewer_ipc_messages.cpp"
  "${VIEWER_DIR}/cie_viewer_payload.cpp"
  "${VIEWER_DIR}/cie_viewer_chromaticity_map.cpp"
  "${VIEWER_DIR}/cie_viewer_chromaticity_draw.cpp"
  "${VIEWER_DIR}/cie_viewer_gl_api.cpp"
  "${VIEWER_DIR}/cie_viewer_mesh.cpp"
  "${VIEWER_DIR}/cie_viewer_hud_text.cpp"
  "${VIEWER_DIR}/cie_viewer_log.cpp"
  "${VIEWER_DIR}/cie_viewer_glass.cpp"
  "${VIEWER_DIR}/cie_viewer_ipc.cpp"
  "${VIEWER_DIR}/cie_viewer_camera.cpp"
  "${VIEWER_DIR}/cie_viewer_resident.cpp"
  ${CIE_PLOT_IMGUI_SOURCES}
  ${WORKSHOP_COLOR_SOURCES}
  ${WORKSHOP_TEXT_SOURCES}
)
if(APPLE)
  list(APPEND CIE_PLOT_VIEWER_SOURCES
    "${VIEWER_DIR}/metal/CIE_plotMetal.mm"
    "${VIEWER_DIR}/metal/CIE_plotResident.mm"
    "${CMAKE_SOURCE_DIR}/common/cie_plot_iosurface_share.mm"
  )
elseif(CIE_PLOT_VIEWER_HAS_CUDA)
  list(APPEND CIE_PLOT_VIEWER_SOURCES
    "${VIEWER_DIR}/cuda/CIE_plotCuda.cu"
  )
endif()

add_executable(CIE_plot_ChromaticityViewer WIN32 ${CIE_PLOT_VIEWER_SOURCES})
target_compile_features(CIE_plot_ChromaticityViewer PRIVATE cxx_std_17)
target_include_directories(CIE_plot_ChromaticityViewer PRIVATE
  ${PLUGIN_CORE_DIR}
  ${WORKSHOP_COMMON_DIR}
  ${CMAKE_SOURCE_DIR}/common
  ${VIEWER_DIR}
  ${CIE_PLOT_IMGUI_DIR}
)
target_compile_definitions(CIE_plot_ChromaticityViewer PRIVATE LSP_CIE_PLOT_VIEWER=1)
if(MSVC)
  target_compile_definitions(CIE_plot_ChromaticityViewer PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
if(CIE_PLOT_VIEWER_HAS_CUDA)
  target_compile_definitions(CIE_plot_ChromaticityViewer PRIVATE CIE_PLOT_VIEWER_HAS_CUDA)
  target_include_directories(CIE_plot_ChromaticityViewer PRIVATE ${CUDAToolkit_INCLUDE_DIRS})
  target_link_libraries(CIE_plot_ChromaticityViewer PRIVATE ${CIE_PLOT_CUDA_RUNTIME_TARGET})
  set(_CIE_PLOT_VIEWER_CUDA_RUNTIME Shared)
  if(UNIX AND NOT APPLE)
    set(_CIE_PLOT_VIEWER_CUDA_RUNTIME Static)
  endif()
  set_target_properties(CIE_plot_ChromaticityViewer PROPERTIES
    CUDA_STANDARD 17
    CUDA_STANDARD_REQUIRED ON
    CUDA_RUNTIME_LIBRARY ${_CIE_PLOT_VIEWER_CUDA_RUNTIME}
    CUDA_SEPARABLE_COMPILATION OFF)
endif()
target_link_libraries(CIE_plot_ChromaticityViewer PRIVATE ${CIE_PLOT_TEXT_DEPS_TARGET})
if(CIE_PLOT_TEXT_DEPS_EXTERNAL_TARGET)
  add_dependencies(CIE_plot_ChromaticityViewer ${CIE_PLOT_TEXT_DEPS_EXTERNAL_TARGET})
endif()
cie_plot_attach_text_assets(CIE_plot_ChromaticityViewer
  ASSETS "${WORKSHOP_TEXT_ASSETS}"
  DESTINATIONS "${BUILD_VIEWER_DIR}" "${OFX_OUTPUT_DIR}")

if(WIN32)
  if(NOT EXISTS "${VIEWER_ICON_PNG}")
    message(FATAL_ERROR "Missing viewer icon PNG at ${VIEWER_ICON_PNG}")
  endif()

  set(VIEWER_ICON_ICO "${GENERATED_ASSET_DIR}/CIE_plot_ChromaticityViewer.ico")
  set(VIEWER_ICON_RC "${GENERATED_ASSET_DIR}/CIE_plot_ChromaticityViewer.rc")
  configure_file("${CMAKE_SOURCE_DIR}/cmake/viewer_icon.rc.in" "${VIEWER_ICON_RC}" @ONLY)

  add_custom_command(
    OUTPUT "${VIEWER_ICON_ICO}"
    COMMAND powershell -ExecutionPolicy Bypass -File "${CMAKE_SOURCE_DIR}/cmake/png_to_ico.ps1" -InputPng "${VIEWER_ICON_PNG}" -OutputIco "${VIEWER_ICON_ICO}"
    DEPENDS "${VIEWER_ICON_PNG}" "${CMAKE_SOURCE_DIR}/cmake/png_to_ico.ps1"
    COMMENT "Generating Windows ICO from ${VIEWER_ICON_PNG}"
    VERBATIM)

  target_sources(CIE_plot_ChromaticityViewer PRIVATE "${VIEWER_ICON_RC}" "${VIEWER_ICON_ICO}")
endif()

if(TARGET glfw)
  target_link_libraries(CIE_plot_ChromaticityViewer PRIVATE glfw OpenGL::GL)
elseif(TARGET PkgConfig::GLFW3)
  target_link_libraries(CIE_plot_ChromaticityViewer PRIVATE PkgConfig::GLFW3 OpenGL::GL)
else()
  target_link_libraries(CIE_plot_ChromaticityViewer PRIVATE glfw OpenGL::GL)
endif()
if(APPLE)
  target_compile_definitions(${PLUGIN_BASENAME} PRIVATE GL_SILENCE_DEPRECATION)
  target_compile_definitions(CIE_plot_ChromaticityViewer PRIVATE GL_SILENCE_DEPRECATION)
  target_link_libraries(CIE_plot_ChromaticityViewer PRIVATE "-framework Cocoa" "-framework IOKit" "-framework CoreVideo" "-framework Metal" "-framework Foundation" "-framework IOSurface" "-framework QuartzCore" "-framework OpenGL")
  set(VIEWER_OUTPUT_DIR "${BUILD_VIEWER_DIR}")
elseif(WIN32)
  target_link_libraries(CIE_plot_ChromaticityViewer PRIVATE winmm)
  if(MSVC)
    target_link_options(CIE_plot_ChromaticityViewer PRIVATE $<HOST_LINK:/ENTRY:mainCRTStartup>)
  endif()
  set(VIEWER_OUTPUT_DIR "${BUILD_VIEWER_DIR}")
else()
  target_link_libraries(CIE_plot_ChromaticityViewer PRIVATE Threads::Threads)
  set(VIEWER_OUTPUT_DIR "${BUILD_VIEWER_DIR}")
endif()
set_target_properties(CIE_plot_ChromaticityViewer PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${VIEWER_OUTPUT_DIR}"
  RUNTIME_OUTPUT_DIRECTORY_DEBUG "${VIEWER_OUTPUT_DIR}"
  RUNTIME_OUTPUT_DIRECTORY_RELEASE "${VIEWER_OUTPUT_DIR}"
  PDB_OUTPUT_DIRECTORY "${VIEWER_OUTPUT_DIR}"
  PDB_OUTPUT_DIRECTORY_DEBUG "${VIEWER_OUTPUT_DIR}"
  PDB_OUTPUT_DIRECTORY_RELEASE "${VIEWER_OUTPUT_DIR}"
  COMPILE_PDB_OUTPUT_DIRECTORY "${VIEWER_OUTPUT_DIR}"
  COMPILE_PDB_OUTPUT_DIRECTORY_DEBUG "${VIEWER_OUTPUT_DIR}"
  COMPILE_PDB_OUTPUT_DIRECTORY_RELEASE "${VIEWER_OUTPUT_DIR}")

add_custom_command(TARGET ${PLUGIN_BASENAME} POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory "${OFX_OUTPUT_DIR}"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:${PLUGIN_BASENAME}>" "${OFX_OUTPUT_DIR}/$<TARGET_FILE_NAME:${PLUGIN_BASENAME}>"
  COMMAND ${CMAKE_COMMAND} -E rm -f "${OFX_RESOURCES_DIR}/Cube.png"
  COMMAND ${CMAKE_COMMAND} -E rm -f
    "${OFX_OUTPUT_DIR}/${OFX_BUNDLE_EXECUTABLE_STEM}.ilk"
    "${OFX_OUTPUT_DIR}/${OFX_BUNDLE_EXECUTABLE_STEM}.pdb"
    "${OFX_OUTPUT_DIR}/CIE_plot_CubeViewer.ilk"
    "${OFX_OUTPUT_DIR}/CIE_plot_CubeViewer.pdb"
    "${OFX_OUTPUT_DIR}/CIE_plot_ChromaticityViewer.ilk"
    "${OFX_OUTPUT_DIR}/CIE_plot_ChromaticityViewer.pdb")

add_custom_command(TARGET CIE_plot_ChromaticityViewer POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory "${OFX_OUTPUT_DIR}"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:CIE_plot_ChromaticityViewer>" "${OFX_OUTPUT_DIR}/$<TARGET_FILE_NAME:CIE_plot_ChromaticityViewer>"
  COMMAND ${CMAKE_COMMAND} -E rm -f
    "${OFX_OUTPUT_DIR}/CIE_plot_CubeViewer"
    "${OFX_OUTPUT_DIR}/CIE_plot_CubeViewer.exe"
    "${OFX_OUTPUT_DIR}/CIE_plot_CubeViewer.ilk"
    "${OFX_OUTPUT_DIR}/CIE_plot_CubeViewer.pdb"
    "${OFX_OUTPUT_DIR}/${OFX_BUNDLE_EXECUTABLE_STEM}.ilk"
    "${OFX_OUTPUT_DIR}/${OFX_BUNDLE_EXECUTABLE_STEM}.pdb"
    "${OFX_OUTPUT_DIR}/CIE_plot_ChromaticityViewer.ilk"
    "${OFX_OUTPUT_DIR}/CIE_plot_ChromaticityViewer.pdb")

if(UNIX AND NOT APPLE)
  add_custom_command(TARGET CIE_plot_ChromaticityViewer POST_BUILD
    COMMAND /bin/chmod +x "$<TARGET_FILE:CIE_plot_ChromaticityViewer>"
    COMMAND /bin/chmod +x "${OFX_OUTPUT_DIR}/$<TARGET_FILE_NAME:CIE_plot_ChromaticityViewer>"
    VERBATIM)
endif()

if(APPLE)
  option(CIE_PLOT_CODESIGN_BUNDLE "Sign bundle/CIE_plot.ofx.bundle after build" ON)
  set(CIE_PLOT_CODESIGN_IDENTITY "-" CACHE STRING "codesign identity (- = ad-hoc; Developer ID Application for release)")
  if(CIE_PLOT_CODESIGN_BUNDLE)
    add_custom_target(cie_plot_sign_bundle ALL
      COMMAND codesign --force --deep --sign "${CIE_PLOT_CODESIGN_IDENTITY}" "${OFX_STAGE_ROOT}"
      COMMENT "codesign ${OFX_STAGE_ROOT} (${CIE_PLOT_CODESIGN_IDENTITY})"
      VERBATIM)
    add_dependencies(cie_plot_sign_bundle ${PLUGIN_BASENAME} CIE_plot_ChromaticityViewer)
  endif()
endif()
